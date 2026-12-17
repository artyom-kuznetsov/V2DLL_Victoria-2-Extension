#!/usr/bin/env bash
# Sign a compiled Windows DLL on Linux (Authenticode / SHA-256).
#
# Code signing is applied to the .dll, not to the .cpp. Smart App Control on
# Windows 11 rejects new unsigned binaries with 0xc0e90002
# (STATUS_SYSTEM_INTEGRITY_POLICY_VIOLATION). A trusted code-signing certificate
# is the only public fix; a self-signed certificate is only useful for local
# testing where you install the certificate as trusted.
#
# Usage:
#   JSIGN_JAR=/path/to/jsign.jar ./sign_release_linux.sh Release/v2dll_mod.dll mi-certificado.pfx
# or, if osslsigncode is installed:
#   ./sign_release_linux.sh Release/v2dll_mod.dll mi-certificado.pfx
#
# The password is read from the terminal (or SIGN_PFX_PASSWORD) and is never
# written to the repository. JSIGN_JAR can point to the jsign release jar:
#   https://github.com/ebourg/jsign/releases
set -euo pipefail

DLL="${1:-}"
PFX="${2:-${SIGN_PFX:-}}"
if [[ -z "$DLL" || -z "$PFX" ]]; then
    echo "Usage: $0 <dll> [certificate.pfx]" >&2
    echo "   or: SIGN_PFX=... $0 <dll>" >&2
    exit 1
fi
[[ -f "$DLL" ]] || { echo "DLL not found: $DLL" >&2; exit 1; }
[[ -f "$PFX" ]] || { echo "PFX not found: $PFX" >&2; exit 1; }

if [[ ! -f "$DLL" ]]; then
    echo "DLL not found: $DLL" >&2
    exit 1
fi

# The game is 32-bit. Refuse to sign a 64-bit DLL by mistake.
if command -v file >/dev/null; then
    file "$DLL" | grep -q "PE32 executable" || {
        echo "warning: $DLL does not look like a PE32 (x86) DLL" >&2
    }
    file "$DLL" | grep -q "PE32+ executable" && {
        echo "error: $DLL is PE32+ (x64); the game needs Win32/x86" >&2
        exit 1
    }
fi

PASS="${SIGN_PFX_PASSWORD:-}"
if [[ -z "$PASS" ]]; then
    read -rsp "PFX password: " PASS
    echo
fi
TSA="${TSA_URL:-http://timestamp.digicert.com}"
cp -f "$DLL" "$DLL.unsigned.bak"

if [[ -n "${JSIGN_JAR:-}" && -f "${JSIGN_JAR}" ]]; then
    java -jar "$JSIGN_JAR" \
        --keystore "$PFX" --storepass "$PASS" --storetype PKCS12 \
        --tsaurl "$TSA" --name "V2DLL" --alg SHA-256 "$DLL"
elif command -v osslsigncode >/dev/null; then
    TMP="$(mktemp "${TMPDIR:-/tmp}/v2dll-sign.XXXXXX")"
    osslsigncode sign -pkcs12 "$PFX" -pass "$PASS" -t "$TSA" \
        -h sha256 -in "$DLL.unsigned.bak" -out "$TMP"
    mv -f "$TMP" "$DLL"
else
    echo "error: install osslsigncode or set JSIGN_JAR to the jsign jar" >&2
    echo "  Arch: pacman -S osslsigncode" >&2
    echo "  Portable: https://github.com/ebourg/jsign/releases" >&2
    exit 1
fi

# A successful signature adds a PE security directory.
if command -v objdump >/dev/null; then
    objdump -p "$DLL" | grep -A1 "Security Directory" || true
fi
echo "Signed: $DLL"
echo "Unsigned copy kept at: $DLL.unsigned.bak"
