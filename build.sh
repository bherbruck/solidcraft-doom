#!/usr/bin/env bash
# Builds the Doom screen plugin: build/doom.wasm and build/doom-<version>.zip.
#
# Needs: wasi-sdk (clang + wasi-libc), wasm-tools, wit-bindgen (C), cargo (the shader check),
# python3, zip, curl.
# Point DOOM_TOOLS at a folder holding wasi-sdk-*/ and bin/{wasm-tools,wit-bindgen,wasm-opt},
# or set WASI_SDK, WASM_TOOLS, WIT_BINDGEN and WASM_OPT (optional) one by one.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
DOOM_TOOLS="${DOOM_TOOLS:-$HOME/tlabs/doom-tools}"
WASI_SDK="${WASI_SDK:-$(ls -d "$DOOM_TOOLS"/wasi-sdk-*/ 2>/dev/null | sort | tail -1)}"
WASI_SDK="${WASI_SDK%/}"
WASM_TOOLS="${WASM_TOOLS:-$DOOM_TOOLS/bin/wasm-tools}"
WIT_BINDGEN="${WIT_BINDGEN:-$DOOM_TOOLS/bin/wit-bindgen}"
WASM_OPT="${WASM_OPT:-$DOOM_TOOLS/bin/wasm-opt}"
JOBS="${JOBS:-8}"
VERSION="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$ROOT/plugin.json")"

B="$ROOT/build"
rm -rf "$B/obj" "$B/gen"
mkdir -p "$B/obj" "$B/gen"

# --- Freedoom ------------------------------------------------------------------------------
FREEDOOM_ZIP_URL="https://github.com/freedoom/freedoom/releases/download/v0.13.0/freedoom-0.13.0.zip"
FREEDOOM_ZIP_SHA256="3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59"
FREEDOOM_WAD_SHA256="7323bcc168c5a45ff10749b339960e98314740a734c30d4b9f3337001f9e703d"
WAD="$ROOT/freedoom/freedoom1.wad"
if [ ! -f "$WAD" ]; then
    echo "fetching Freedoom 0.13.0"
    curl -fsSL -o "$B/freedoom.zip" "$FREEDOOM_ZIP_URL"
    echo "$FREEDOOM_ZIP_SHA256  $B/freedoom.zip" | sha256sum -c -
    python3 -I -c 'import zipfile,sys; z=zipfile.ZipFile(sys.argv[1]); open(sys.argv[2],"wb").write(z.read("freedoom-0.13.0/freedoom1.wad"))' "$B/freedoom.zip" "$WAD"
fi
echo "$FREEDOOM_WAD_SHA256  $WAD" | sha256sum -c - >/dev/null
WAD_LEN=$(stat -c %s "$WAD")
if [ ! -f "$B/freedoom1.wad.z" ] || [ "$WAD" -nt "$B/freedoom1.wad.z" ]; then
    python3 -I -c 'import zlib,sys; open(sys.argv[2],"wb").write(zlib.compress(open(sys.argv[1],"rb").read(),9))' "$WAD" "$B/freedoom1.wad.z"
fi

# --- Bindings --------------------------------------------------------------------------------
"$WIT_BINDGEN" c --world screen-plugin --out-dir "$B/gen" "$ROOT/wit" >/dev/null

# --- Compile ---------------------------------------------------------------------------------
CC="$WASI_SDK/bin/clang"
CFLAGS=(--target=wasm32-wasip1 --sysroot="$WASI_SDK/share/wasi-sysroot" -O2 -g0
        -DDOOM_CANVAS -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200
        -DNORMALUNIX -DLINUX -D_DEFAULT_SOURCE -D_WASI_EMULATED_SIGNAL
        -Wno-everything -I"$ROOT/doomgeneric" -I"$ROOT/src" -I"$B/gen")

DOOM_SRC="dummy am_map doomdef doomstat dstrings d_event d_items d_iwad d_loop d_main d_mode d_net
f_finale f_wipe g_game hu_lib hu_stuff info i_cdmus i_endoom i_joystick i_scale i_sound i_system
i_timer memio m_argv m_bbox m_cheat m_config m_controls m_fixed m_menu m_misc m_random p_ceilng
p_doors p_enemy p_floor p_inter p_lights p_map p_maputl p_mobj p_plats p_pspr p_saveg p_setup
p_sight p_spec p_switch p_telept p_tick p_user r_bsp r_data r_draw r_main r_plane r_segs r_sky
r_things sha1 sounds statdump st_lib st_stuff s_sound tables v_video wi_stuff w_checksum w_file
w_main w_wad z_zone w_file_stdc i_input i_video doomgeneric"

jobs=()
for s in $DOOM_SRC; do jobs+=("$ROOT/doomgeneric/$s.c"); done
for s in doom_screen wasi_stubs w_file_mem; do jobs+=("$ROOT/src/$s.c"); done
jobs+=("$B/gen/screen_plugin.c")

printf '%s\n' "${jobs[@]}" | xargs -P "$JOBS" -I{} sh -c '
    src="$1"; shift; out="$1/obj/$(basename "$src" .c).o"; shift
    "$@" -c "$src" -o "$out"' _ {} "$B" "$CC" "${CFLAGS[@]}"

"$CC" "${CFLAGS[@]}" -Wno-c23-extensions -DFREEDOOM_Z_PATH="\"$B/freedoom1.wad.z\"" \
    -DFREEDOOM_WAD_LEN="$WAD_LEN" -c "$ROOT/src/freedoom_data.c" -o "$B/obj/freedoom_data.o"

MINIZ_FLAGS=(-DMINIZ_NO_STDIO -DMINIZ_NO_TIME -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_ZLIB_APIS
             -DMINIZ_NO_DEFLATE_APIS -DMINIZ_NO_MALLOC)
"$CC" "${CFLAGS[@]}" "${MINIZ_FLAGS[@]}" -c "$ROOT/third_party/miniz/miniz.c" -o "$B/obj/miniz.o"

# --- Link ------------------------------------------------------------------------------------
"$CC" --target=wasm32-wasip1 --sysroot="$WASI_SDK/share/wasi-sysroot" -nostartfiles -Wl,--no-entry \
    -Wl,-z,stack-size=1048576 -Wl,--gc-sections -Wl,--strip-all \
    "$B"/obj/*.o "$B/gen/screen_plugin_component_type.o" -o "$B/doom.core.wasm"

if [ -x "$WASM_OPT" ]; then
    "$WASM_OPT" -O2 --enable-bulk-memory --enable-nontrapping-float-to-int --enable-sign-ext \
        --enable-mutable-globals "$B/doom.core.wasm" -o "$B/doom.core.opt.wasm"
    mv "$B/doom.core.opt.wasm" "$B/doom.core.wasm"
fi

"$WASM_TOOLS" component new "$B/doom.core.wasm" -o "$B/doom.wasm"
"$WASM_TOOLS" validate "$B/doom.wasm"

# The host links only craft:plugin imports: refuse anything else.
"$WASM_TOOLS" component wit "$B/doom.wasm" > "$B/doom.wit"
if grep -E '^\s*import ' "$B/doom.wit" | grep -vE 'import craft:plugin/(log|source|types)@' ; then
    echo "error: doom.wasm imports something other than craft:plugin (see above)" >&2
    exit 1
fi

# --- Shader ----------------------------------------------------------------------------------
# The CRT look is a SolidCraft screen shader: check it with naga against the host's declarations,
# as SolidCraft does when it installs and draws the plugin.
cargo run --quiet --release --manifest-path "$ROOT/tools/check-shader/Cargo.toml" -- "$ROOT/shaders/crt.wgsl"

# --- Package ---------------------------------------------------------------------------------
P="$B/package/doom"
rm -rf "$B/package"
mkdir -p "$P/licenses"
cp "$ROOT/plugin.json" "$B/doom.wasm" "$ROOT/shaders/crt.wgsl" "$P/"
cp "$ROOT/COPYING" "$P/COPYING"
cp "$ROOT/NOTICE.md" "$P/NOTICE.md"
cp "$ROOT/freedoom/COPYING.txt" "$P/licenses/freedoom-COPYING.txt"
cp "$ROOT/freedoom/CREDITS.txt" "$P/licenses/freedoom-CREDITS.txt"
cp "$ROOT/third_party/miniz/LICENSE" "$P/licenses/miniz-LICENSE.txt"
rm -f "$B/doom-$VERSION.zip"
python3 -I - "$B/package" "$B/doom-$VERSION.zip" <<'PY'
import os, sys, zipfile
root, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for dirpath, _, names in sorted(os.walk(os.path.join(root, "doom"))):
        for n in sorted(names):
            full = os.path.join(dirpath, n)
            rel = os.path.relpath(full, os.path.join(root, "doom"))
            info = zipfile.ZipInfo(rel, date_time=(2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            z.writestr(info, open(full, "rb").read(), compresslevel=9)
PY
ls -l "$B/doom.wasm" "$B/doom-$VERSION.zip"
