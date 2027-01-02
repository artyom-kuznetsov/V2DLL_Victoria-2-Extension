# Victoria II: notas de funcionamiento interno y rendimiento

Documento de trabajo sobre **Victoria II 3.04 (32 bits)**, creado a partir de
los perfiles y notas compartidos en esta conversación, consultas realizadas en
Ghidra y el código fuente del plugin `v2dll_country_daily_optimizer`. No es una
descripción completa del motor ni una especificación oficial.

## Cómo leer las conclusiones

- **[M] Medido:** tiempos del perfil de rendimiento compartido para una partida
  nueva de 1836 con velocidad máxima. Son valores de esa configuración, no
  constantes universales.
- **[C] Confirmado en código/desensamblado:** relaciones entre funciones,
  instrucciones y estructuras verificadas en el ejecutable analizado.
- **[I] Inferencia/hipótesis:** explicación compatible con las medidas, que
  debe probarse en el juego y con una partida reproducible.

Las direcciones VA corresponden a la imagen analizada con base preferida
`0x00400000`. El ejecutable usa ASLR; para convertir una dirección observada en
tiempo de ejecución: `VA = runtime - base_runtime + 0x00400000`. El plugin
trabaja con RVA respecto de `gameBase` y valida los bytes del `CALL` antes de
modificarlo. Un parche de dirección fija no debe reutilizarse en otra versión
del ejecutable sin volver a verificarlo.

## Recorrido de un día

`ActualizarMundoYAvanzarTiempo` (entrada observada en `0x00682EC0`) llama a
`Economy_ProcessMonthlyTick` en `0x00683AB1` (`0x006859C0`). En ese ciclo se
actualizan, entre otras cosas, países, provincias, economía y colas de trabajo.
El fragmento inspeccionado muestra un recorrido por el vector de países vivos
`world+0xADC..+0xAE0`, pasadas de provincias y países, una llamada a
`Country_DailyUpdate` y múltiples `UpdateTimeThrottle`.

Funciones y sitios relevantes:

| Dirección VA | Nombre/descripción | Nota |
|---|---|---|
| `0x00682EC0` | `ActualizarMundoYAvanzarTiempo` | Contiene el `CALL` diario a economía. |
| `0x006859C0` | `Economy_ProcessMonthlyTick` | Recibe el mundo como argumento de pila; la función retorna con `ret 4`. |
| `0x005091A0` | `Country_DailyUpdate` | Se llama desde el vector de países vivos, sitio `0x00685ED1`. |
| `0x00508590` | `Country_PrePass` | Pasada sobre países vivos; sitio `0x00685C2C`. |
| `0x00522CF0` | Capacidad de mercado | Llamada desde `Market_AddRealDemand`, sitio `0x00487483`. |
| `0x0052FCD0` | Actualización de pares de países | Lee datos del otro país para el índice propio. |
| `0x0092E290` | `CountryRelation_DailyPurge` | Purga diaria de relaciones. |
| `0x00515490` | `Country_Recalculate` | Recalcula datos de cada país. |
| `0x0095EB00` | Distribución de mercado | Recorre pops y mercado. |
| `0x0068AA10` | Destructor/eliminación nativa de ejército | Desvincula y destruye el ejército mediante las listas del juego. |
| `0x006592F0` | `Render_MapFrame` | Marco de renderizado del mapa. |
| `0x006596B1` | llamada a `FUN_00999BB0` | Pase de lotes con proyección ortográfica; no está clasificado como solo 3D. |

`Economy_ProcessMonthlyTick` también aparece llamado desde rutas de carga o
finalización de mundo. Por eso la opción de limpieza de ejércitos del plugin se
engancha al `CALL` concreto de `ActualizarMundoYAvanzarTiempo` (`0x00683AB1`),
no a todas las llamadas a la función de economía.

## Presupuesto de rendimiento observado

Perfil compartido: partida vanilla, 1836, alrededor de **196 ms por día** a
velocidad máxima. El marco se reparte en varios frames (aproximadamente 3–4 por
día). Una parte del renderizado ocurre dentro del tick por
`UpdateTimeThrottle`.

| Bloque | ms/día aprox. | Parte aprox. |
|---|---:|---:|
| Trabajo de frame fuera de `Update_World_and_Advance_Time` | 90 | 45 % |
| `CommandQueue_Process`, principalmente espera de `select`/ENet | 46–51 | 25 % |
| `AI_FrameUpdate`, mayormente cola de decisiones | 24–26 | 12 % |
| `Render_MapFrame` | 14.5 | 7 % |
| `WorldMarketUpdate` inclusivo | 23 | 11 % |
| `Country_PrePass` | 27 | 13 % |
| `Country_DailyUpdate`, tiempo propio | 20 | 10 % |
| `ProcessMarketAndGoodsDistribution` | 8.7 | 4 % |
| Escaneos de casus belli de la IA | 11 | 5 % |
| Escaneo diario de eventos | 4 | 2 % |
| Provincias, parte propia de `DayTick` y resto | 10 | 5 % |

Los bloques inclusivos y las partes de frame/tick se solapan; no se deben sumar
como particiones mutuamente excluyentes. La espera de ENet puede consumir el
reloj del perfil sin representar trabajo de simulación equivalente. Quitar esa
espera requiere entender el modo de red y no forma parte de las optimizaciones
actuales.

## Instrucciones calientes y causa probable

El muestreador suspendía el hilo del juego cada milisegundo. En muchos casos, la
muestra cae en la instrucción posterior a una carga que sufrió un fallo de
caché; por eso el campo indicado como “qué se atasca” es la carga de memoria
previa.

| Función | Tiempo propio aprox. | Instrucción más caliente | Datos asociados |
|---|---:|---|---|
| `FUN_00522CF0` (capacidad de mercado) | 5.6 ms/día | `0x00522E27`, 90 % | relación `+0x34` |
| `AI_TargetScan` (`0x0084B0F0`) | 3.9 ms/día | `0x0084B29D`, 90 % | relación `+0x34` |
| `CountryRelation_DailyPurge` (`0x0092E290`) | 5.6 ms/día | 71 % | relación `+0x50` (73 %), `+0xA8` (18 %) |
| `Country_PrePass` (`0x00508590`) | 3.6 ms/día | `0x00508DEE`, 70 % | relación `+0x2C` |
| `Country_Recalculate` (`0x00515490`) | 7.8 ms/día | `0x00515FCF`, 46 % | relación `+0x20` (46 %), `+0x70` (14 %) |
| `FUN_004B9C60` (pasada de pops de `DayTick`) | 1.3 ms/día | `0x004B9C9B`, 89 % | siguiente pop `+0x27C` |
| `FUN_00485390` (`Market_UpdateCountryPops`) | 4.5 ms/día | primer acceso al pop, 32–34 % | objetos pop dispersos |
| `FUN_0095EB00` (distribución) | 1.4 ms/día | `0x0095EB63`, 90 % | pop `+0x11C` |
| `FUN_0095A5F0` | 2.1 ms/día | `0x0095A66D`, 46 % | escrituras pop `+0x180..+0x21C` |
| `FUN_0052FCD0` | 1.9 ms/día | `0x00530388`, 48 % | `other+0x1580[self]` |
| `FUN_009E6C10` (`has_country_flag`) | 2.2 ms/día | `0x009E6C2F`, 67 % | recorrido trie carácter a carácter |
| `Economy_AccumulateElement` (`0x00969760`) | 2.4 ms/día | `0x00969889`, 55 % | vector pop `+0xA4` |

Una oportunidad experimental fue adelantar líneas de caché de las relaciones
antes de algunas pasadas. Eso no cambia el orden ni los valores de simulación,
pero el beneficio real depende de CPU, partida y versión; el prefetch puede no
ayudar en todas las máquinas.

El conteo de países amplifica varios de estos costes: las pasadas que recorren
país actual × relaciones con otros países escalan aproximadamente como `N²`.
La tabla ya contiene relaciones para cada pareja, pero los objetos están
separados en memoria. Saltar países o pares no es una optimización neutra: un
país sin provincias puede seguir teniendo campos diplomáticos usados por otros
países. Una DLL solo puede cambiar esos algoritmos tras identificar con
precisión sus escrituras, orden e invalidaciones.

## Estructuras de memoria observadas

### Países y relaciones

- El global de administración de países está en `0x012587E4` (RVA `0xE587E4`).
  Su segundo campo se usa como tabla de punteros a países (`DAT_012587E4[1]`).
- El país tiene índice en `+0x20` y el tag crudo en `+0x1C` según las lecturas
  observadas.
- Cada `CCountry` tiene en `+0xBE8` una tabla de **683 punteros** a relaciones,
  indexada por el índice del otro país. El análisis reporta que están presentes
  todos los pares: aproximadamente `683 × 683 = 466 489` objetos de relación
  separados.
- Varios ciclos visitan “país actual × todos los demás países”, aun cuando cada
  visita lee pocos campos. Los campos calientes incluyen `+0x20`, `+0x2C`,
  `+0x30`, `+0x34`, `+0x38`, `+0x50`, `+0x70` y `+0xA8`.
- `Country_PrePass` puede escribir en el otro país (`other+0xE78`) cuando ciertos
  campos de relación están activos. Por ello un país sin provincias todavía
  puede participar en diplomacia/IA; no es seguro omitir sus pasadas en
  general.
- La tabla de pares `country+0x1580` contiene valores de 8 bytes indexados por
  país; `FUN_0052FCD0` lee `other+0x1580[self]`.
- El vector de países vivos del mundo está en `world+0xADC..+0xAE0`. El ciclo de
  economía recorre este vector para algunas funciones. Esto no significa que
  todos los slots de la tabla de países se eliminen al anexar un país.

### Provincias y pops

- El vector de provincias de un país está en `country+0x9D8` (begin) y
  `country+0x9DC` (end). Vacío se detecta cuando ambos punteros son iguales; si
  el rango es inválido, las opciones actuales tienden a fallar en modo seguro y
  no asumir que está vacío.
- En `province+0x194` hay entradas de 16 bytes por tipo de pop. El primer campo
  contiene el inicio de una lista enlazada; el siguiente pop se obtiene de
  `pop+0x27C`. Las muestras del perfil incluyen lecturas en varios offsets de
  objetos pop de al menos `0x280` bytes.
- El patrón de acceso enlazado dificulta la localidad de caché y limita el
  beneficio de paralelizar recorridos sin cambiar la organización de memoria.

### Asignador

El ejecutable enlaza estáticamente el CRT de VS2010 según el análisis:
`_malloc 0x00AB049C`, `_free 0x00AAEED7`, `_realloc 0x00AC4320`,
`__calloc_impl 0x00ABF700`, `__msize 0x00AB71DB`, `operator new 0x00AAE9AF` y
`operator delete 0x00AAE91B`. Se identificó un heap privado inicializado por
`__heap_init` (`0x00ABABD8`). El coste dentro de ntdll al asignar/liberar fue de
aprox. 1.7 ms/día en una partida de mitad de juego. El perfil atribuye los
fallos de caché principales a los patrones de acceso, no al asignador.

## Países sin provincias y unidades huérfanas

Una anexión puede dejar un slot/objeto de país registrado sin provincias. La
existencia de ese objeto no implica por sí sola que siga siendo un país vivo en
el vector del mundo. **[I]** El bug reportado de ejércitos fantasma es compatible
con que un ejército siga ligado a la lista del país absorbido después de que el
país quede sin territorio; aún debe confirmarse en una partida instrumentada
que ese sea el origen de cada caso.

Datos relevantes confirmados en el ejecutable:

- La lista de ejércitos del país comienza en `country+0x7B4`.
- `FUN_0068AA10` recibe el mundo en `ECX` y el ejército como argumento de pila.
  La rutina elimina vínculos del país y otras listas relacionadas antes de
  destruir el objeto; es preferible a borrar nodos o memoria manualmente.
- `Country_DailyUpdate` tiene un recorrido propio de ejércitos, pero el tick
  llama a esa función por el vector de países vivos. Un país que ya no esté en
  ese vector no necesariamente llegará a esa limpieza.

El plugin contiene la opción experimental
`cleanup_armies_of_landless_countries=1`, que se instala en el callsite diario
de economía (`0x00683AB1`) y, después de la función original, escanea la tabla de
países y destruye ejércitos de todos los objetos registrados cuyo vector de
provincias está vacío. El tag `REB` queda siempre excluido: el motor modela a
los rebeldes como un `CCountry` real sin provincias, así que sin la excepción la
limpieza borraría sus brigadas y las revueltas desaparecerían. La comprobación
usa los mismos tres bytes del tag en `CCountry+0x1C` que compara el juego
(`v2game.exe` `0x00451BBF`: `cmp 'R'`, `cmp 'E'`, `cmp 'B'`). El INI la deja en
`0` de forma predeterminada. Puede afectar países sin tierra que conserven
fuerzas por diseño; se recomienda una copia de la partida y revisar
`v2dll_country_daily_optimizer.log`. La opción está en el **código fuente**; la
DLL no se ha compilado en este entorno.

Esta limpieza no prueba que cada ejército encontrado sea una unidad fantasma ni
que todos los países vacíos deban eliminar sus fuerzas. Para una solución más
selectiva convendría identificar en Ghidra el evento de anexión/transferencia,
seguir el propietario antes y después, y limitar la limpieza al país absorbido.

## Opciones actuales del plugin

Archivo `v2dll_country_daily_optimizer.ini` dentro de la carpeta del mod activo:

```ini
[CountryDailyOptimizer]
skip_empty_country_daily_update=0
skip_empty_country_prepass=0
cleanup_armies_of_landless_countries=0
render_thread_core=0
ai_thread_core=0
prefetch_country_relations=0
optimize_ai_target_lookup=0
great_nations_count_override=0
keep_puppets_when_great_powers=0
block_puppets_from_great_powers=1
disable_log=0
disable_map_3d_scene_render=0
loading_screen_throttle=1
loading_screen_throttle_ms=50
fast_file_checksum=1
fast_texture_cache=1
fast_flags_cache=1
fast_file_io=1
fast_startup=1
event_scan_interval_days=2
prefetch_pop_reset_chain=0
prefetch_pop_culture=0
prefetch_pop_religion=0
```

| Opción | Acción | Riesgo/consecuencia |
|---|---|---|
| `skip_empty_country_daily_update` | Omite `Country_DailyUpdate` para un país sin provincias. El tag `REB` está exento para no congelar la lógica rebelde. | Puede saltar lógica diaria importante para países exiliados o sin tierra (salvo `REB`). |
| `skip_empty_country_prepass` | Omite `Country_PrePass` para un país sin provincias. El tag `REB` está exento. | Puede cambiar transferencias o lógica de relaciones entre países (salvo `REB`). |
| `cleanup_armies_of_landless_countries` | Destruye ejércitos de países registrados sin provincias, después del tick. El tag `REB` está exento para no borrar a los rebeldes. | Puede borrar fuerzas legítimas de países sin tierra (salvo `REB`). |
| `render_thread_core` | Temporalmente fija el hilo actual al entrar a `Render_MapFrame` y restaura su máscara al salir. `0` desactiva; `2`/`3` seleccionan el segundo/tercer procesador lógico. | No paraleliza el render; solo cambia qué procesador lógico ejecuta ese mismo hilo. Puede no mejorar o empeorar el pacing. |
| `ai_thread_core` | Fija temporalmente el hilo que ya ejecuta `AI_FrameUpdate` al procesador lógico indicado y restaura su afinidad al terminar. | No crea otro hilo ni reparte el trabajo. Puede no mejorar o empeorar el rendimiento. |
| `prefetch_country_relations` | Activa los hooks experimentales de prefetch para relaciones y pares de países. | No reduce las iteraciones; añade lecturas e instrucciones y puede empeorar. Apagado por defecto. La variable `V2DLL_PREFETCH_RELATION_HOTSPOTS=1` también lo activa. |
| `optimize_ai_target_lookup` | Sustituye la búsqueda enlazada de pertenencia de `AI_TargetScan` por un conjunto temporal de 683 bits por invocación/hilo. | Apagado por defecto; cambia el algoritmo de búsqueda. Los sitios se validan por bytes, y listas inválidas o demasiado largas vuelven a la búsqueda nativa. Compilar y comparar en la misma partida antes de usarlo normalmente. |
| `great_nations_count_override` | Si es distinto de cero, cambia `GREAT_NATIONS_COUNT` en `common/defines.lua` de la carpeta del mod activo al iniciar el plugin. | `0` no escribe el archivo; acepta `1..32`. Por encima de `8` instala el límite de visualización para que las ventanas no busquen controles inexistentes; las GP 9+ siguen activas pero no se muestran en diplomacia/producción. Valores mayores de `32` se corrigen a `32`. Crea una copia inicial `.v2dll.bak` y requiere reiniciar el juego. |
| `keep_puppets_when_great_powers` | Conserva el vínculo con el señor cuando el títere asciende a gran potencia; deja activo el nuevo rango y omite solo la rama nativa que elimina la relación. | Apagado por defecto. Algunos sistemas pueden asumir que una gran potencia no tiene señor; validar diplomacia, guerras y comportamiento del sujeto en una copia de la partida. Hook limitado a los bytes analizados para Victoria II 3.04. |
| `block_puppets_from_great_powers` | Impide que un país con señor (`country+0xCFC != 0`) ascienda a gran potencia, aplicando la misma exclusión que el juego usa para países de una sola provincia (`country+0xE4C <= 1`). | Activado por defecto (`1`). Sustituye tres `CMP` nativos por llamadas validadas; si alguno de los tres bytes no coincide, no se aplica ninguno y queda el comportamiento nativo. Un títere ya marcado como gran potencia se degrada en la siguiente reconstrucción de listas económicas, igual que un país de una provincia. |
| `disable_log` | Silencia el archivo `.log` del plugin y sus mensajes enviados al logger de V2DLL. | El `.log` existente queda intacto, pero no recibe nuevas líneas hasta reactivar el log. |
| `disable_map_3d_scene_render` | Nombre heredado; salta el pase de lotes `FUN_00999BB0` desde `Render_MapFrame`. | No es culling; puede ocultar contenido visible y sus lotes no están totalmente clasificados. |
| `loading_screen_throttle` | Activa el limitador de redibujado de la pantalla de carga (portado de CK2/EU4 3.5): engancha `CEU3Graphics::ShowBasicLoadText` (VA `0x007E1210`) y omite el redibujado si el paso de carga no cambia el fondo y pasó menos de `loading_screen_throttle_ms` (por defecto `50`) ms desde el último fotograma dibujado. | Activado por defecto (`1`). Solo afecta a la pantalla de carga; no cambia el estado de la partida ni el checksum. El hook valida el prólogo (`55 8B EC 83 E4 F8`); si difiere, conserva el comportamiento nativo. `loading_screen_throttle=0` lo desactiva. |
| `fast_file_checksum` | Acelera el cálculo de checksum del arranque ("Creating checksum for all files") manteniendo el resultado exacto: engancha `FUN_009DA400` (checksum por archivo, con lectura Win32 directa y caché `v2dll_checksum_cache.bin` junto al plugin), reemplaza `FUN_009939A0` por una versión SSE2 exacta y sustituye `FUN_009DA4B0` por un recorrido directo de directorios que replica la semántica de PHYSFS (overlay mod→juego, filtro `replace_path` solo en el directorio exacto). | Activado por defecto (`1`). El checksum registrado es idéntico al nativo (compatible en multijugador); si algún prólogo no coincide o la resolución es ambigua, usa la rutina original. La caché se puede borrar para forzar un cálculo en frío. `fast_file_checksum=0` restaura el camino nativo. |
| `fast_texture_cache` | Cachea como DDS las texturas creadas por `D3DXCreateTextureFromFileInMemoryEx` (export real de `d3dx9_41.dll`): llamadas con pool *managed*, sin usage/color key/paleta, tamaño por defecto, `MipLevels` = `-3`/`1`, `Format` = `0`/`DXT1` y entrada ≥256 KiB. La clave es un hash del contenido de entrada más los parámetros; guarda la textura exacta (todos los mips, formato real) y el `D3DXIMAGE_INFO` en un sidecar `.info` dentro de `v2dll_texture_cache\`. Los atlas `gfx/flags/flagfiles*.tga` se sirven directamente desde su DDS cacheado mediante alias por ruta+tamaño+mtime. | Activado por defecto (`1`). La textura resultante y el `D3DXIMAGE_INFO` son idénticos a los nativos; solo se evita decodificar/comprimir cada arranque. La carpeta de caché (~125 MB con el mod de prueba) se puede borrar en cualquier momento. El hook valida el prólogo `8B FF 55 8B EC` del export; si no coincide, no se instala. `fast_texture_cache=0` restaura el camino nativo. |
| `fast_flags_cache` | Responde `PHYSFS_exists` (RVA `0x721820`) y `PHYSFS_getLastModTime` (RVA `0x721840`) para rutas bajo `gfx/flags/` sin pasar por PHYSFS: las rutas inexistentes devuelven `0` directamente, las existentes se sondean en el overlay usuario→mod→juego y el mtime se calcula con `GetFileAttributesExA` + la misma conversión que PHYSFS (`FileTimeToSystemTime`→`SystemTimeToTzSpecificLocalTime`→`_mktime64`), con caché por ruta. | Activado por defecto (`1`). Devuelve exactamente los mismos valores que PHYSFS; `gfx/flags` es contenido de solo lectura que el juego no modifica en ejecución. Los hooks validan sus prólogos (`55 8B EC 8B 45 08` y `55 8B EC 83 EC 14`); si difieren, conservan las funciones nativas. `fast_flags_cache=0` lo desactiva. |
| `fast_file_io` | Sustituye las llamadas PHYSFS de la carga por E/S Win32 directa cuando hay ≤1 mod activo: engancha los wrappers de `patch.dll` (`openRead`, `read`, `close`) y los exports `seek`, `fileLength`, `flush`, `setBuffer`, `write`, `getRealDir`, `isDirectory`, `exists`, `getLastModTime`. Las rutas relativas limpias se resuelven contra la carpeta de usuario del motor (`Documents\Paradox Interactive\Victoria II[\<user_dir>]`), después la carpeta del mod y después la del juego (orden exacto de búsqueda de PHYSFS) con handles propios y búfer de lectura de 64 KiB; `getRealDir` se responde desde la última apertura o un sondeo directo. | Activado por defecto (`1`). El orden usuario→mod→juego es imprescindible para reutilizar la caché de mapa de cada mod (`map\cache\*` en Documentos): sin la carpeta de usuario, el `map/cache/time` de 1 byte del juego base tapaba el del mod y el motor regeneraba quads y rutas en cada arranque. Cualquier ruta no trivial, error inesperado o más de un mod activo cae a PHYSFS nativo. Cada wrapper valida sus bytes y se omite si difieren. `fast_file_io=0` lo desactiva. |
| `fast_startup` | Elimina dos esperas fijas del arranque: sustituye el benchmark de CPU `FUN_009D80A0` (RVA `0x5D80A0`, ~1 s de busy-wait cuyo único efecto es la línea `CPU speed: N MHz`) por un stub que devuelve `2400`, y cambia el inmediato del `Sleep(1000)` de RVA `0x57CAB8` (`68 E8 03 00 00 FF 15 ...`) a `200` ms. | Activado por defecto (`1`). Validado por prólogo (`55 8B EC 83 E4 F8`) y bytes del call site; si difieren, se conserva el código nativo. No afecta al estado de la partida ni al checksum. `fast_startup=0` lo desactiva. |
| `event_scan_interval_days` | `2` conserva el escaneo alternado vanilla; `4` escanea la rama de países y provincias cada cuatro días. Compensa el multiplicador MTTH de cada rama. | Puede retrasar eventos sin MTTH hasta dos días y cambia consumo/orden del RNG; en multijugador todos deben usar el mismo valor. |
| `prefetch_pop_reset_chain` | Prefetchea el siguiente pop y las líneas escritas por `FUN_0095EBF0`, en el recorrido de `FUN_004B9C60`. | Independiente de cultura/religión. No altera valores, pero puede aumentar tráfico de caché. Apagado por defecto. |
| `prefetch_pop_culture` / `prefetch_pop_religion` | Activa por separado hints para los punteros en `pop+0x6C` / `pop+0x70` y los objetos referenciados. | No mueve el cálculo a otro hilo y puede añadir tráfico de caché. Apagadas por defecto. |

### Condición `date` (`[ScriptExtensions]`)

`[ScriptExtensions] date_trigger=1` añade `date = MM/DD/YYYY` a los bloques de
trigger (`potential`, `allow`, `trigger` de eventos, etc.). Funciona como `year`
pero con día exacto: es falso antes de esa fecha y verdadero desde ese día en
adelante. Dentro de un `NOT`, `NOT = { date = 02/22/1838 }` es verdadero solo
antes de esa fecha; combinando las dos formas se limita el evento a una ventana,
y con un segundo `NOT` a un solo día. El tooltip de la decisión muestra
`date = 01/21/1837`. Formatos aceptados: `MM/DD/YYYY` (`01/21/1837`),
`YYYY.MM.DD`, `YYYY/MM/DD`, `YYYY-MM-DD` y `DD/MM/YYYY` cuando el primer número
es mayor que 12. El calendario del juego tiene años de 365 días, sin bisiestos.
Una fecha inválida se registra en el log y nunca se vuelve verdadera por sí
sola; dentro de un `NOT` eso la hace siempre verdadera, así que hay que corregir
la fecha cuando el log avise.

Internamente engancha `TriggerBlock_AddChild` (`FUN_008B33E0`, RVA `0x4B33E0`):
para el token `date` (`0x2A1`) crea un `has_country_flag` (token `0x40A`) para
que el parser guarde el texto tal cual, cachea el día objetivo en los cuatro
bytes libres del objeto (`+0x34`) y sustituye la vtable por una copia privada
cuyo Evaluate compara `world+0xB0C / 24` con ese día y cuyo tooltip imprime la
sintaxis. Si el hook de `FIX_PROVINCE_FLAGS` ya está instalado en la entrada de
la fábrica, se encadena a él; si no, usa un trampolín local. Todos los
participantes de una partida multijugador deben usar el mismo valor.


### Eventos que no esperan al cambio de mes (`[Events]`)

`[Events] fire_on_time=1` hace que un evento cuyo trigger dependa del calendario
(`date`, `year` o `month`) sea candidato en cuanto llega la fecha, sin esperar al
siguiente cambio de mes. El juego reconstruye las listas de candidatos de cada
país/provincia solo una vez al mes en `FUN_008A78D0` y añade un evento únicamente
si su trigger ya era verdadero en ese momento; por eso un `date = ...` que se
cumple a mitad de mes no se escanea hasta el mes siguiente. El plugin sustituye
los dos `JZ` de la puerta de candidatos (RVA `0x4A79FA` país y `0x4A7BC3`
provincia) por un thunk que también añade el evento cuando su árbol de trigger
contiene una hoja `date`/`year`/`month`. El escaneo diario sigue evaluando el
trigger completo antes de disparar, así que solo cambia la elegibilidad, no el
resultado. Los eventos de país se escanean en días impares y los de provincia en
pares, de modo que un evento con condición de fecha se dispara en el siguiente
día de escaneo de su ámbito. Los triggers que no dependen del calendario (dinero,
flags, guerra, etc.) conservan la reconstrucción mensual nativa.

### Modificadores inexistentes (`[ScriptExtensions]`)

`[ScriptExtensions] guard_missing_modifiers=1` evita el crash cuando
`add_country_modifier`, `add_province_modifier`, `remove_country_modifier`,
`remove_province_modifier`, `has_country_modifier` o `has_province_modifier`
nombran un conjunto que no existe en `common/event_modifiers.txt` (o en las
listas de modificadores estáticos). El parser nativo guarda un puntero nulo y el
tooltip del efecto/trigger lo desreferencia al mostrar el nombre. El plugin
sustituye los cuatro slots de tooltip de efecto (`+0x24`) y los dos de tooltip
de trigger (`+0x28`) por guards que comprueban el puntero, escriben
`INVALID MODIFIERS` y devuelven; en los efectos además liberan el `std::string`
pasado por valor, igual que la ruta nativa "nada que mostrar". Los slots de
ejecución nativos ya son seguros con puntero nulo, así que el efecto se ignora
sin hacer nada. Las vtables se validan contra los punteros de Victoria II 3.04;
si alguna no coincide, ese slot queda nativo y se registra en el log.

Además, el plugin engancha el slot de inicialización de los efectos de añadir
(`+0x10`, `FUN_00881260`) y de quitar (`+0x1C`, `FUN_008820D0`). Después de
ejecutar el init nativo, el hook lee el ID resuelto (`+0x24` en add, `+0x20` en
remove); si es cero, escribe en el log
`guard_missing_modifiers: MISSING MODIFIER '<nombre>' in <add|remove>_<country|province>_modifier`
usando el nombre que todavía está en `contexto+0x22C`. Así se identifica el
modificador que falta y el efecto que lo referencia. Los antiguos mensajes
`SKIP ... has no provinces` por país se han eliminado porque solo describían
tags sin provincias esperados; se conserva el resumen cada 1000 llamadas.

### Botón de expulsión solo para el anfitrión (`[Multiplayer]`)

`[Multiplayer] host_only_kick=1` habilita dos botones de expulsión y los deja
solo en el anfitrión: el de la pantalla de lobby previa a la partida y el del
panel de Tab en partida.

**Lobby previo.** El `button_kick` de la entrada se deja en la posición vanilla
de `interface/ingamelobby.gui` (`205,2`). Versiones anteriores lo movían a
`(23,5)` en tiempo de ejecución, justo encima de `player_shield`, por eso parecía
dibujado sobre la bandera y se comía el clic. Las claves `kick_button_x` /
`kick_button_y` ya no se usan. El clic usa el manejador nativo `button_kick`, así
que expulsar recorre el mismo camino que abandonar el lobby (`FUN_00698660` →
`FUN_00696360`, que quita la entrada y envía los eventos de red
`0x18D`/`0x496`).

Cada entrada del lobby (`CLobbyHumanItem`) mide `0x4C` bytes: `+0x00` vtable
principal, `+0x1C` vtable secundaria `0x00E0B3C4`, `+0x20` control ventana,
`+0x28` byte "no es el jugador local" y `+0x2C` puntero al nombre. El slot
`+0x28` de la vtable secundaria (VA `0x00E0B3EC`, RVA `0x00A0B3EC`) apunta a
`FUN_00693D20` (RVA `0x00293D20`), el refresco de la entrada: actualiza el layout
de la ventana y, solo si `+0x28 != 0`, hace `GetControl("button_kick")` y
`Show()`. El plugin sustituye ese slot por un hook `__fastcall` (la función
nativa termina en `RET`, sin argumentos en pila) que:

1. Si `host_only_kick` está activo y el rol de sesión (`DAT_012589AC`, RVA
   `0x00E589AC`; `1` = anfitrión/servidor, `2` = cliente, `0` = un jugador) no
   es `1`, pone a cero el byte `entry+0x28`. Así el refresco nativo nunca
   muestra el botón en los clientes.
2. Llama al refresco original. El plugin ya no mueve el control: la posición
   sale del `.gui` y se queda en `(205,2)`.

El rol se lee en cada refresco, no al instalar el parche, así que el mismo
binario sirve para anfitrión y clientes sin configuración distinta. Para
desactivar la función por completo basta `host_only_kick=0`. El botón no cambia
la simulación, pero el clic sí altera la partida, así que el resto de jugadores
debe conocer la regla.

**Panel de Tab en partida.** El panel de Tab es `chat_window` (botones de
filtro `none/allies/foes/all` y `chat_message`), con el registro `chat_list`
como historial de chat (en `(5,115)`), no como lista de jugadores.
`FUN_0064F850` (RVA `0x0024F850`, `__stdcall(gameObj)`) construye las filas de
jugador y las guarda en `gameObj+0x1618`; las banderas/nombres son hijos de
`chat_window` y empiezan en `(90,30)` (`chat_shield_start`). Con menos de 5
jugadores usa la plantilla `player_entry`; con 5 o más, `short_player_entry`.
El plugin engancha las dos llamadas de `FUN_0064F850` (`RVA 0x00255470` y
`0x00257E31`, bytes `E8 DB A3 FF FF` y `E8 1A 7A FF FF`) con un `__stdcall`
que ejecuta la función nativa y después recorre las filas:

1. Camina en paralelo la lista de filas (`gameObj+0x1618`; nodo: `[0]` ventana,
   `[1]` anterior, `[2]` siguiente) y la lista de jugadores de la sesión
   (`DAT_012588e8+0x18`; siguiente en `+0x3C`), igual que el constructor nativo.
   En cada fila busca el control `v2dll_kick`. Los getters de la ventana
   (`CFixedWindow`) son **por tipo**: `+0x38` botón (`guiButtonType`), `+0x3c`
   texto, `+0x40` edit, `+0x44` icono y `+0x48` checkbox. El constructor nativo
   usa `+0x48` para `shield` y `+0x44` para `minishield_strikeout`
   (`0x00650301` / `0x00650334`), por eso `+0x48` nunca encontraba un botón.
   El plugin prueba `+0x38`, `+0x40`, `+0x48`, `+0x44` y `+0x3c` y se queda con
   el primer control que valida (puntero legible, vtable dentro de la imagen y
   primer slot de código); así no depende de una única ranura. **No se usa
   `+0x34`**: en esta clase es el *create-or-find* y revienta mientras la fila
   se está construyendo. El `v2dll_kick` es un botón **nuevo e independiente**
   declarado en `interface/menubar.gui`, dentro de `player_entry` (`22,-13`,
   encima del nombre) y de `short_player_entry` (`7,-13`, encima de la
   bandera). No se usa el `button_kick` nativo.
2. Decide la visibilidad: el botón solo se muestra si el rol de sesión
   (`DAT_012589AC`; `1` = anfitrión) es `1` y la fila no es el jugador local.
   El jugador local se resuelve como `FUN_0068B610`: `DAT_012588e8+0xB24` →
   vtable `+0x44` → objeto `+0x6C` (id); como respaldo se compara el puntero
   del nodo devuelto por `FUN_0068B610` (RVA `0x0028B610`). En esta ruta solo
   se escribe el byte de visibilidad `control+0x4F` (el que lee el render,
   `0x009A3CCC`) y **no** se llaman `Show()`/`Hide()` (`0x009EFEF0` /
   `0x009EFEB0`): esos slots avisan a la ventana padre
   (`[control+0xA0]->vtable[0x34]`, `0x009A34F0`) y reentran el layout justo
   mientras se recorre la lista de filas. El byte basta para dibujar u ocultar.
3. Registra un delegado por fila `{vtable 0x00E0A560, self = RowKickTarget*,
   handler}`. El slot 2 de esa vtable (`0x00737D00`) llama al handler con
   `ECX = self` y sin argumentos de pila. **El objeto debe medir 0x30 bytes**:
   la misma vtable tiene otros siete slots que saltan a `+0x0C`, `+0x10`,
   `+0x14`, `+0x18`, `+0x20` y `+0x28`, y el motor los despacha con eventos de
   actualización/ratón. Con un delegado de 12 bytes esos campos caían en el
   delegado siguiente (o fuera del array), de modo que el juego saltaba a un
   puntero de `.rdata` o llamaba al handler de otra fila: eso era el cuelgue al
   abrir el Tab. Los campos `+0x0C … +0x2C` van a nulo, y cada slot nativo
   comprueba el nulo antes de saltar, así que cualquier evento que no sea el
   clic es inofensivo. `RowKickTarget` guarda `gameObject`, el nodo del
   jugador, su id (`+0x1C`), el tag (`+0x20`) y el índice de país (`+0x24`). Al
   ser `self` un puntero propio, cada botón sabe exactamente a qué jugador
   expulsa; no hay que seleccionar el nombre primero.

Al pulsar un botón, el handler vuelve a comprobar el rol (solo `1` =
anfitrión), rechaza el id local y recorre otra vez la lista de la sesión para
refrescar id/tag/país desde el nodo vivo; si el jugador ya no está, ignora el
clic (la fila puede sobrevivir al jugador). Después:

1. Localiza la sesión por el idler activo:
   `DAT_012588e8+0xB24 -> vtable+0x44` (objeto de red) y
   `[objetoRed+0x38]` (sesión). Es la cadena que usa el motor en todas partes
   (`FUN_0064F850` en `0x64FD04`, kick nativo `FUN_007746F0` en `0x77471D`) y
   la misma que resuelve el id local. **No** vale la vtable del objeto de chat
   (`gameObj->vtable+0x44`): devuelve un objeto distinto y el kick se quedaba
   en un `return` silencioso.
2. Encóla la conexión para cierre con `FUN_009B1100` (RVA `0x005B1100`),
   exactamente como el kick nativo (`FUN_007746F0` en `0x77472E`, justo antes
   del borrado). Toma el objeto de red en `ESI` y el id en `EDX` (por eso va por
   un thunk *naked*), mapea el id a un id de conexión con `sesión->vtable+0x44`
   y añade la conexión a la lista de cierre del objeto de red (`+0xE8`).
   **Sin este paso el jugador sale de la lista de la sesión pero el socket no
   se cierra y el cliente sigue jugando.** Va antes de marcar al jugador como
   perdido para que el mapeo id→conexión vea el nodo de conexión intacto.
3. **Marca al jugador como "perdido" con `FUN_009B0F50`** (RVA `0x005B0F50`,
   `__stdcall`, `ret 8`, argumentos `(objetoRed, idJugador)`). Es el mismo
   manejador que el motor ejecuta cuando un cliente se rinde o se desconecta:
   marca el nodo de conexión, pone `objetoRed+0x64 = 1` y añade el id a la cola
   de perdidos `objetoRed+0x70` (nodos `+0` id, `+4` prev, `+8` next; cola en
   `+0x74`, contador en `+0x78`). Si el id no aparece en la lista de conexiones
   (`+0x58`) la cola queda vacía y el diálogo no se muestra (se registra en el
   log). Esta cola es exactamente lo que consume el diálogo nativo.
4. **Crea y muestra el diálogo de jugador perdido** con la ruta nativa:
   - idler = `DAT_012588e8+0xB24`; la ventana vive en `idler+0xB54`.
   - Si ya había una ventana de un kick anterior se oculta (`window+0x08 ->
     +0x18`, puntero de `Hide` en `+0x38`) y se **recrea**: el constructor
     nativo siempre asigna una ventana nueva, y reutilizarla acumularía los
     nombres de kicks anteriores en la lista `+0x90`.
   - La ventana se crea llamando al slot `+0x108` de la vtable del idler
     (`FUN_0064EF50`, RVA `0x0024EF50`). El plugin engancha ese slot solo para
     instalar la protección del botón `CONT_AI` (ver abajo).
   - Se rellena con `ventana->vtable[1](ventana, 5)` (`FUN_006491D0`, RVA
     `0x002491D0`, modo `5`): drena la cola `objetoRed+0x70`, copia cada jugador
     a la lista `ventana+0x90` (id en `+0x1C`, next en `+0x3C`), manda el
     `CAddPlayer` nativo (así todos los clientes quitan al jugador de sus
     listas), rellena la lista `{tag,país}` de `ventana+0xA0` y muestra la
     ventana. El país y el nombre que ve el host salen de aquí.
   - Se hace **antes** del borrado de sesión, porque el modo 5 resuelve el
     jugador con `FUN_0068B500(DAT_012588e8, id)` y necesita que siga en la
     sesión.
5. Llama al slot `+0x40` de la vtable de sesión con el id del jugador objetivo:
   es la misma llamada que usa el kick nativo del lobby para quitarlo y
   desconectarlo; el cliente expulsado vuelve al frontend, igual que si hubiera
   pulsado *Resign*. **No se envía `CStartAICommand` automático**: la IA la
   asigna el host con el botón nativo `CONT_AI` del diálogo (que consume la
   lista `{tag,país}` de `ventana+0xA0`).

En los clientes los botones se ocultan escribiendo solo el flag de visibilidad
(`control+0x4F = 0`, sin llamar a `Hide()`, que notifica al padre y reentra en el
layout durante el rebuild) y el handler se ignora aunque llegue un clic. Antes de
registrar el delegado se recorre la lista de listeners (`control+0x54`: cabeza en
`+0x04`, siguiente del nodo en `+0x08`, delegado en `+0x00`) para no añadirlo dos
veces.

**Botón `CONT_AI` (dejar el país a la IA).** El botón es el `quit_button` del
`.gui`; `FUN_00648CC0` lo enlaza con `FUN_0064A580` y guarda el glue en
`ventana+0x64` (`{vtable, self, handler}` con el handler en `ventana+0x6C`). El
handler nativo envía un `CStartAICommand` (`0x18D`) por cada par `{tag,país}` de
`ventana+0xA0`; cada peer lo aplica con `FUN_00687A70`, que **no valida nada**:

```c
*(uint32_t *)(*(uint32_t *)(juego + 0xAEC) + pais * 4) = 0;
*(uint32_t *)((*(uint32_t **)(DAT_012587e4 + 4))[pais] + 0x208) = ia;
```

Si el par es viejo (o `juego+0xAEC` todavía no existe, p. ej. en el lobby) la
escritura pasa por basura y el juego cae al pulsar el botón. El plugin
redirige `ventana+0x6C` a `v2dll_PlayerLostAiClicked`, que:

1. Valida que `juego+0xAEC`/`+0xAF0` existan, que `país < nº de países` y que
   `(DAT_012587e4+4)[país]` sea un objeto de país legible.
2. Registra en el log cada par (`CONT_AI pair N: node=... tag=... country=...`)
   y el estado del mundo (`ai-array=...`, `countries=...`, `world-ready=...`).
3. Si todo es válido, **aplica primero la IA en local** llamando a
   `FUN_00687A70(juego, tag, país)` para cada par, dentro de `__try/__except`.
   Es la misma función que ejecuta cada peer al recibir el evento, y repetirla
   es inocuo (`FUN_00687A70` sale en cuanto existe una IA para ese país). Si
   falla, el `CStartAICommand` **no se envía** y ningún cliente puede caer.
4. Si la aplicación local va bien, reejecuta el handler nativo
   (`FUN_0064A580`) dentro de `__try/__except`: vuelve a aplicar (no-op) y
   envía el `CStartAICommand` para que todos los peers converjan.
5. Si algo no cuadra, libera la lista `+0xA0`, oculta la ventana y escribe
   `CONT_AI refused: ...` (o `CONT_AI pre-apply faulted ...`) sin enviar el
   `CStartAICommand`.

**Log del kick.** Todo el flujo escribe en `v2dll_country_daily_optimizer.log`
(el mismo fichero del plugin, junto al INI) con el prefijo `kick:` y también se
reenvía al log del lanzador. Líneas útiles:

- `row slot N -> row=... player=... id=... tag=... country=... button=...
  (getter +0x38)`: mapeo fila→jugador al reconstruir el Tab (solo las 12
  primeras reconstrucciones, para no inundar el fichero). El `getter` dice qué
  ranura del vtable devolvió el botón; lo normal es `+0x38`.
- `row 0x... vt=0x... (rva=0x......) has no v2dll_kick control (... shield=...
  minishield=... name=... name_label=...)`: la fila no tiene el botón.
  `shield=1 minishield=1 name=1 name_label=1` confirma que el `menubar.gui`
  cargado sí es el de la plantilla (`name` es un `guiButtonType` que ya existía,
  así que `name=1` valida el getter `+0x38`); si además no aparece
  `v2dll_kick`, al fichero cargado le falta el bloque del botón.
- `row button clicked (slot=N ...)`: qué slot recibió el clic. Si el `id` no es
  el del jugador cuya fila se pulsó, el problema es el emparejamiento
  fila/jugador, no la red.
- `kick target '<nombre>' (node=... id=... tag=... country=...)`: jugador real
  que se va a expulsar.
- `lost queue: queued=1 in-queue=1 idler=0x...`: el jugador entró en la cola de
  perdidos nativa. Si `in-queue=0`, el id no estaba en la lista de conexiones
  (`objetoRed+0x58`) y el diálogo no se mostrará (el kick seguirá cerrando la
  conexión).
- `player-lost dialog shown=1 for '<nombre>' (... tag=... country=...)`: el
  diálogo nativo se creó y se mostró con ese jugador; el host ya puede pulsar
  `CONT_AI` o `continue`.
- `network object=... vtable=...; session=... vtable=...; send=... remove=...
  connection-id=...`: objetos de red resueltos y direcciones de los slots.
- `removing player id N (... connection queued=... connection id=...)`: el
  `connection id` es lo que devuelve `sesión->vtable+0x44`; **si sale `-1` la
  sesión no conoce ese id** y el kick no puede funcionar.
- `after removal, player id N still listed=0|1`: confirma si el borrado se
  aplicó de verdad.
- `kick done: '<nombre>' (...) lost dialog=1, connection closed; AI left to the
  host (CONT_AI)`: resumen final.


### Checksum de arranque rápido (`fast_file_checksum`)

La fase "Creating checksum for all files" de `InitializeHistoryDatabase` se
apoya en tres funciones:

- `FUN_009DA4B0` (VA `0x009DA4B0`, `__fastcall(self, dir, ext, recursive)`,
  `RET 0xC`) recorre un directorio con `FUN_00992240` (enumeración PHYSFS con
  filtro de extensión) y suma el resultado de `FUN_009DA400` de cada archivo en
  `self+0x10`. Si `recursive != 0`, enumera subdirectorios con `FUN_00991F90`
  y se llama a sí misma. Las llamadas del arranque se repiten (por ejemplo
  `common` con `.txt` recursivo y luego `common/countries`), de modo que algunos
  archivos se suman dos veces; el reemplazo conserva esa multiplicidad.
- `FUN_009DA400` (VA `0x009DA400`, `__fastcall(std::string* path)`): checksum
  de un archivo virtual. El plugin resuelve la ruta física en el overlay activo
  (carpeta(s) del mod y después la carpeta del juego), lee el archivo con
  `CreateFileA`/`ReadFile` y calcula el mismo par de 16 bits que
  `FUN_009939A0` (SSE2 exacto, con el caso especial `0xFFFF`). El resultado se
  guarda por ruta física en minúsculas + tamaño + mtime en
  `v2dll_checksum_cache.bin` junto al plugin (cabecera `VCC2`, versión 1).
- `FUN_009939A0` (VA `0x009939A0`, RVA `0x5939A0`, checksum de stream) se
  sustituye por la misma rutina SSE2; se mantiene como respaldo para llamadas
  que no pasan por `FUN_009DA400`.

Semántica del overlay replicada en el recorrido directo (`FUN_009DA4B0`):

- Los montajes se combinan por nombre exacto (sensible a mayúsculas): un
  archivo del mod tapa al del juego con el mismo nombre, pero una variante de
  mayúsculas/minúsculas del juego también aparece en la enumeración PHYSFS y se
  suma (ambas lecturas acaban abriendo el archivo del mod en Windows).
- El filtro de `replace_path` de `FUN_00992240` solo se aplica cuando el texto
  del directorio pedido coincide exactamente con una entrada `replace_path`:
  los archivos directos de ese directorio se limitan al mod. Los
  subdirectorios (`history/provinces/africa`, etc.) no coinciden con la entrada
  y vuelven al overlay normal mod→juego, por lo que algunos archivos solo del
  juego siguen entrando. El reemplazo reproduce esa regla literalmente.
- Si aparece cualquier disposición inesperada, la resolución es ambigua (varios
  mods) o falla la lectura, se llama a la rutina nativa mediante el trampolín.

Medición en la máquina de prueba (Victoria II 3.05 + `Trail of Khans
papusversion`): la fase pasó de ~10,4 s (variaba 8–10,4 s con el limitador de
pantalla y el SSE) a 0,77 s en frío y 0,25 s en caliente, con el mismo checksum
`192421123`. Con el resto de optimizaciones de arranque activas, el tiempo
total de carga es ~11,5–12,1 s en caliente (ver más abajo).

### "Loading Flags": atlas de banderas y validación (`fast_texture_cache`, `fast_flags_cache`)

"Loading Flags" (`FUN_007E0C00`, VA `0x007E0C00`) recorre las listas de
conjuntos de banderas y llama 12 veces a `FUN_007E3900` (VA `0x007E3900`,
`RET 0x14`). En cada llamada:

- `FUN_007E1DC0` (VA `0x007E1DC0`) valida si el atlas cacheado está al día.
  Construye las rutas de `flagfiles*.txt/.tga`, comprueba con `PHYSFS_exists`
  (RVA `0x721820`, también a través del envoltorio `FUN_00991930`) que existan,
  abre el `.txt`, recorre la lista de banderas (~400 entradas) comparando
  contra el registro esperado y consulta `PHYSFS_getLastModTime` (RVA
  `0x721840`) para decidir si algún archivo de bandera es más nuevo que el
  atlas. Si todo está al día devuelve `0`.
- Con caché válida (`AL == 0`), `FUN_007E3900` carga el atlas desde disco y lo
  pasa a `D3DXCreateTextureFromFileInMemoryEx` (VA preferida `0x7E6492`, RVA
  `0x3E6492`). El `patch.dll` de CreatineCore parchea en caliente ese CALL para
  saltar a su envoltorio (`patch.dll+0x1E9F0`), que fuerza `Format = 'DXT1'`
  (`0x31545844`) cuando el juego pasa `D3DFMT_UNKNOWN`. Por eso D3DX decodifica
  el TGA de 2048×2048 (o 2048×1024) y comprime el atlas completo a DXT1 en CPU
  en cada arranque (~0,4–0,6 s por atlas; las muestras de EIP caen en las
  rutinas internas de compresión de `d3dx9_41.dll`, no en llamadas D3DX
  visibles por el IAT de `v2game.exe`).

#### Caché genérica de texturas D3DX (`fast_texture_cache`)

`fast_texture_cache` engancha el export real
`D3DXCreateTextureFromFileInMemoryEx` de `d3dx9_41.dll` (VA obtenida con
`GetProcAddress`; prólogo `8B FF 55 8B EC`). Además de los atlas de banderas,
muchas texturas del mapa y de la interfaz (`colormap_water.dds`,
`colormap_political.dds`, `texturesheet*.tga`, `borders*.dds`, fondos de UI…)
pasan por esa misma función y cuestan entre 0,3 y 1,7 s cada una la primera
vez. Por eso la caché es genérica:

- Una llamada es cacheable si `pool = D3DPOOL_MANAGED (1)`, `usage = 0`,
  `colorKey = 0`, sin paleta, `size >= 262144` bytes, `Format` =
  `D3DFMT_UNKNOWN (0)` o `DXT1 (0x31545844)`, `MipLevels` =
  `D3DX_FROM_FILE (-3)` o `1`, y `width`/`height` por defecto (`-1`/`-2`).
  Las entradas que ya son DDS con `Format` forzado no se vuelven a cachear.
- La clave es un hash de 64 bits de todo el contenido de entrada más los
  parámetros de la llamada:
  `%hash%_%08X_%08X_%08X_%08X_%08X_%08X.dds` (format, mipLevels, width,
  height, filter, mipFilter) dentro de
  `z_CreatineCore\dll_Submods\v2dll_texture_cache\`.
- En el primer arranque (fallo de caché) se llama a D3DX con la entrada
  original, se leen todos los niveles de mip de la textura resultante
  (`GetSurfaceLevel` + `LockRect` sobre la textura *managed*), se construye un
  DDS con el formato real de la superficie y los mips exactos (cabecera de 128
  bytes, `caps` en el offset 108, `LINEARSIZE` para formatos comprimidos) y se
  guarda de forma atómica (`*.tmp` + `MoveFileEx`). El `D3DXIMAGE_INFO`
  devuelto por D3DX (28 bytes) se guarda en un sidecar `.info`.
- En arranques posteriores se pasa el DDS a D3DX con los mismos parámetros
  (sin decodificar ni recomprimir el original) y se devuelve el `D3DXIMAGE_INFO`
  del sidecar, idéntico al que produciría el archivo fuente. Si el DDS no es
  válido o D3DX falla, cae al camino nativo.

Para los atlas de banderas hay además un alias por ruta: al abrir
`gfx/flags/flagfiles*.tga` (sin distinguir mayúsculas ni `/`/`\`), el VFS
calcula una clave de 64 bits con la ruta virtual normalizada + tamaño + mtime
y busca `alias_%016llx.txt` en la carpeta de caché. Ese archivo contiene el
nombre del DDS cacheado del atlas; si existe, `openRead` sirve directamente el
DDS en lugar del TGA de 16 MB. El hook D3DX reconoce que la entrada ya es un
DDS servido por el VFS, no la vuelve a cachear y restaura el `D3DXIMAGE_INFO`
del TGA original desde el `.info`. El alias se escribe (de forma atómica) tras
comprimir o guardar el atlas. Así "Loading Flags" ya no lee ni hashea los TGA
completos en caliente (baja de ~0,75 s a ~0,37–0,40 s).

#### Caché de metadatos de banderas (`fast_flags_cache`)

`fast_flags_cache` engancha `PHYSFS_exists` (RVA `0x721820`, cdecl de 1
argumento, prólogo `55 8B EC 8B 45 08`) y `PHYSFS_getLastModTime` (RVA
`0x721840`, cdecl, devuelve `int64` en `EDX:EAX`, prólogo
`55 8B EC 83 EC 14`). Solo para cadenas que empiezan por `gfx/flags/`
(sin distinguir mayúsculas): `exists` devuelve `1` si el archivo existe en el
overlay usuario→mod→juego, devuelve `0` directamente si no existe (sin llamar a
PHYSFS) y `getLastModTime` calcula el tiempo directamente desde
`GetFileAttributesExA` con la misma conversión que PHYSFS
(`FileTimeToSystemTime` → `SystemTimeToTzSpecificLocalTime` → `_mktime64`),
cacheando el resultado por ruta en una tabla hash abierta de 8192 entradas
(protegida con `SRWLOCK`). Las rutas fuera de `gfx/flags/` siempre pasan por la
función original.

#### E/S de archivos directa (`fast_file_io`)

`fast_file_io` sustituye las llamadas PHYSFS de la carga por E/S Win32 directa
cuando el montaje es simple (cero o un mod activo). Engancha:

- Los wrappers de PHYSFS que usa `patch.dll`: `openRead` (`patch.dll+0x1E5C0`),
  `read` (`+0x1E710`) y `close` (`+0x1E880`; su prólogo incluye una dirección
  relocalizada, por eso se valida/construye en runtime).
- Los exports de PHYSFS: `seek` (RVA `0x722360`), `fileLength` (`0x7207C0`),
  `flush` (`0x7207E0`), `setBuffer` (`0x722430`), `write` (`0x7222F0`),
  `getRealDir` (`0x721460`), `isDirectory` (`0x7219E0`), `exists`
  (`0x721820`) y `getLastModTime` (`0x721840`).

Orden real del overlay PHYSFS (comprobado en ejecución con
`PHYSFS_getSearchPath`, RVA `0x721270`, y `PHYSFS_getWriteDir`, RVA `0x71FF30`):

1. **Carpeta de usuario**: `Documents\Paradox Interactive\Victoria II` más el
   `user_dir = "..."` declarado en el `.mod` activo (si no hay `user_dir`, se
   usa directamente la raíz `...\Victoria II`). Es el `write dir` y la primera
   entrada de búsqueda. Ahí viven `map\cache\*`, `save games`, `settings.txt`,
   `logs`, etc.
2. **Carpeta del mod activo** (`<juego>\mod\<mod>`), solo si hay un mod.
3. **Carpeta del juego**.

El plugin obtiene la carpeta Documentos con `SHGetFolderPathA(CSIDL_PERSONAL)`
(resuelta dinámicamente en `shell32.dll`) y el `user_dir` leyendo la clave del
`.mod` activo (el mismo archivo que ya se usa para resolver `path`; si no hay
`-mod` en la línea de comandos se busca `<juego>\mod\<nombre>.mod`). Con ≤1 mod
activo, `V2VfsEnsureRoots` construye `g_vfsRoots` en ese orden exacto
[usuario, mod, juego]; con más de un mod la lista queda vacía y todos los hooks
caen a PHYSFS nativo.

Las rutas relativas limpias (`V2VfsMakeRel`) se resuelven directamente en esas
carpetas en orden. Para no pagar una consulta Win32 fallida en la carpeta de
usuario por cada archivo de `history`/`common`/`events`/etc. cuando el mod los
tiene en su propia carpeta, el plugin guarda en una caché negativa (64 entradas,
protegida con `SRWLOCK`) los directorios de primer nivel ausentes en la carpeta
de usuario (`V2VfsUserRootCouldHave`). Los directorios que el juego puede crear
o escribir en ejecución (`gfx`, `map`, `logs`, `music`, `save games`,
`screenshots`) nunca se cachean en negativo y siempre se sondean, de modo que
una caché de mapa o un atlas de banderas generado durante la partida siempre se
ve. Cada `openRead` devuelve un handle propio (magic
`0x56324648`, 'V2FH') con un `HANDLE` de Win32 y un búfer de lectura de 64 KiB;
`read`, `seek`, `fileLength`, `flush`, `setBuffer` y `close` lo reconocen por el
magic (los handles nativos pasan intactos a PHYSFS). `getRealDir` recuerda la
ruta y el índice de raíz de la última apertura para responder sin un nuevo
`GetFileAttributesA`; `isDirectory`, `exists` y `getLastModTime` sondean el
overlay directamente. Cualquier ruta no trivial (absoluta, con `..`, etc.),
error inesperado o más de un mod activo cae a la función nativa. Cada wrapper
valida sus bytes y se omite si no coinciden.

Por qué importa la carpeta de usuario: la caché del mapa (`map/cache/map.bin`,
`all_quads.bin`, `quad_index.bin`, `quad_textures\*.dds`, `time`…) se escribe en
`Documents\...\<user_dir>\map\cache`. El juego base trae un `map/cache/time` de
1 byte y el motor decide si reconstruye la caché comparando el `time` de la
carpeta de usuario con los archivos del mapa. Si el VFS directo solo miraba
mod→juego, `map/cache/time` se resolvía al archivo de 1 byte del juego base en
lugar del `time` de 4 bytes del mod; la caché parecía caducada y el juego
reconstruía `all_quads.bin` y los ~900 `quad_textures` en **cada** arranque
(“Calculating paths…”, “Creating texture for Quad N”, ~23–28 s de
`Quad creation` más ~8–10 s de lógica de mapa). Con la carpeta de usuario
primero, el motor lee el `time` correcto y reutiliza la caché como en el juego
nativo: solo el primer arranque de un mod sin `map/cache` propio la construye;
los siguientes no muestran `Quad creation`, `calculate paths` baja a ~0 y no se
reescriben los `.bin`/texturas (solo `map.bin` y `time`, igual que el juego
nativo). Las cachés del plugin (`v2dll_texture_cache`, `v2dll_checksum_cache.bin`)
son compartidas entre mods y se indexan por contenido o ruta física, así que
cambiar de mod no las regenera.

#### Arranque (`fast_startup`)

`fast_startup` elimina dos esperas fijas ajenas a la carga útil:

- `FUN_009D80A0` (RVA `0x5D80A0`, prólogo `55 8B EC 83 E4 F8`) hace un
  busy-wait de ~1 periodo de `QueryPerformanceFrequency` y su resultado solo se
  usa para la línea `CPU speed: N MHz` del log. El hook de entrada devuelve
  `2400`.
- En RVA `0x57CAB8` el juego llama `Sleep(1000)` con el patrón
  `68 E8 03 00 00 FF 15 <slot IAT relocalizado>`; el plugin cambia el inmediato
  a `200` ms (`VirtualProtect` + `FlushInstructionCache`).

#### Medición final

En la máquina de prueba (Victoria II 3.05 + `Trail of Khans papusversion`, en
caliente y sin carga de fondo), con todas las opciones activas: "before app
init" ~0,95–1,05 s (antes ~2,75 s), "Loading .gfx files" ~0,9–1,1 s,
"Initialise Graphics" ~1,9 s, "Loading History Database" ~0,55–0,70 s (antes
~2,3–4,2 s), "Loading Flags" ~0,37–0,40 s (antes ~6,7–8,7 s), "Initialising
Graphical Map" ~2,8–3,0 s (antes ~5,2–7,7 s) y Total loadtime ~11,5–12,1 s
(antes 47–61 s sin optimizar). El checksum registrado en `setup.log` sigue
siendo `V2 v3.04 + CreatineCore MTK v6.45 (LULV) 192421123`, y el menú
principal y el lobby muestran correctamente las banderas y el mapa.

La caché de texturas generada para el mod son ~180 archivos (~125–130 MB:
~88 `.dds`, sus ~88 `.info` y 5 `alias_*.txt`). Borrarla regenera todo en el
siguiente arranque; esa primera pasada tarda ~18,7 s (comprime y guarda cada
textura) y el siguiente arranque vuelve a ~11,6 s.

Otros mods con la misma DLL (arranques en caliente; la caché de mapa del mod se
genera una sola vez):

| Mod | Primera vez (sin caché de mapa) | En caliente | Checksum (`setup.log`) |
|---|---|---|---|
| Trail of Khans papusversion | (caché incluida en el mod) | ~13,9–17,3 s* | `LULV 192421123` (igual que nativo) |
| Divergences Expanded optimizado 2.7 | ~52,8 s (nativo sin plugin ~72,9 s) | ~16,5–20,2 s | `JPKQ 1822854835` (igual que nativo) |
| Kaiserreich | — | ~18,9–19,6 s | `EAJI 536243140` |
| TGW 1.6 MP (`user_dir = "TGW 1.5 MP"`) | ~65,0 s | ~16,2 s | `MGHO -424441562` |

\* El arranque en caliente de Trail medía ~11,5–12,1 s con la máquina ociosa;
las últimas mediciones se hicieron con Steam/Chrome/Ghidra en segundo plano y
la RAM casi llena, y el propio Trail varió entre 13,7 y 17,8 s con el build
anterior y el nuevo en pruebas A/B intercaladas (el nuevo no fue más lento).

En los arranques en caliente de todos ellos `Quad creation` no aparece,
`calculate paths` ~0 s, `init map-logics` ~0,5–0,7 s y los archivos
`all_quads.bin`, `quad_index.bin`, `quad_format.bin`, `border_adj.bin`,
`provincecache.bin`, `navaldist.bin` y `border_bitmap.bin` conservan su fecha;
solo se reescriben `map/cache/map.bin` y `map/cache/time` como en el juego
nativo. Los tiempos se tomaron con la máquina compartida con otras tareas, por
lo que varían ±10–20 %.

### Checksum estable del lobby (`[Multiplayer]`)

`stable_checksum=1` (por defecto) hace que el checksum del lobby sea estable
entre rehospedajes con dos parches. El primero elimina `map/cache/time` del
cálculo; el segundo fija la cadena de cuatro letras que se muestra e intercambia
a `AAAA`.

`map/cache/time` es un archivo de 4 bytes que se reescribe cada vez que el motor
regenera la caché del mapa, así que dos jugadores con los mismos archivos de
juego pueden acabar con checksums distintos tras volver al menú o rehospedar la
partida.

`InitializeHistoryDatabase` (`FUN_006377A0`, RVA `0x002377A0`) acumula el
checksum del lobby en `app+0x10`. Suma primero `map/default.map` con el `CALL`
de VA `0x006383C0` y después `map/cache/time` con el `CALL` de VA `0x00638441`
(RVA `0x00238441`), ambos a `CalcularChecksumArchivo` (`0x009DA400`). El parche
sustituye solo el segundo `CALL` (bytes `E8 BA 1F 3A 00`) por
`xor eax,eax; nop; nop; nop` (`31 C0 90 90 90`), de modo que el
`ADD [EDI+0x10],EAX` siguiente suma cero. No se usa `ret`: eso volvería de
`InitializeHistoryDatabase` y se saltaría el resto del checksum.

La cadena que se muestra en el lobby y que se intercambia por red la genera
`FUN_009DA9A0(param_1+0x20, salida)`, que suma `[param_1+0x30] + [param_1+0x2c]`
y codifica el resultado como 4 letras `A`–`Z`. El parche sustituye en
`0x009DA9C9` (RVA `0x005DA9C9`) los bytes `8B 78 10 03 78 0C`
(`MOV EDI,[EAX+0x10]` / `ADD EDI,[EAX+0xc]`) por `31 FF 90 90 90 90`
(`xor edi,edi` + NOPs), así que el codificador siempre produce `AAAA`. El
checksum real de archivos se sigue calculando y escribiendo en el log
(`Checksum is ...`), de modo que las diferencias reales de mod quedan
registradas aunque el lobby no las compare. Todos los jugadores deben usar el
mismo valor. Sin estos parches, el flujo de guardar y rehospedar puede rechazar
a un cliente cuyo `time` se regeneró después.

Con `stable_checksum=0` el parche no se instala y el beacon de `lan_scan` lee el
checksum real de `game+0xDC` (cadena legacy: `char buffer[16]`, tamaño en `+0x10`
y capacidad en `+0x14`). Esa lectura es la única del camino de red que dependía
de memoria del motor: al entrar al lobby el anfitrión empieza a emitir beacons y
el objeto puede conservar un puntero heap de una sesión anterior, así que el
acceso se hace con `__try/__except`, se valida el puntero con
`VirtualQuery` (`RehostReadableBytes`) y solo se aceptan 4 caracteres
imprimibles. Si la cadena todavía no está escrita, el beacon recalcula el
checksum igual que el motor: `idler = [game+0xB24]`,
`obj = idler->vtable[0x100]()`, `suma = [obj+0x2c] + [obj+0x30]` y cuatro letras
`A`–`Z` con `suma % 26`, `(suma>>4) % 26`, `(suma>>8) % 26` y `(suma>>12) % 26`.
Solo si tampoco se puede calcular usa `????` y escribe una sola línea en
el log del plugin; la partida se sigue listando y se puede entrar.
El nombre del jugador y el nombre de la partida usan la misma copia protegida.
La lista muestra `My game jugador checksum` (el nombre de la sala se fuerza a
`My game`).

Además de los beacons broadcast, `lan_scan` lee `v2dll_direct.ini` (se crea
junto al INI del plugin) con una lista de hosts directos:

```ini
[Direct]
servers=victoria2.ddns.net
```

También acepta `server1=`, `server2=`, etc. Cada entrada puede ser `host` o
`host:puerto` (por defecto `lan_scan_port`, 1639). El plugin resuelve el nombre
por DNS, envía una consulta `V2DLLSCAN Q` unicast y solo agrega la partida a la
lista si el host contesta con su beacon, es decir, si está en el lobby y se
puede unir.


### Descubrimiento de partidas por Radmin/Hamachi (`lan_scan`)

El botón **Scan** nativo solo consulta el metaserver, así que las partidas
directas por IP (Radmin VPN, Hamachi) nunca aparecen. `lan_scan` añade un
protocolo UDP propio en el puerto `1639` (`0x667`); el juego sigue conectando
por el `1638` (`0x666`) que el join nativo lleva fijado.

- El anfitrión, en la pantalla del lobby (`kLobbyScreen = 3`) y con
  `DAT_012589AC == 1`, emite cada `lan_scan_interval_ms` un beacon
  `V2DLLSCAN\x1fB\x1f<instancia>\x1f<jugador>\x1f<partida>\x1f<checksum>\x1f<mod>\x1f<puerto>\n`.
- El cliente, en la pantalla 4 (`kMpFrontendScreen`), envía
  `V2DLLSCAN\x1fQ\x1f<instancia>\n` y escucha. El anfitrión responde por
  unidifusión a cada query que recibe.
- Los broadcasts se envían a `255.255.255.255`, a `127.0.0.1` y a la dirección
  de broadcast de cada subred local obtenida con `GetAdaptersAddresses`
  (Radmin/Hamachi crean adaptadores propios; el broadcast limitado no siempre
  sale por ellos).
- La instancia es un id por proceso (`tick-pid`); un paquete con la instancia
  propia se ignora. La IP que se guarda es la **IP origen** del paquete, que es
  la interfaz realmente alcanzable. Los resultados caducan tras
  `lan_scan_timeout_ms`.
- El nombre del jugador sale del nodo local (`FUN_0068B610`); si el lobby
  todavía no expone la lista, se usa la cadena legacy de `CSettings+0x108`, que
  es la que rellena el control `playername` (`FUN_00763FE0`).

Las entradas se inyectan en la lista de sesiones del menú
(`CMultiplayerMenuView+0x374`) justo después del merge nativo
`FUN_007688F0` (`VA 0x0076437D`, `ESI` = lista destino, argumento en la pila,
`ret 4`). El thunk llama primero al original y luego a `v2dll_MpMergeInsert`,
que crea una `CSessionConfiguration` de `0xB0` bytes por resultado:

- `+0x00` vtable `0x00E0A168`, `+0x04 = 0x18D`;
- `+0x08 = "LobbySession"`; `+0x24 = "My game <jugador> <checksum>"`
  (texto visible); `+0x40` = IP; `+0x84` = mod;
- `+0x5C = 0`, `+0x60 = 7`, `+0x64 = 1`, `+0x68 = 0x666`, `+0x6C = 0`;
- `+0x70` vtable `0x00E0A14C`; `+0x74..+0x80 = 0`; `+0xA0 = 0`.

Se usa el append nativo `FUN_00768AA0` (`ECX` = lista, argumento = entrada,
`ret 4`), que copia con `FUN_00648AF0`; las cadenas del ejemplar de origen se
liberan después con el `operator delete` del juego (`FUN_00AAE91B`) cuando
`capacity >= 16`. Como el merge nativo vacía `+0x374` en cada refresco, las
entradas se reañaden cada frame y el emparejamiento por `+0x40`/`+0x68`/`+0x5C`
(`FUN_007689F0`) reutiliza los items en vez de recrearlos.

El refresco solo recorre la lista si el "scanning" nativo está activo
(`JE` de `VA 0x0076434C` hacia `0x007645FD`). El plugin sustituye ese `JE` de
6 bytes por `CALL thunk + NOP`: el thunk guarda los flags, pasa `AL` a
`v2dll_LanScanBranch` y decide si ejecutar el merge nativo o saltar a la rama
inactiva. Se ejecuta el merge cuando el scan vanilla está activo, cuando hay
resultados descubiertos o cuando hay que borrar una fila vieja
(`g_lanScanForceMerge`); solo se salta cuando no hay nada que mostrar.

Al activarse el scan nativo se vacía la caché (`g_lanScanEntryCount = 0`), se
fuerza una consulta inmediata y el merge reconstruye la lista sin las partidas
que ya no responden. Además, cuando la última entrada caduca por
`lan_scan_timeout_ms` (o al salir del frontend), se activa
`g_lanScanForceMerge` para que el siguiente refresco reconstruya la lista vacía
y la fila vieja desaparezca aunque el anfitrión haya dejado de hostear sin que
el usuario pulse **Scan**. El botón **Scan** original sigue funcionando.

El join es el nativo: el item copia su `CSessionConfiguration` a
`manager+0xB4` (`FUN_007651F0`), `FUN_00765870` construye el launcher y
`FUN_009AE5F0` conecta con `+0x40` y `+0x68`. El nombre del mod queda en
`+0x84`; el tooltip nativo de `local_game_entry` todavía no lo muestra (los
tooltips son vectores de ids de la tabla de textos, no cadenas).

### Hotjoin multijugador

El hotjoin multijugador está implementado en el plugin (`[Multiplayer] hotjoin`,
ver `README.md`) y se apoya en las piezas del motor que se describen aquí. El
plugin usa un canal TCP propio en `hotjoin_port` para entregar el guardado al
cliente que entra, porque el flujo nativo de `CStartFileTransfer`/`CStartCommand`
solo se dispara desde el lobby pre-partida. El resto del flujo usa funciones
nativas: pausa (`juego+0x1538`), ventana `ingame_lobby_window`, guardado
(`FUN_00675A80`), carga (`FUN_0067F1D0`) y asignación de país
(`CSetCountryControllerCommand`, `FUN_007297A0`). La implementación está al
final de esta sección («Implementación del plugin»). Las piezas del motor:

- La ventana `ingame_lobby_window` es `CIngameLobby` (vtable `0x00E3A544`,
  constructor `FUN_00693DF0`, actualización `FUN_00697510` llamada desde
  `CGame::Update` en `0x00655332`). `CGame` la crea al cargar una partida de
  multijugador en `FUN_00662010` (`0x00667E14`, objeto en `juego+0x1D18`) si
  `juego+0x5C` no es cero. Sus callbacks son `FUN_00694E20` (jugador llega),
  `FUN_00695950`/`FUN_00696360` (jugador se va) y `FUN_00696B10`/`FUN_00697290`
  (chat); los botones del `.gui` son `start_button` y `back_button`
  (`ABANDON_GAME`).
- `CIngameLobby` crea su propia sesión de juego (`FUN_009AE5F0`, objeto de
  `0x260` bytes, vtable `0x00E390D0`, guardada en `CIngameLobby+0xDC`) a partir
  de la configuración de sesión; el campo `config+0x6C` elige el papel: 1 crea
  servidor (`FUN_00A60A10`/`FUN_00A60BD0`), 0 crea cliente
  (`FUN_00A635C0`/`FUN_00A63830`), 2 y 3 son otros modos.
- El protocolo de bajo nivel (`server.cpp`, despachador `FUN_00A61780`) sí
  acepta conexiones nuevas en caliente: el caso 8 ("Connection request
  received") llama a `FUN_00A60F40` ("New Client Connected"), que da de alta al
  cliente y le envía el mensaje 0x12 que el código llama "gamestate". Ese
  "gamestate" mide 0x3C bytes (se guarda en cliente+0x110 y pone la sesión en
  estado 6) y es estado de sesión/red, **no** el guardado de la partida. El
  guardado real viaja por el comando de inicio del lobby pre-partida
  (`session+0x1B8`, `CStartCommand`).
- La capa de sesión (`FUN_009B07A0` y `FUN_009AF9F0`) es una máquina de estados
  (`session+0x2C`: 4, 6, 7, 9, 0xE...) con órdenes numeradas (0..0x19) y
  mensajes como "REQUESTING SYNCHED" o "Connected with previously empty
  gamestate"; no hay un camino de entrada tardía que añada el país ni cargue el
  mundo en un cliente nuevo.

#### Órdenes de red y transferencia de ficheros grandes (`largefile.cpp`)

- **Factoría de órdenes.** `FUN_0081B290` registra todas las órdenes de red en
  una tabla hash (`DAT_0131C960`, número de cubos `DAT_0131C95C`, contador
  `_DAT_0131C958`). Cada nodo es `{objeto, siguiente}` y la clave es el id de
  tipo que devuelve la orden en `+0x30`. Las órdenes comparten el prefijo
  `kind = 0x18D` en `+0x04`, vtable en `+0x00`, id de tipo en `+0x2C`/`+0x30`
  y ranuras virtuales `+0x18` (Execute), `+0x1C` (GetType), `+0x20..+0x2C`
  (serialización), `+0x30` (validez), `+0x34` (clon) y `+0x38`.
- **`CStartFileTransfer` (tipo `0x158`).** Objeto de `0x90` bytes, vtable
  `0x00E3EF00`. Execute = `FUN_00A12F70` (ranura `+0x18`), clon =
  `FUN_00A13320`/`FUN_00A13390`, constructor del anfitrión =
  `FUN_00A12E70(objeto, ?, sesión, nombre, ?, ?, idMáquina)` y constructor
  vacío/deserialización = `FUN_00A12CB0` (registrado en la factoría). Campos
  observados: `+0x3C` (si es 0 crea el extremo base con `FUN_00A140E0`; si no,
  el derivado con `FUN_00A14A70`), `+0x40..+0x4C`
  (tamaño/bloques/contadores), `+0x50` cadena `Name` (ruta del fichero),
  `+0x6C`, `+0x70`, `+0x74` (segunda cadena). Al ejecutarse imprime
  `CStartFileTransfer Name: `, crea el extremo de transferencia (vtables
  `0x00E3EEC8` base y `0x00E3EFB4` derivada; `0x00A140E0`/`0x00A14A70`),
  inicializa el gestor global `DAT_01258B30` (`FUN_00A14BE0`) y llama a
  `FUN_00A14720`. El extremo base mide `0x90` bytes y el derivado añade
  `0x58` más; ambos usan TCP propio (`TCP: Accepting connection.`,
  `TCP: Sending datasize `, `TCP: Received datasize `, `TCP: Saving socket`,
  cadenas en `0xE43200-0xE434EC`).
- **Orden de progreso (tipo `0x15A`).** Objeto de `0x48` bytes, vtable
  `0x00E3EF78`, constructores `FUN_00A13D50` (progreso en milésimas),
  `FUN_00A14950` y `FUN_00A14770`. Execute = `FUN_00A13E20`, que llama a la
  ranura `+0x20` de la vtable del juego con `(idMáquina, progreso, indicador)`.
  `FUN_00A14340` (bucle del servidor de ficheros) llama a `FUN_009AF9F0`,
  trocea el fichero en bloques del tamaño de `param+0x84`, encola una orden de
  progreso por bloque y al terminar construye la orden `0x158` con
  `FUN_00A12E70` y la envía con `[net+0x38 vtable+0x18]`.
- **Recepción.** `FUN_00A15270` ensambla los bloques recibidos en el extremo
  cliente y `FUN_00A14860`/`FUN_00A13810` crean el objeto que escribe el
  fichero; `FUN_00A14F90`/`FUN_00A150E4` cierran y liberan el gestor global.
  Las cadenas `Blobing files` (`0xE36D3C`) y `Loading blob took ` (`0xE36E04`)
  están dentro de `FUN_009796B0` (pantalla de carga / arranque de partida,
  ~4487 instrucciones; el decompilador agota el tiempo, hay que leerla por
  desensamblado). `SAVE_TRANSFER_DONE` (`0xE14BBC`) se referencia desde
  `FUN_0076D660` y `FUN_00770216` (UI de transferencia/espera).
- **Lobby en partida (`FUN_00697510`).** Si la sesión del lobby
  (`CIngameLobby+0xDC`) está muerta (`session+0x2C == 9`) o su capa de red no
  está activa (vtable `+8`), el lobby **crea una sesión nueva** de `0x260`
  bytes con `FUN_009AE5F0` copiando la configuración de `lobby+0x30`, la
  asigna a `+0xDC`, llama a `[sesión vtable+4]`, a la ranura `+0x100` del
  objeto `lobby+0xC0` y a `FUN_009B0ED0`. Si la sesión sigue viva, llama a
  `FUN_009B07A0(sesión)`, construye un `CPlayerConnected` con
  `FUN_0072C420(1, lobby, idMáquina = sesión+0x6C, lobby+0x188)` y lo envía
  con `[sesión+0x38 vtable+0x18]`.

#### Implementación del plugin (`v2dll_mod.cpp`)

Opciones en `[Multiplayer]`: `hotjoin`, `hotjoin_country` (obsoleta/ignorada;
por defecto `auto`), `hotjoin_port` (`1640`), `hotjoin_timeout_ms` (`120000`),
`hotjoin_auto_resume` (`1`) y `hotjoin_advertise_in_game` (`1`). Documentadas en
`README.md`.

- **Lobby de selección de país (`CGameSetup`).** La pantalla de selección de
  país del frontend (lista de partidas/escenarios, mapa, «Number of Players»)
  es un `CGameSetup` (vtable primaria RVA `0xA14ED0`; GUI en `+0x278`; objeto
  buscado entre las 8 pantallas del frontend). Los manejadores nativos que
  envían `CSetCountryControllerCommand` con el país elegido son
  `FUN_00770560` (lista de países, RVA `0x370560`, `__thiscall`, `ret 4`) y
  `FUN_007733A0` (mapa/atajo, RVA `0x3733A0`, `ret 4`); el botón Play es
  `FUN_00772300` (RVA `0x372300`, `ret 0`). El plugin engancha las tres
  entradas (prólogos SEH validados) y las bloquea mientras el flujo cliente de
  hotjoin está en `Connecting/Receiving/Load`: el jugador no puede elegir país
  hasta que el save del anfitrión está cargado. Después del bloqueo, la
  selección es la nativa: el cliente pulsa un país y el comando nativo actualiza
  su ficha (`game+0x18`, `+0x20` tag, `+0x24` país) y el flag humano
  (`game+0xAEC[país] = 1` local, `= 2` en los demás peers).
- **Progreso de carga en el lobby del cliente.** La fila del jugador local en
  `multiplayer_list` tiene el texto `save_progress` (plantillas
  `multiplayer_entry` de `temp_frontend.gui`); el plugin lo actualiza con
  «Save progress: NN %» mientras recibe el save y «Loading savegame...» antes
  de `FUN_0067F1D0`, y lo vacía al terminar. Recorrido: `CGameSetup+0x278` ->
  `multiplayer_list` (`vtable+0x7C`/`+0x6C`) -> cabeza de lista (`+0x2C`,
  nodos `{fila, ?, siguiente}`) -> fila `+0x44` id de máquina y `+0x20`
  ventana de la fila -> `save_progress` (getter `+0x3C`) -> `SetControlText`.
- **Progreso en el lobby del anfitrión.** El chat del lobby en partida
  (`ingame_lobby_window`, panel derecho) usa filas `ingame_lobby_chat_text`;
  el observador nativo `FUN_00696B10` (RVA `0x296B10`, `__thiscall`, `ret 4`)
  crea la fila y hace scroll. El plugin construye un mensaje de texto 0x18D
  (vtable RVA `0xA3D020`, `std::string` del texto en `+8`) y llama a
  `FUN_00696B10(lobby, msg)` con líneas «Save progress: NN %», «Savegame
  transfer done…», «Waiting for the player to choose a country…», etc.
- **Espera del país y arranque.** Al recibir `RDY` el anfitrión pasa a
  `WaitCountry`: ya no reserva ningún país. Sondea la lista de jugadores
  (`game+0x18`, nodos con id distinto del local y ausentes de la foto tomada
  mientras el flujo estaba idle, para no confundir jugadores viejos del save
  con el recién llegado) hasta que el nodo del invitado tiene tag distinto de
  `---` y país válido. Entonces llama al manejador nativo de llegada
  `FUN_00694E20` (RVA `0x294E20`, 3 argumentos en pila y `ret 0xC`) con
  `(lobby, nodoInvitado, idInvitado)` para descontar `lobby+0xCC`, publicar
  `ALL_PLAYERS_HERE` y habilitar START; con `hotjoin_auto_resume=1` llama a
  `FUN_00697F20` (START nativo) y termina el flujo. El manejador START está
  enganchado (RVA `0x297F20`, prólogo de 10 bytes): mientras el flujo siga
  activo y el invitado no tenga país, el clic en START se ignora (el chat del
  lobby explica por qué); con país, deja pasar el START nativo y el tick
  cierra el flujo. Si el cliente se reconecta tras cargar (nueva conexión con
  otro id), el flujo no se reinicia: se mantiene a la espera del país.
- **Pausa sólo durante el hotjoin.** `HotjoinHostBegin` fija la palabra
  `0x0101` en `juego+0x1538` (pausa de la barra de fecha + bloqueo: el
  desbloqueo `0x1539=1` impide que un `CPauseGame` normal quite la pausa).
  El hook de `CGame::Update` la vuelve a fijar antes de la actualización
  nativa sólo mientras `g_hotjoinHostStage != Idle`; al terminar (START,
  timeout o fallo) se pone a `0` en anfitrión y se oculta la ventana del
  lobby. En el cliente, tras cargar el save se limpia la pausa heredada del
  save (que el anfitrión guardó pausado) y se limpia otra vez cuando llega
  START (`FUN_0064EF50`, slot `CGame+0x108`, ya enganchado para la guarda
  CONT_AI): así no queda el mensaje «Paused by <host>» ni la simulación
  detenida. Fuera de un flujo hotjoin el plugin no toca la pausa.

- **Anuncio en partida.** El beacon `lan_scan` añade dos campos opcionales al
  final (`\037H\037<puerto>`). Mientras el anfitrión está en una partida MP
  (`DAT_012589AC == 1`), el hook de `CGame::Update` llama a `LanScanReceive` y
  `LanScanSendBeacon` cada `lan_scan_interval_ms`, de modo que la partida sigue
  apareciendo en el menú multijugador y el cliente puede pulsar Join. Los
  clientes leen `hotjoin`/`hotjoinPort` en `LanScanHandleBeacon` y los guardan
  en `LanScanEntry`. El campo de puerto del beacon (el que usa el join nativo
  para conectar) publica el puerto de la sesión en partida: `FUN_00693DF0`
  escribe `0x661` (1633) en la configuración de sesión del juego
  (`juego+0xA90`, `CSessionConfiguration` en `+0x1C`, puerto en `+0x68` →
  `juego+0xB14`) antes de crear y arrancar su servidor; la sesión del lobby
  previo usa `0x666` (1638). Publicar 1638 en partida hacía que el join nativo
  respondiera «Game not found» (`GAME_NOT_FOUND`, bloque alcanzado en
  `FUN_00765870` cuando `FUN_00a639f0`/`FUN_00a64130` no encuentran el
  servidor en ese puerto). El plugin lee `juego+0xB14` con SEH y cae a `0x661`
  si no es legible.
- **Detección en el anfitrión.** Hook de entrada en `FUN_00A60F40` (RVA
  `0x660F40`, prólogo de 13 bytes validado, thunk `naked` que preserva registro
  y pila y salta al trampolín) mediante el cual el plugin se entera de que el
  servidor ha aceptado una conexión nueva en caliente (caso 8 del despachador
  `FUN_00A61780`). Sólo actúa con `juego+0xD10` (mundo cargado) distinto de 0.
- **Anfitrión.** En el tick de `CGame::Update`: pausa (`juego+0x1538 = 1`),
  muestra `ingame_lobby_window` (`CIngameLobby+0x34` es el gestor GUI; el
  control se busca con `FindNamedControl(..., 0x34, "ingame_lobby_window")` y se
  enseña con la ranura `+0x34` de su vtable), guarda con `FUN_00675A80` en
  `mod/<mod>/save games/v2dll_hotjoin.v2` (o `save games/...` sin mod), abre un
  socket TCP en `hotjoin_port`, sirve el fichero (cabecera `V2HJ` + tag + tamaño)
  y espera `RDY` del cliente. Cuando llega, marca el país por defecto como
  humano remoto en `juego+0xAEC`, quita la pausa y, con
  `hotjoin_auto_resume=1`, llama a `FUN_0072A840` (`CStartGame::Execute`, que
  invoca `[idler+0x108]`) y oculta la ventana del lobby. `hotjoin_auto_resume=0`
  deja la pausa liberada y la ventana abierta para que el anfitrión pulse START.
  Un timeout libera la pausa y cierra los sockets.
- **Cliente.** El hook del join nativo (`v2dll_JoinGate` / `v2dll_JoinPasswordConfirm`
  / `InvokeDirectJoin`) detecta que la fila elegida tiene `hotjoin` y anota IP y
  puerto. En el tick del frontend (o del juego) el cliente se conecta al puerto
  del anfitrión, recibe el guardado, lo escribe como `v2dll_hotjoin_rx.v2`, lo
  carga con `FUN_0067F1D0(juego, ruta)` (poniendo `DAT_01258a66` a 0 durante la
  carga, como hace `FUN_0076D660`) y envía `RDY`. Después aplica el país por
  defecto en local: copia la rama local de `FUN_00729850` (tag en `juego+0xB5C`,
  índice en `juego+0xB60`, `juego+0xAEC[país] = 1`, `juego+0x60 = 1`, y la ficha
  del jugador local en `juego+0x18`) y construye/envía el comando nativo
  `CSetCountryControllerCommand` (`FUN_007297A0`, `0x18D`) por la sesión
  (`[sesión+0x38 vtable+0x18]`) con el id de máquina local, para que el
  anfitrión y los clientes existentes lo marquen como humano remoto. Si la
  sesión no está viva o el comando falla, la asignación local se mantiene.
- **Guarda contra lobby nulo.** `CPlayerConnected::Execute` (`FUN_0072C770`)
  busca el lobby en el registro con `FUN_009C1D40` y, si devuelve 0 (por
  ejemplo en el cliente que acaba de cargar el save y todavía no tiene
  `CIngameLobby`), llama igualmente a `FUN_00694E20` (jugador llega) o
  `FUN_00695950` (jugador se va), que desreferencian `lobby+0xDC` /
  `lobby+0x34`. El primer intento real de hotjoin chocó exactamente ahí:
  violación de acceso en `0x00694F95` (`[lobby+0xDC]` con `lobby=0`, volcado
  `v2game.exe.3180.dmp`) justo después de cargarse el mundo en el cliente. El
  plugin engancha la entrada de ambas funciones (RVA `0x294E20` y `0x295950`,
  prólogo SEH de 13 bytes validado + trampolín). Son funciones con tres
  argumentos en pila (`[esp+4]` = lobby, `[esp+8]` = nombre, `[esp+0xC]` = id)
  y `ret 0xC`; el thunk reemplaza `[esp+4]` por el lobby local cuando es 0 y
  si no hay lobby local devuelve 0 con `ret 0xC`.
- **Lista de espera del lobby en partida.** El `CIngameLobby` guarda en
  `lobby+0xC4` la lista de jugadores pendientes y en `lobby+0xCC` su número;
  el constructor lo llena con los jugadores de `juego+0x18`. Cada
  `CPlayerConnected` ("arrived", el que envían los peers cada tick desde
  `FUN_00697510` con `FUN_0072C420(1, lobby, id, lobby+0x188)`) se procesa en
  `FUN_00694E20`, que quita al jugador de la lista pendiente y, cuando
  `lobby+0xCC` llega a 0, publica `ALL_PLAYERS_HERE` en el chat y el tick
  `FUN_00697510` pasa la ventana `ingame_lobby_window` al estado listo
  (`[win+0xB0]`/`[win+0xB4]`). Si el registro `FUN_009C1D40` devuelve 0 (clave
  de la orden distinta de la clave local) y el thunk se limita a saltar, el
  contador nunca baja y el anfitrión se queda en «Waiting for players...»
  (`WAITING_FOR_PLAYERS`, mensaje que el constructor añade al chat) con el
  START deshabilitado. Por eso el thunk ahora, si `[esp+4]==0`, llama a
  `v2dll_HotjoinResolveLobby()`: toma el lobby local activo
  (`DAT_012588e8 -> +0xB24` = objeto de juego con vtable `0xE0A34C`; su
  `+0x1D18` con vtable de `CIngameLobby` RVA `0xA0B310`), escribe el puntero en
  el hueco del argumento lobby (`[esp+8]` del thunk) conservando
  `EAX/ECX/EDX`, y salta al trampolín; si no hay lobby local, devuelve 0 con
  `ret 0xC`. (Un intento previo comprobaba `ECX`, que en estas funciones es
  basura, y el cliente volvió a crashear en `0x00694F95` con `lobby=0`.)
- **Reanudación.** Con `hotjoin_auto_resume=1`, al recibir `RDY` el anfitrión
  llama al manejador nativo del botón START del lobby en partida
  (`FUN_00697F20`, RVA `0x297F20`): construye y envía `CStartGame` por la
  sesión (`CStartGame::Execute` → `CGame vtable+0x108` = `FUN_0064EF50` en
  cada peer) y quita el observador de la sesión, además de liberar la pausa
  (`juego+0x1538`). Si la llamada falla, cae a `FUN_0072A840`.
- **Puerto del beacon.** El puerto de sesión en partida se lee del objeto de
  juego activo (`DAT_012588e8+0xB24`, campo `+0xB14` = `0x661`), no del objeto
  de aplicación; si no es legible se usa `0x661`.
- **Guardado real y ruta completa.** `FUN_00675A80` escribe la ruta relativa
  (`save games/v2dll_hotjoin.v2` o `mod/<mod>/save games/...`) a través de la
  capa de guardado del motor, que la resuelve en
  `%USERPROFILE%\Documents\Paradox Interactive\Victoria II\<user_dir>\save games\`
  (vanilla: `...\Victoria II\save games\`). El primer hotjoin real guardó bien
  (18 MB) pero el plugin comprobaba la existencia en la carpeta del juego y
  daba el flujo por fallido (`exists=0`). Ahora se calcula también la ruta
  Windows completa con `SHGetFolderPathA(CSIDL_PERSONAL)` y se usa para
  comprobar el fichero, servirlo por TCP y escribir la copia del cliente; las
  funciones nativas siguen recibiendo la ruta relativa del motor.
- **Ventana del lobby en partida.** `CIngameLobby+0x34` no es un manager
  genérico sino el objeto GUI del propio lobby (`CLobbyInterface`, obtenido por
  el constructor del gestor UI con `GetWindow("ingame_lobby_window",
  juego+0x17EC)`). Sus slots `+0x34/+0x40/+0x44` buscan controles hijos por
  nombre (`start_button`, `lobby_chat_edit`, `background`), por eso buscar
  `ingame_lobby_window` con el getter de controles devolvía 0. El constructor
  (`FUN_00694CA0`) enseña la ventana con el slot `+0x2c` de ese objeto
  (`__thiscall`, sin argumentos); el plugin usa `+0x2c` para mostrarla en el
  host y `+0x30` para ocultarla.
- **Envío del save desde memoria.** Tras el accept el host lee el fichero
  completo (17–18 MB) a un búfer de `VirtualAlloc`, cierra el fichero y lo
  envía por bloques de 64 KB desde memoria. El esquema anterior con `ReadFile`
  + `SetFilePointerEx` fallaba con `save read failed` justo tras la cabecera
  (y una escritura parcial con `WSAEWOULDBLOCK` dejaba el puntero del fichero
  adelantado). Si llega otra conexión mientras un flujo sigue esperando, el
  tick reinicia el flujo (nuevo guardado y nuevo listener) para servir el
  estado actual.
- **Detección de partida en curso.** El hook de conexión nueva
  (`FUN_00A60F40`) ya no usa el flag `app+0xD10` (vale 0 también con la
  partida cargada en el lobby en partida): considera que el anfitrión está en
  partida cuando el objeto activo `DAT_012588e8+0xB24` tiene la vtable del
  juego (`0xE0A34C`) y `+0x1D18` (CIngameLobby) no es nulo. Las conexiones del
  lobby previo (objeto activo = manager del frontend) se dejan al flujo
  nativo. `HotjoinApplyLocalCountryTick` usa la misma comprobación.
- **Join nativo sin etiqueta legible.** En las instalaciones probadas el
  listbox del menú MP no siempre permite leer la etiqueta/config de la fila
  seleccionada (`password-ui-v3: selected row label unavailable; using native
  password flow`). En esa rama `v2dll_JoinGate` llama igualmente a
  `HotjoinNoteJoinFromView`: si no hay config legible y la lista tiene
  exactamente un anfitrión en partida (entrada con `hotjoin`), arranca el
  cliente de hotjoin con su IP y `hotjoinPort`.
- **Conexiones de arranque normal y diálogos nativos.** Una conexión nueva sólo se considera hotjoin cuando la partida del anfitrión lleva realmente un día avanzado y unos segundos desde que apareció el objeto de juego; las reconexiones de los pares durante el START multijugador normal siguen el camino nativo. Mientras el flujo hotjoin está activo o hay una conexión pendiente, la puerta de `FUN_006491D0` suprime cualquier diálogo nativo de estado distinto de 0 (el estado 5 de jugador perdido y el estado 6 de permiso de entrada).
- **GO y realineado al reanudar.** Cuando el invitado ya está en el lobby (bandera clara) se quita el bloqueo de pausa (`0x0101 -> 0x0001`) para que el anfitrión pueda reanudar con pausa/Espacio o START. Al terminar el flujo el anfitrión reinicia el RNG y envía `GO` por el socket de control (que se mantiene abierto tras `RDY`); el cliente sólo entonces reinicia el RNG y limpia la pausa heredada, y ambos llaman a `cp::features::request_sync_realign()` para que la primera comparación diaria realinee RNG/eventos sin disparar el diálogo de OOS. (Las diferencias de estado que el parche de sincronización detecte después se siguen registrando como divergencia silenciosa.)
- **Kick/Ban en la lista.** Además de desconectar, `HotjoinInGameLobbyKick` y `SendRowKickEvent` eliminan de inmediato la fila del listbox (`HotjoinLobbyRemovePlayerRow`), su entrada pendiente y el nodo de jugador (`HotjoinUnlinkHostPlayerNode`), y el cliente expulsado sale por el flujo Abandon Game nativo (estado de sesión 9) en lugar de quedar en gris.
- **Pausa nativa retenida.** El flujo del anfitrión mantiene `juego+0x1538`
  (el byte de pausa que lee `CGame::Update` en `0x654f19` y que pinta la barra
  de fecha en pausa; no es el menú ESC) forzado a 1 **antes** de la
  actualización nativa en cada frame mientras `g_hotjoinHostStage != Idle`
  (`v2dll_HotjoinGameUpdateHook`), así el anfitrión no puede reanudar con
  espacio/botón de pausa hasta que el cliente carga el save y manda `RDY`.
  `HotjoinHostResetFlow` lo libera; en un reinicio de flujo (otra conexión)
  `HotjoinHostBegin` lo vuelve a fijar en el mismo tick.
- **Índice de país.** `HotjoinFindCountryByTag` usaba un supuesto `count` en la
  cabecera del gestor de países y llegó a devolver un valor enorme; con ese
  índice `HotjoinApplyLocalCountry` y el `CSetCountryControllerCommand`
  escribían fuera de `app+0xAEC` (corrupción que acabó en un `__fastfail`
  dentro de `_except_handler4`, volcados `v2game.exe.8944.dmp`). Ahora usa el
  mismo recorrido validado que la guarda CONT_AI: número de países
  `(app+0xAF0 - app+0xAEC)/4` (272 en vanilla), array en
  `(*(DAT_012587e4)+4)`, y comprueba `countryIndex < 683` y que el índice cae
  dentro del array de flags humanos antes de escribir.
- **Convenciones de llamada nativas.** `FUN_007297A0` (constructor de
  `CSetCountryControllerCommand`) termina en `ret 0x18`: limpia sus 6 argumentos
  de pila (this + tag + país + tag local + país local + id de máquina destino;
  los campos quedan en `+0x3C/+0x40/+0x44/+0x48/+0x4C`). `FUN_0067F1D0` (carga
  de save) termina en `ret 8`. Llamarlos a través de un puntero `__cdecl` hacía
  que el llamante añadiera `add esp, 0x18` / `add esp, 8` encima del `ret N`:
  ESP quedaba desviado dentro del marco, las llamadas siguientes (el
  `HostJoinLog` variádico, por ejemplo) pisaban los registros guardados
  (`ebx/esi/edi`) y el registro SEH, y al volver los registros del llamante
  salían con basura. En `HotjoinApplyLocalCountryTick` eso se vio como
  `country FRA (index 5496388)` (el índice real era 4) y acabó en
  `0xC0000409` con `p0=0x15` (`FAST_FAIL_INVALID_EXCEPTION_CHAIN`) dentro de
  `_except_handler4` al fallar la siguiente excepción. Ambos punteros son ahora
  `__stdcall` (limpieza por el destinatario), igual que el resto de nativos
  llamados por el plugin (`SaveGameFn` `__thiscall` con `ret 4`,
  `FUN_00697F20` `ret`, `FUN_0064EF50` `ret`, `SendNetworkEventFn` `ret 4`).
- **Seguridad.** Todos los slots de vtable y prólogos se validan antes de
  parchear; las llamadas nativas y los recorridos de punteros van en SEH y las
  lecturas pasan por `RehostReadableBytes`. El estado se registra con líneas
  `hostjoin: hotjoin:` en el log del plugin (`disable_log=0`).

El flujo completo ya se ejecutó con dos instancias en la instalación de prueba
(log del plugin, 05:00–05:01): conexión → pausa y lobby visible en el
anfitrión (`paused=1 lobby_window=...`) → guardado nativo (`exists=1`) →
descarga de 17,6 MB por TCP → carga nativa en el cliente (`ok=1`) → `READY` →
START nativo (`native in-game lobby START sent`) → reanudación con avance de
días (`sync_world_rng`). El cliente moría justo después al aplicar el país
(convención `__cdecl` del constructor, corregida arriba); queda validar en
ejecución que ya no muere y que el cliente controla Francia mientras el
anfitrión sigue la partida.

### OOS instantáneo tras el rehospedaje

Al cargar la partida, cada máquina entra en el primer día desde una posición
distinta del generador global: `g_rngCalls` (`0xF20C14`) y el estado MT
(`0xF0ECF0`) son globales de ejecución y **no forman parte del guardado**. El
anfitrión dibuja unos cientos de veces mientras recarga y vuelve a montar el
lobby; los clientes no. El vector de sincronización que sí viaja en la partida
solo guarda el contador con el que **empezó** el último día simulado, así que
en la primera comparación los dos vectores aún coinciden (en el log real,
11992/11992) y la diferencia solo aparece al día siguiente: ese día se simuló
desde otra posición y los hashes de provincias, países y pops difieren
(14222/14398 en `rng_calls_end`, `sum` 11992 frente a 12175). Como los hashes
de estado también cambian, `oos_notice` lo clasifica como divergencia real y
el juego muestra el diálogo.

Arreglo: `request_sync_realign()` (en `sync_check.h`) arma una bandera que el
plugin pone en el anfitrión justo antes de pulsar Play en el lobby recargado y
en cada cliente al llegar a ese lobby. En la primera comparación,
`realign_if_requested()` toma la semilla y el contador del vector del
anfitrión (los mismos en todas las máquinas porque vienen del guardado),
reescribe con ellos los dos primeros elementos del vector local, fija
`g_mtSeed` y `g_rngCalls` y llama a `Rng_Resync` (`0x009B7C80`). Todas las
máquinas simulan así el día recargado desde la misma posición y los hashes de
los días siguientes coinciden. Es el mismo realineado que hace el juego ante
un fallo, pero antes y sin diálogo; deja en el log
`sync_realign: first comparison after the rehost; RNG set to seed … advanced …
draws`. El hook de `Vector_Equals` (`0x00283036`) se instala siempre, aunque
`state_checksum`/`oos_notice` estén apagados, porque también lleva este
realineado.

Con el realineado los dos primeros elementos ya coinciden todos los días
(`sum` y `aux`), pero los hashes de países y pops seguían difiriendo desde el
primer día simulado. La causa es el gestor de eventos (`DAT_01319B80`), que
tiene su propio MT19937 en `+0x40` y se crea con `time(NULL)` como semilla en
cuatro sitios: `0x00687F2E` y `0x00686194` (carga del mundo), `0x004B1EAE`
(reconstrucción de candidatos) y `0x008A76D9` (constructor). Dos máquinas que
cargan el mismo guardado con segundos de diferencia tiran probabilidades de
evento distintas y el día simulado diverge. Con `event_seed_sync=1` el plugin
sustituye en los cuatro sitios el `CALL time; ADD ESP,4` por un `CALL` a un
thunk propio que deja en `EAX` una semilla derivada de la fecha del mundo
(`fecha * 1103515245 + 12345`, impar para no caer en la tabla por defecto de
`seed_init`); la fecha va en el guardado y es igual en todas las máquinas.
Además, el gestor se resiembra con `seed_init` (`0x009B7670`) y su índice se
pone a cero **al principio de cada día**, en `before_compare`, antes de
`DayTick`: así también queda cubierta la recarga manual o la reentrada de un
jugador con el juego caído, que no arman `request_sync_realign()` y en las que
solo esa máquina recrea el gestor. El log muestra
`event_rng: the event manager is seeded from the world date…` al instalar y
`event_rng: day start: seed …` en cada comparación.

El realineado del generador global ya no espera al rehospedaje ni a una
diferencia grande: `realign_if_requested()` lo aplica en **cualquier**
comparación en la que `g_rngCalls`/`g_mtSeed` no coincidan con el final del día
anterior del anfitrión (`rng_calls_end`; si el vector del anfitrión aún tiene
solo dos elementos, usa su `rng_calls`). El umbral anterior (`gap > 64`) dejaba
pasar el caso real del 2026-11-12: un jugador recargó el guardado y quedó 4
dibujos por delante (71377 frente a 71373 al empezar 1836-01-11); el día se
simuló desde otra posición, al final la diferencia era de 20 dibujos y el
`sum` del 01-12 ya no coincidía (`71377/71373`, OOS real). El log de cada
realineado es
`sync_realign: day start does not match the host's day end: seed … advanced …
draws (was …, day-start count …)`.

Para diagnosticar lo que quede, `request_sync_realign()` activa `sync_dump`
durante las ocho primeras comparaciones: cada una escribe, entre marcadores
`===== BEGIN/END day … =====`, los dos vectores de sincronización elemento por
elemento (`local[i]` y `host[i]` con el nombre de cada uno), el mapa humano/IA
(`world+0xAEC`), el estado de los tres MT (global, mundo y eventos), y por país
el dinero, provincias propias, objeto IA, número de pops y suma de tamaños.
Comparando el log del anfitrión con el de un cliente, la primera línea
`sync_dump: cN …` que difiera señala el país donde empieza la divergencia.
Además, si en plena partida difiere cualquier hash de estado, el plugin arma el
mismo volcado para ese día y los dos siguientes (como mucho tres veces por
sesión), aunque no haya habido rehospedaje.

Cada día, `before_compare` escribe en el log del plugin una línea por máquina:
`sync_world_rng: day … rng=… seed=… in-command draws=… private draws=… event_mt=… <sitios>`.
`draws` es el número de sorteos que hizo cada sitio redirigido del RNG del
mundo durante el día anterior; si el anfitrión y un cliente difieren en un
sitio (o un sitio solo aparece en una máquina), ese camino de código avanza el
generador compartido en una máquina y no en la otra, y desplaza todos los
sorteos posteriores del día: es la causa de que el estado diverja aunque el
contador se realinee al día siguiente. `event_mt` es el estado del MT del
gestor de eventos tal como lo dejó el día anterior, antes del reseed diario; si
difiere, el procesamiento de eventos ya divergió. El contador de sitios se
reinicia en esa misma llamada, en el mismo punto del día en todas las máquinas.

**Sitios solo del anfitrión (`world_rng_private_sites`).** El log del
2026-11-13 mostró que, en un día, el anfitrión hacía 325 sorteos dentro de
comandos y el cliente ninguno: `00820D18=35 00821F32=17 008387C2=8
00838955=1 0083DE11=41 00846408=11 0085599E=41 008569CF=40 0085CFBF=131`.
Son código de IA (trabajos de IA por frame y las decisiones diarias de la IA);
`CCountry+0x208` es 0 en las máquinas que no ejecutan la IA de ese país, por eso
solo el anfitrión los alcanza. Con `sync_world_rng=1` esos sorteos movían el
generador compartido solo en el anfitrión y el día siguiente empezaba desde otra
posición, que es el OOS que quedaba.

Con `world_rng_private_sites` cada uno de esos sitios usa su **propio** MT19937,
sembrado con el día del mundo y el índice del sitio (no con el reloj), y no
toca `g_rngCalls`. El valor es determinista en cualquier máquina que ejecute el
sitio y una carga o un rehospedaje reinicia la misma secuencia el mismo día. La
lista admite RVAs (`420D18`) o las VAs que imprime el log (`00820D18`),
separadas por espacios, comas o punto y coma; `0`, `none` o vacío desactiva el
reparto y vuelve al comportamiento anterior. Todos los jugadores deben usar la
misma lista. El resto de sitios conserva la regla de siempre (dentro de un
comando van al generador global contado; fuera, al privado por reloj) y
`sync_realign` sigue realineando el generador compartido al empezar cada día.

### Muchas culturas y coste de pops

No se encontró evidencia de que una cantidad alta de definiciones de cultura,
por sí sola, active un bucle diario por cada cultura. El efecto probable es
indirecto: culturas distintas separan grupos que de otro modo podrían formar
menos pops, y el motor recorre esos objetos individualmente. Esto encaja con el
perfil entregado: `FUN_004B9C60` sigue `pop+0x27C` y su muestra caliente espera
por el siguiente nodo; `FUN_0095EB00` también muestra stalls al leer campos del
pop. Ghidra confirma que la llamada en `0x004B9C90` ejecuta `FUN_0095EBF0`, que
inicializa acumuladores por pop.

Las opciones de reset, cultura y religión instalan el mismo thunk en la llamada
de reset de `FUN_004B9C60`, pero cada una activa únicamente sus propios hints.
El thunk conserva registros y flags, lee el siguiente pop con protección de
excepción y deja el cálculo, orden y estado de los pops al juego. El código no
prefetchea cultura o religión cuando solo está activo
`prefetch_pop_reset_chain`. Los hints no garantizan mejora; se separaron
precisamente porque el prefetch puede aumentar la presión de caché. El hook solo
se instala si el `CALL` de 3.04 coincide byte por byte.

### Búsqueda de objetivos de IA con muchos países

Ghidra muestra que `AI_TargetScan` (`0x0084B0F0`) recorre candidatos y, para
candidatos aplicables, busca su índice recorriendo la lista enlazada del país
propietario en `country+0x4A4`; el nodo contiene el objeto en `+0` y el siguiente
nodo en `+8`, y el índice comparado está en el objeto `+0x0C`. Esa búsqueda
puede costar `Q × L` para `Q` candidatos y una lista de longitud `L`. El perfil
compartido mide unos 3.9 ms/día en esta función y coloca aproximadamente el 90 %
de sus muestras propias calientes en la lectura de relación `+0x34`.

La opción nueva `optimize_ai_target_lookup=1` construye de forma perezosa un
conjunto temporal de 683 bits a partir de esa lista y consulta cada candidato
en tiempo constante, reduciendo la búsqueda a una construcción `O(L)` y
consultas `O(Q)`. El conjunto es por hilo y se invalida al entrar a cada
`AI_TargetScan`. La lógica restante de candidatos, su orden y los efectos del
juego continúan en código nativo. Si la lectura de la lista falla o supera
4 096 nodos, la ruta salta a la búsqueda nativa. Los dos puntos de parche
(`0x0084B0F0` y `0x0084B2CB`) se validan con bytes del ejecutable 3.04; si no
coinciden, no se instala.

Esta opción cambia una búsqueda interna y por eso permanece apagada por
defecto. El análisis estático muestra que el bucle candidato agrega a un vector
del objeto de IA y consulta la lista del país; no mostró una modificación de esa
lista dentro del bucle, pero hace falta medir y probar la build exacta antes de
considerarla estable. No hay resultado de compilación o benchmark registrado en
esta sesión.

No se mueve la actualización de culturas/religiones a otro procesador. El
`render_thread_core=2` solo fija temporalmente el pase de renderizado. Del mismo
modo, `ai_thread_core=2` fija temporalmente el hilo actual de `AI_FrameUpdate`;
no crea ni mueve el cálculo a un worker separado. El trabajo de simulación usa
estado compartido y el cambio de afinidad no garantiza más rendimiento.

### Decisiones y eventos: por qué tantos scripts ralentizan

Ghidra confirma que `Economy_ProcessMonthlyTick` llama a
`EventManager_DailyScan` (`0x008A7CD0`). Este alterna el recorrido de eventos
de país y provincia cada día, filtra candidatos, evalúa sus triggers, el MTTH y
la probabilidad, y puede disparar el evento. El perfil aportado mide unos
4 ms/día en esta función. La opción experimental `event_scan_interval_days=4`
parchea el gate de paridad y los dos multiplicadores de MTTH (VA
`0x008A7D33`, `0x008A7DF7`, `0x008A7FD8`). Solo se aplica si los tres grupos de
bytes coinciden con Victoria II 3.04; de lo contrario queda el escaneo nativo.
Aunque compensa la probabilidad media MTTH, los eventos sin MTTH se pueden
retrasar y la secuencia RNG cambia. No usar si se necesita sincronía multijugador
sin que todos compartan la misma DLL/configuración.

La cantidad de decisiones no prueba que se evalúen en cada tick. La copia TGCX
analizada genera miles de decisiones frente a alrededor de 150 en vanilla; eso
puede aumentar el parseo inicial y el coste al construir/mostrar la lista de
decisiones políticas. No se ha confirmado en Ghidra que exista un escaneo diario
completo de decisiones. Por eso no se añadió un skip/cache de decisiones: podría
dejar opciones obsoletas o alterar sus triggers. Para optimizar esa parte habría
que perfilar primero la apertura/actualización de esa lista y seguir sus
invalidaciones; la opción anterior reduce exclusivamente el recorrido diario de
eventos.

En la revisión de `AI_FrameUpdate` (`0x006874C0`), Ghidra mostró una cola de
tareas procesada con un presupuesto cercano a 20 ms. Para tareas asociadas a un
país, el juego comprueba que tenga provincias y que `country+0x208` no sea cero
antes de llamar a `FUN_0081E9E0`. Esa rutina invoca
`AI_ProcessPendingProposals_ForCountry` (`0x00820DF0`), que recorre una lista en
`country+0xCE4`, además de otras acciones de IA y casus belli. Las propuestas
pendientes de IA no son la lista de decisiones políticas del jugador; ese
recorrido no demuestra que miles de decisiones de script se evalúen cada día.

Las búsquedas de nombres/textos en Ghidra no localizaron un símbolo o cadena
identificable como escáner diario de decisiones. Esto tampoco descarta coste de
interfaz: falta comparar el mismo escenario con el panel cerrado y abierto, y
perfilar por separado el refresco de la lista y la simulación. Esa comprobación
queda pendiente; no se instaló un hook que omita o cachee decisiones.

### Cantidad máxima de grandes potencias

El archivo vanilla `common/defines.lua` y las copias de mods inspeccionadas
definen `country.GREAT_NATIONS_COUNT = 8`. Este es el ajuste de datos que
controla cuántas naciones entran en esa categoría; reducirlo modifica el
contenido mostrado. En Ghidra se inspeccionó `FUN_005F9260`, que crea elementos
de las listas de grandes potencias y segunda fila. El código usa tamaños de
listas/valores cargados en runtime; el `8` observado cerca del prólogo quedó
como inicialización local y no prueba por sí solo un tope global.

Causa concreta del cierre por encima de ocho en Victoria II 3.04:

- `InitGameDefines` lee `GREAT_NATIONS_COUNT` desde `common/defines.lua` y lo
  guarda escalado por 1000 en `*(int *)(*(int *)(DAT_012586dc + 0x40) + 0x1c)`.
  Los consumidores dividen por 1000, así que ocho se almacena como `8000`.
- Varias ventanas construyen nombres de control a partir de ese valor:
  - `FUN_00622270` (constructor de la ventana de diplomacia del país) recorre
    `i < GREAT_NATIONS_COUNT`, construye `sort_by_gp%d` y crea/posiciona
    `diplomacy_greatpower_info` para cada gran potencia.
  - `FUN_00625A50` (filas de países de la ventana de diplomacia) y
    `FUN_006F53A0` (filas de la ventana de producción/inversión) recorren
    `i < GREAT_NATIONS_COUNT`, construyen `country_gp%d` y escriben la
    influencia en el control devuelto.
  - `FUN_006EFDB0` (constructor de la ventana de producción) hace lo mismo con
    `sort_by_gp%d`.
- Los `.gui` de vanilla solo definen ocho controles de cada familia:
  `country_gp0`..`country_gp7` y `sort_by_gp0`..`sort_by_gp7`, en
  `interface/country_diplomacy.gui` y `interface/country_production.gui`.
- Con `GREAT_NATIONS_COUNT > 8`, la búsqueda de `country_gp8` o `sort_by_gp8`
  devuelve `NULL`. El código no comprueba el resultado y desreferencia el
  control: `[ESI+0xdc]` en `VA 0x0062742A` (ruta `country_gp%d`) y
  `[iVar4+0x54]` en `VA 0x006236A3` (ruta `sort_by_gp%d`). Eso produce una
  violación de acceso al abrir o refrescar la ventana de diplomacia o la de
  producción, no en la lista de grandes potencias del backend.
- `FUN_005F9260`, que construye `great_powers_list` y `great_powers_list2`,
  sí crea filas dinámicamente y no es el punto del cierre.

Por eso el override de datos no basta. La solución implementada no amplía los
`.gui`: `InstallGreatPowerDisplayLimit` limita los bucles de esas ventanas a los
ocho controles que existen. Las grandes potencias 9+ siguen activas en la
simulación y en el backend `great_powers_list`, pero no aparecen en las ventanas
de diplomacia ni de producción. El parche es todo-o-nada y valida cada patrón de
bytes antes de escribir:

- Cinco sitios dividen el contador escalado por 1000 con la secuencia de 17
  bytes `B8 D3 4D 62 10 F7 E9 C1 FA 06 8B C2 C1 E8 1F 03 C2`
  (`mov eax,0x10624dd3; imul ecx; sar edx,6; mov eax,edx; shr eax,0x1f; add
  eax,edx`). RVAs: `0x623589` (`FUN_00622270`), `0x627360`
  (`FUN_00625A50`), `0x6F6D0F` (`FUN_006F53A0`), `0x6F3239` y `0x6F3443`
  (`FUN_006EFDB0`, dos bucles). Cada secuencia se sustituye por `E8 rel32` más
  12 NOP. El thunk recibe el contador en `ECX`, calcula `count/1000`, devuelve
  `min(resultado, 8)` en `EAX`, conserva `ECX` y deja en `EDX` el cociente
  nativo.
- Dos sitios recorren el vector de grandes potencias y buscan
  `sort_by_gpflag%d` usando como límite el tamaño del vector. RVAs `0x6F3CA8`
  (`FUN_006F3C70`: `push esi; xor ebx,ebx; xor esi,esi`) y `0x62503A`
  (`FUN_00625000`: `sar edx,2; xor ebx,ebx`). Cada bloque de 5 bytes se
  sustituye por una llamada a un thunk que ejecuta las instrucciones originales
  y limita el registro de índice (`ECX` o `EDX`) a 8.

Los patrones corresponden a Victoria II 3.04. Si alguno no coincide, el
instalador no escribe ninguno de los siete sitios y el plugin registra el
rechazo; en ese caso hay que mantener `great_nations_count_override` en 8 o
menos para no volver a provocar el cierre.

Con el límite en 8, el plugin también limita el bucle de
`FUN_0061CA40` (`0x61F7B1`, `MOV [EBP-0x84],EAX`) que recorre el vector de
grandes potencias y busca el control hijo por índice; sin ese clamp, el índice 8
devuelve `NULL` y el juego crashea en `0x61F7FD` al pasar el mouse por las
fichas del país. El límite de visualización es 8 por defecto. Un mod puede
optar por 16 potencias visibles en la ventana de diplomacia si entrega su propio
`interface/country_diplomacy.gui` con el comentario marcador
`# v2dll_great_powers_16` y 16 controles `sort_by_gp`/`sort_by_gpflag`.
`IGoR_puir 13.0.5` usa un panel compacto de 2 columnas x 8 filas: mantiene
`diplomacy_greatpower_pos` en `30,52`, pone
`diplomacy_countpercol_and_xoffset` en `x=8` (8 filas por columna) e `y=310`
(desplazamiento x de la segunda columna), y reduce
`diplomacy_greatpower_info` a `300x30` con texturas pequeñas declaradas en
`interface/country_diplomacy.gfx` (`diplo_gp_entry_small.tga`, los iconos
pequeños de estadísticas y la bandera 16x11 de títeres). Así entran dos
columnas de ocho filas por encima de los botones de filtro (x=30..640,
y=52..292) sin tapar la lista de países ni el panel de datos. El plugin detecta
el marcador solo en el mod activo y sube el límite de diplomacia a 16; ese
mismo límite se usa en el bucle de mostrar/ocultar de pestañas (`FUN_00621C10`),
así que las 8 potencias extra se ocultan y muestran junto con las 8 vanilla al
cambiar de pestaña. La lista de países conserva sus 8 celdas `country_gp` en la ventana de
diplomacia común. `IGoR_puir 13.0.5` además aporta
`interface/country_production.gui` marcado con 16 `sort_by_gp`/`sort_by_gpflag`,
16 celdas `country_gp` compactas (paso de 25 px, `Arial10_black`) e
`invest_non_gp_extra_info` de `134x25` para que la rejilla 4x4 de inversión
ocupe los mismos 100 px de alto; el límite de producción sube a 16. El bucle de
actualización de inversión `FUN_006F4A00` recorre todo el vector de grandes
potencias y busca cada panel por índice; se añadió un clamp validado en
`VA 0x006F502E` que limita el bucle al límite de producción y evita el NULL en
`0x006F50EF` al pulsar el botón de fábrica con más de 8 potencias.

Las 16 fichas de esfera/opinión de países no gran potencia también entran en el
panel lateral: `diplomacy_non_gp_wrap_count` usa `x=4` y
`diplomacy_non_gp_extra_info` pasa a `78x35` (bandera 24x17, opinión, influencia
e inversión apiladas en `Arial10_black`, y los iconos de 16x16 debajo de la
bandera) con el fondo vanilla `GFX_diplo_extra_bg2` en `37,228`; la rejilla 4x4
ocupa la misma zona `312x140` que la rejilla 2x4 vanilla y no tapa los botones
de acciones.

### Títeres que ascienden a gran potencia

En `FUN_0053D680`, la promoción marca primero el indicador de gran potencia en
`country+0x31`. En `VA 0x0053D6A6`, el código lee `country+0xCFC` (país señor);
si no es cero, entra en la rama que obtiene y destruye la relación de satélite.
La opción `keep_puppets_when_great_powers=1` instala un salto únicamente sobre
esa lectura, devuelve cero cuando hay un señor y deja que el código nativo
continúe tras la comprobación. Así se conserva el rango de gran potencia y se
omite la destrucción del vínculo. El hook valida los seis bytes esperados y, si
no coinciden, deja el comportamiento nativo. Está apagado por defecto.

Esto conserva un estado que el juego normalmente separa: gran potencia con un
señor. Otros caminos de diplomacia o interfaz pueden suponer que esa combinación
no existe; comprobar guerras, diplomacia y persistencia en guardado/carga con
una copia de la partida. La opción no desactiva la independencia por otras
causas.

La opción `block_puppets_from_great_powers=1` (activa por defecto) aplica la
regla inversa: un país con señor no puede ascender a gran potencia, del mismo
modo que el juego excluye a los países de una sola provincia. La comprobación
nativa es `country+0xE4C > 1`; el plugin añade `country+0xCFC == 0`. Se
localizaron tres sitios de elegibilidad en Victoria II 3.04 y se sustituyó cada
`CMP` por una llamada relativa de 5 bytes más NOP:

- RVA `0x28D640` (VA `0x0068D640`): bucle principal de
  `EconomyManager_RebuildEconomicLists`; el país está en `EDI` y el nativo
  compara `[EDI+0xE4C]` con `ECX` (que vale 1).
- RVA `0x28C6C3` (VA `0x0068C6C3`): candidato dentro de `FUN_0068C660`; el país
  está en `ESI` y el nativo compara `[ESI+0xE4C]` con `EDI` (que vale 1). La
  rama siguiente es `JG`, por lo que el thunk devuelve `EAX=1` solo si el país
  es elegible.
- RVA `0x28D845` (VA `0x0068D845`): relleno de vacantes dentro de
  `EconomyManager_RebuildEconomicLists`; el país está en `EAX` y el nativo
  compara `[EAX+0xE4C]` con `1`.

Los tres thunks conservan `EAX` (y `ECX` en el tercer sitio) y terminan con
`CMP EAX,0`, de modo que los `JLE`/`JG` nativos siguen funcionando: `EAX=0`
significa no elegible. El instalador valida los tres patrones de bytes antes de
escribir; si cualquiera no coincide, no parchea ninguno y deja el comportamiento
nativo. El camino de promoción al cargar la partida (`VA 0x00682179`) no se
parchea: igual que ocurre con un país de una provincia ya guardado como gran
potencia, la siguiente reconstrucción de listas económicas lo degrada. La opción
se puede desactivar con `block_puppets_from_great_powers=0`. Si además está
activo `keep_puppets_when_great_powers=1`, la exclusión tiene prioridad: el
sujeto nunca asciende y el hook de retención no llega a actuar.

Se añadió `great_nations_count_override` al INI. `0` lo deja inactivo; de `1` a
`32`, al inicializar, busca exactamente una asignación directa
`GREAT_NATIONS_COUNT = número` en el `common/defines.lua` del `modFolder` que
entrega V2ModAPI, crea una copia inicial `defines.lua.v2dll.bak` y reemplaza
solo el entero mediante archivo temporal y reemplazo atómico. Si no encuentra
un único assignment normal, no modifica el archivo. El motor debe volver a
cargar las definiciones, así que hay que reiniciar el juego. Para volver a
vanilla, restaurar el backup o configurar `8`. Valores configurados por encima
de `32` se reescriben a `32` en el INI y se usa ese valor para corregir el
define. Cuando el valor es mayor que `8`, el plugin instala además
`InstallGreatPowerDisplayLimit` para que las ventanas de diplomacia y
producción no busquen `country_gp8+`, `sort_by_gp8+` ni `sort_by_gpflag8+`.
Cambiar el INI a `0` evita escrituras en inicios posteriores, pero no revierte el
define ya editado ni desinstala el parche de visualización; para recuperar el
archivo inicial, restaurar `defines.lua.v2dll.bak`. La combinación no se compiló
ni se validó en una partida en este entorno Linux; falta la prueba Win32/Release
en Windows.

El log se escribe en `z_CreatineCore\Logs\v2dll_country_daily_optimizer.log`.
El `.ini` se lee primero del mod activo; si el mod no trae uno, el plugin crea
y usa el `.ini` local junto a la DLL (`local_config=1`) o dentro del mod
(`local_config=0`). El
prefetch de relaciones y el perfil de `Country_DailyUpdate` se habilitan con
variables de entorno al iniciar el plugin:

| Variable | Efecto |
|---|---|
| `V2DLL_PREFETCH_RELATION_HOTSPOTS=1` | Activa hooks que prefetchean líneas de relación y pares de países. |
| `V2DLL_PREFETCH_LIVING_COUNTRIES_ONLY=1` | Limita ese prefetch especulativo a países con provincias. |
| `V2DLL_PROFILE_COUNTRY_DAILY=1` | Registra ventanas de tiempo de `Country_DailyUpdate`. |

Los hooks verifican bytes y destino del `CALL` antes de parchear. Esa protección
reduce el riesgo de modificar un sitio distinto, pero no sustituye probar con
la versión exacta del juego y hacer backup del save.

### Recorte de renderizado por cámara (pendiente)

El requisito del usuario es dibujar todo lo que cae dentro de la vista de la
cámara y descartar lo que queda fuera, **incluyendo el mapa 2D**. La opción
`disable_map_3d_scene_render` no hace eso: omite una llamada completa al pase de
lotes y puede suprimir elementos visibles. En Ghidra, `FUN_00999BB0` configura
una proyección ortográfica y envía lotes al dispositivo por medio de vtable;
esta evidencia no permite clasificarla como “solo 3D”. `Render_MapFrame` también
llama a `FUN_00999FA0`, que configura otra proyección ortográfica.

Para cumplir el requisito hay que localizar dónde el juego obtiene la cámara,
la ventana/viewport y las posiciones o límites de cada lote de mapa, y aplicar
una prueba de visibilidad antes de enviar el lote tanto en 3D como en 2D. El
recorte del viewport de Direct3D puede evitar píxeles fuera del viewport, pero
por sí solo no demuestra que el motor evite el trabajo de CPU o las llamadas de
dibujo de objetos fuera de cámara. No está implementado todavía como una opción
del plugin; omitir globalmente los pases no equivale a visibilidad correcta.

### Lectura del log compartido en pruebas

El log de prueba muestra `SKIP` para cientos de tags de tres caracteres y tags
dinámicos `D01`, `D02`, etc., tanto en `Country_PrePass` como en
`Country_DailyUpdate`. Por tanto, “sin provincias” describe una condición de
runtime, no una prueba de que el país/slot sea basura o haya sido anexado. Los
resúmenes de `skipped_calls=20000` son contadores acumulados de llamadas
omitidas desde que inició el proceso, no 20 000 países distintos. La limpieza
de ejércitos y la supresión del pase de lotes aparece habilitada en el encabezado
de esa sesión; ese texto solo confirma la activación, no el resultado visual ni
que se hayan borrado ejércitos.

En otra sesión de juego el patrón apareció en índices hasta 574, compatible con
una partida/mod que registra más slots que el escenario vanilla. El log emite
cada país solo en su primera aparición y luego resume cada mil omisiones; esas
líneas no miden el tiempo ahorrado. El encabezado también indicaba activos el
limpiador optativo de ejércitos sin tierra y la supresión de la escena de mapa
3D. El mensaje `enabled` confirma configuración, no el resultado ni la
corrección visual. Para atribuir mejoras hay que cambiar una opción por vez y
comparar ticks/frame bajo el mismo save.

## Paralelismo: por qué no se ha activado

No se ha implementado una versión multinúcleo de `Country_DailyUpdate`. Los
perfiles y desensamblados muestran escrituras cruzadas: por ejemplo,
`Country_PrePass` mueve valores a otros países y otras funciones recorren
relaciones compartidas, provincias, pops, mercados y colas globales. Dividir el
ciclo entre hilos sin conocer dependencias, orden de actualización y exclusión
mutua puede producir resultados no deterministas, corrupción de listas o
desyncs. Una vía segura requeriría clasificar primero las escrituras por fase y
demostrar qué países/provincias son independientes.

## Límites del análisis y siguientes comprobaciones

1. Repetir los perfiles con la misma partida, CPU, velocidad y condiciones de
   red antes/después de cada opción. Separar tiempo de pared, espera de red y
   trabajo de CPU.
2. Verificar en una partida de prueba si el ejército fantasma está en la lista
   `country+0x7B4`, y si el destructor nativo lo elimina correctamente de mapa,
   transporte, selección y save/load.
3. Confirmar con Ghidra el lifecycle de slots de país, banderas (`country
   flags`) y el evento de anexión. Las notas disponibles aquí **no confirman**
   si el juego evalúa/carga todas las flags de cada slot sin país.
4. Volver a validar direcciones, offsets, calling conventions y bytes del hook
   cuando cambien el ejecutable, DLC/build o mod que modifica código nativo.
5. El muestreador de pila puede producir falsos retornos por locals sin
   inicializar. Validar primero el encadenamiento EBP y las instrucciones
   `CALL rel32`; valores de frame cercanos a `0xFFFFFFFF` pueden aparecer tarde
   en la partida y los checks de límites no deben desbordar.
6. Para investigar el lag con muchas decisiones, comparar el mismo save con el
   panel cerrado y abierto; medir separado `AI_FrameUpdate`, el refresco UI de
   decisiones y el tick. No asumir que
   `AI_ProcessPendingProposals_ForCountry` procesa decisiones políticas.
7. Para probar `optimize_ai_target_lookup`, compilar Win32/Release, conservar
   la DLL anterior y el save, dejar desactivados los prefetch y opciones que
   cambian simulación, habilitar solo esa clave y comparar con una ejecución
   idéntica con la clave a cero. No hay build ni benchmark registrado de esa
   opción en estas notas.

Ghidra muestra que `FUN_005F9260` construye los widgets de las listas de grandes
potencias (`great_powers_list` y `great_powers_list2`) por una ruta de interfaz
compilada aparte. Cambiar el define Lua no redimensiona esa ruta ni otros
consumidores binarios. Eso explica por qué el override de datos no basta para
soportar más de ocho; sin un crash dump no es posible atribuir el cierre a una
instrucción única. Por seguridad el plugin ya no escribe valores mayores a 8.


## Hotjoin (late-join) - estado actual
- Host: al detectar una conexion entrante en partida, pausa, guarda, sirve el save por TCP y muestra en el lobby la fila del invitado (bandera rebelde gris). Cuando el cliente elige pais la bandera se actualiza a ese pais en gris; solo cuando el cliente entra de verdad al lobby (CPlayerConnected nativo, conexion nueva real) la bandera pasa a clara y se habilita START.
- hotjoin_auto_resume=0 por defecto: el host pulsa START manualmente. El gate START bloquea hasta que el invitado tiene pais y ha llegado al lobby (bandera clara).
- Cliente: carga el save en la pantalla de seleccion, elige pais, entra automaticamente al lobby de la partida creando su propia sesion nativa (conexion real al host, sin simular la conexion), marca sus filas como arrived (banderas claras) y envia CPlayerConnected. El host conserva la fila/nodo del invitado durante la transicion (se ignora el leave transitorio del lobby frontend).
- Se sincronizan las banderas humanas (app+0xAEC: pais del host=1, pais del invitado=2) y se elimina el nodo de jugador obsoleto del frontend en el cliente.
- Header de transferencia de save (64 bytes, V2HJ) con identidad del host (id, pais, tag, nombre) para anadir al host al player list del cliente.

## Hotjoin - iteracion final (kick/ban, OOS, IA, lobby)
- Tab: dos botones por fila solo en el host y solo en filas ajenas: v2dll_kick (desconecta sin banear; llama a net vtable+0x40) y v2dll_ban (anade a la lista de baneados con FUN_009B1100 y luego desconecta). Las filas se emparejan con su jugador por el nombre mostrado (name/name_label), no por orden.
- El contador y cola de la lista de jugadores (app+0x1C/+0x20) se mantienen al anadir el nodo del host en el cliente y al borrar el nodo obsoleto del frontend.
- OOS: se descarta el aviso falso "(not checked)" cuando un vector solo tiene los 2 elementos del juego; al pulsar START y al entrar el cliente al lobby se reinicia el RNG global de forma determinista (semilla derivada de la fecha del mundo) en ambos lados.
- Control humano: ademas de marcar human[country], se elimina el objeto IA del pais controlado por humano usando la misma secuencia nativa (erase del vector world+0xA4, destructor y free, +0x208=0).
- El lobby del host se vuelve a mostrar periodicamente mientras el flujo hotjoin esta activo.

## Hotjoin - reapertura real del lobby y chat
- El lobby del host en partida se reabre con la misma rutina nativa que usa el juego al abrir el lobby: FUN_00694CA0 (RVA 0x294CA0) sobre el CIngameLobby (habilita background, muestra el lobby por CLobbyInterface +0x2C y enfoca lobby_chat_edit), ademas del show periodico mientras el flujo esta activo.
- Se dejo de forzar app+0x60 cada frame: ese byte es el flag de refresco de UI que CGame::Update consume cerrando/reconstruyendo la ventana de chat (FUN_00651300/FUN_0064F850). Forzarlo impedia cerrar el chat con Tab en partidas hotjoin; ahora el toggle nativo de Tab (abrir/cerrar) funciona.
- Si CStartGame::Execute falla momentaneamente en el cliente, se reintenta la entrada al lobby; y el host ya no cancela el flujo por la desaparicion breve del nodo del invitado despues de elegir pais.

## Hotjoin - kick/ban en lobby y reingreso
- ingamelobby.gui anade v2dll_ban junto a button_kick. El button_kick nativo del lobby ahora ejecuta KICK sin banear (interceptado en FUN_007746F0), el nuevo v2dll_ban banea (lista FUN_009B1100 + desconexion). En Tab siguen los dos botones.
- El host puede pulsar START aunque el invitado ya no este (tras kick/desconexion) si ya habia llegado al lobby (bandera clara); el flujo solo se cancela automaticamente si el invitado aun estaba en gris/sin llegar.
- El lobby del host se reabre con FUN_00694CA0 tambien periodicamente durante el flujo activo.

## Hotjoin - kick/ban nativo del lobby de partida
- El boton nativo button_kick del lobby de partida (FUN_00698660 -> FUN_00696360) ahora ejecuta KICK: se engancha FUN_00696360 (RVA 0x296360) y se salta solo la llamada a FUN_009B1100 (lista de baneados) mediante el hook de RVA 0x5B1100; el resto (quitar fila, desconectar con net vtable+0x40, avisos de salida) sigue siendo nativo.
- El boton nuevo v2dll_ban de ingamelobby.gui ejecuta la misma rutina nativa con el baneo activado.
- Si se expulsa a un invitado antes de que llegue (bandera gris), el flujo hotjoin se cancela y el host puede continuar/START; si ya habia llegado, el gate de START permite iniciar aunque el invitado ya no este.
- Se quito la reapertura periodica de FUN_00694CA0 para no interferir con los clics del lobby; se llama una sola vez al iniciar el flujo.
