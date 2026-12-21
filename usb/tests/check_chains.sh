#!/bin/sh
set -eu
# Arguments are the fpSup loader-v4 include directory and a display v2 FPM.
root=$(cd "$(dirname "$0")/../resident" && pwd)
debug="$root/fpl-usb-debug"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c11 -Wall -Werror -DFPL_RESIDENT_LUT_BOOT -DFPL_RESIDENT_DISPLAY_HOOKS \
  -I"$debug" -I"$1" "$(dirname "$0")/chain_host.c" "$debug/plugin.c" "$debug/upload.c" \
  "$root/fpl-device-hdr/loader_rebase.c" "$root/aux/aux_resident_gate.c" -lz -o "$tmp/test"
"$tmp/test" "$2"
