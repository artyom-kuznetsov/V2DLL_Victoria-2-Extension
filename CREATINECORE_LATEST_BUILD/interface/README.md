# Carpeta `interface` del proyecto

Archivos GUI listos para copiar o editar si hace falta agregar/mover un botón.
Los archivos con sufijo `.gui.disabled` **no los carga el juego**: son plantillas
de referencia. Para activar una, quitale el `.disabled` (por ejemplo
`ingamelobby.gui.disabled` → `ingamelobby.gui`) y el mod pisará el archivo base.

## Contenido

| Archivo | Qué define | Cuándo se usa |
|---|---|---|
| `ingamelobby.gui` / `ingamelobby.gui.disabled` | Lobby en partida (pantalla de Tab): `ingame_lobby_window`, `ingame_multiplayer_entry`, `button_kick`, `player_lost_window` con `rehost_button`. | Botones del lobby en partida y botón Rehost del diálogo de jugador perdido. El `.gui` activo es la copia del `.disabled`. |
| `temp_frontend.gui.disabled` | Frontend multijugador: `multiplayer_menu`, `multiplayer_connect_menu`, `multiplayer_entry_server` con `button_kick`/`button_ban`, `ok_host_button`, etc. | Botones de la pantalla de hostear/unirse. |
| `lobby.gui.disabled` | Ventana `lobby` del frontend: pestaña de partidas guardadas (`savedgame_tab`), `checksum`, lista `save_games`. | Pantalla de hostear/cargar partida. |
| `menubar.gui` | Menú en partida (ya activo en el mod): barra superior, panel de Tab (`chat_window`, `chat_list`) y el `button_kick` de partida (dentro de `chat_window`, encima de las banderas/nombres de jugador). | No tocar salvo que agregues un botón al menú. |
| `topbar.gui` | Barra superior (ya activa en el mod). | No tocar salvo que agregues un botón a la barra. |

## Botón de kick

En `ingamelobby.gui` el control ya existe dentro de `ingame_multiplayer_entry`:

```
guiButtonType = {
    name = "button_kick"
    quadTextureSprite = "GFX_button_kick_small"
    tooltip = ""
    tooltipText = ""
    delayedTooltipText = ""
    position = { x=205 y =2 }
}
```

El plugin (`[Multiplayer] host_only_kick=1`) lo mueve en tiempo de ejecución
buscando el par vanilla `(205,2)` y lo deja en `kick_button_x`/`kick_button_y`
(por defecto `23,5`, encima de la bandera). Por eso la plantilla mantiene
`(205,2)`: así el escaneo del plugin lo encuentra. Si querés posicionarlo desde
el archivo, cambiá la `position` y usá los mismos valores en el INI.

En `temp_frontend.gui` hay dos controles equivalentes dentro de
`multiplayer_entry_server`:

```
guiButtonType = {
    name = "button_kick"
    quadTextureSprite = "GFX_button_kick_small"
    position = { x=154 y =10 }
}
guiButtonType = {
    name = "button_ban"
    quadTextureSprite = "GFX_button_ban_small"
    position = { x=177 y =10 }
}
```

### Botón de kick del panel de Tab (en partida)

El panel de Tab es `chat_window` (dentro de `menubar.gui`), con los filtros
`none/allies/foes/all`, el cuadro `chat_message` y el registro `chat_list` (el
historial de chat, no la lista de jugadores). Las banderas y nombres de los
jugadores son hijos de `chat_window` y empiezan en `(90,30)`
(`chat_shield_start`). El plugin (`host_only_kick=1`) recorre las filas de
jugador cuando `FUN_0064F850` las reconstruye y registra un botón `v2dll_kick`
por fila. Hay que declararlo en las dos plantillas: `player_entry` (pocos
jugadores) y `short_player_entry` (muchos jugadores):

```
# dentro de player_entry
guiButtonType = {
    name = "v2dll_kick"
    position = { x = 22 y = -13 }
    quadTextureSprite = "GFX_button_kick_small"
    buttonText = ""
}

# dentro de short_player_entry
guiButtonType = {
    name = "v2dll_kick"
    position = { x = 7 y = -13 }
    quadTextureSprite = "GFX_button_kick_small"
    buttonText = ""
}
```

El sprite `GFX_button_kick_small` ya existe en `interface/temp_frontend.gfx`.
Solo el anfitrión ve los botones y nunca aparece en su propia fila. Al pulsar el
botón de un jugador, ese jugador sale de la partida y vuelve al menú, y su país
pasa a la IA. En los clientes los botones se ocultan y el handler los ignora.

### Botón Rehost del diálogo de jugador perdido

En `ingamelobby.gui`, dentro de `player_lost_window`, el plugin
(`auto_rehost=1`) busca este control y le registra su manejador:

```
guiButtonType = {
    name = "rehost_button"
    position = { x=178 y =240 }
    quadTextureSprite = "GFX_button_standard_144"
    buttonText = "REHOST"
    buttonFont = "vic_18_black"
}
```

Queda debajo de `continue_button` (`178,200`). Al pulsarlo, el anfitrión guarda
`save games/r.v2`, avisa a los clientes y vuelve al menú para rehospedar. Si
borrás el control, el plugin no puede registrar el botón y el diálogo queda como
el vanilla.

## Cómo agregar un botón nuevo

1. Elegí el `windowType` donde va el botón y agregá un bloque `guiButtonType`
   con un `name` único dentro de esa ventana. El motor busca los controles por
   ese nombre (`GetControl("nombre")`).
2. `quadTextureSprite` tiene que existir en un `.gfx` cargado (por ejemplo
   `interface/core.gfx` o `interface/temp_frontend.gfx`). Si usás un sprite
   nuevo, agregalo al `.gfx` correspondiente.
3. Copiá el archivo `.disabled` a `.gui` para activarlo y reiniciá el juego.
4. Si el botón lo va a manejar el DLL, el nombre tiene que coincidir con el que
   busca el plugin (`button_kick` para el kick actual). Para un botón nuevo hace
   falta enganchar su manejador nativo o su slot de vtable, no alcanza con el
   `.gui`.

## Notas

- Los `.gui` del mod se suman a los del juego base; si un archivo no está en el
  mod, se usa el del juego. Por eso estas plantillas son opcionales.
- Los archivos están en CRLF, igual que los originales de Victoria II.
- `player_lost_window` (en `ingamelobby.gui`) es la ventana que el plugin usa
  para el `auto_rehost`; no la borres si activás ese archivo.
