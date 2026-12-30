#!/usr/bin/env bash
# Builds libass, with FreeType, HarfBuzz and FriBidi inside it, for the media module's five platforms with Zig, on Linux.
#
#   ./build.sh                    every platform
#   ./build.sh linux-x64 ...      some: linux-x64 linux-aarch64 windows-x64 macos-x64 macos-aarch64
#
# Needs git, curl, gcc, nasm and python3. Sources and each build's objects go to $ASS_WORK (~/.cache/crystal-ass); the
# libraries to ../src/main/resources/natives/<platform>/.
set -euo pipefail

ZIG_VERSION=0.13.0
ZIG_SHA256=d45312e61ebcc48032b77bc4cf7fd6915c11fa16e4aad116b66c9468211230ea

HERE=$(cd "$(dirname "$0")" && pwd)
NATIVES=$HERE/../src/main/resources/natives
WORK=${ASS_WORK:-$HOME/.cache/crystal-ass}
JOBS=${JOBS:-2}
mkdir -p "$WORK"

ZIG=$WORK/zig-linux-x86_64-$ZIG_VERSION/zig
if [ ! -x "$ZIG" ]; then
    curl -fsSL -o "$WORK/zig.tar.xz" "https://ziglang.org/download/$ZIG_VERSION/zig-linux-x86_64-$ZIG_VERSION.tar.xz"
    echo "$ZIG_SHA256  $WORK/zig.tar.xz" | sha256sum -c -
    tar -xJf "$WORK/zig.tar.xz" -C "$WORK"
fi

fetch() { # name tag commit url
    [ -d "$WORK/$1" ] || git clone -q --depth 1 --branch "$2" "$4" "$WORK/$1"
    [ "$(git -C "$WORK/$1" rev-parse HEAD)" = "$3" ] || { echo "$1 is not $2" >&2; exit 1; }
}
fetch freetype VER-2-13-3 42608f77f20749dd6ddc9e0536788eaad70ea4b5 https://gitlab.freedesktop.org/freetype/freetype.git
fetch harfbuzz 10.4.0 3ef8709829a5884517ad91a97b32b9435b2f20d1 https://github.com/harfbuzz/harfbuzz.git
fetch fribidi v1.0.16 68162babff4f39c4e2dc164a5e825af93bda9983 https://github.com/fribidi/fribidi.git
fetch libass 0.17.3 e46aedea0a0d17da4c4ef49d84b94a7994664ab5 https://github.com/libass/libass.git

# FriBidi's tables are generated from the Unicode data it carries
GEN=$WORK/fribidi-gen
if [ ! -f "$GEN/done" ]; then
    mkdir -p "$GEN"
    F=$WORK/fribidi
    sed -e 's/@PACKAGE@/fribidi/; s/@PACKAGE_NAME@/GNU FriBidi/; s/@PACKAGE_BUGREPORT@//; s/@FRIBIDI_VERSION@/1.0.16/' \
        -e 's/@FRIBIDI_MAJOR_VERSION@/1/; s/@FRIBIDI_MINOR_VERSION@/0/; s/@FRIBIDI_MICRO_VERSION@/16/' \
        -e 's/@FRIBIDI_INTERFACE_VERSION@/4/g; s/@SIZEOF_INT@/4/; s/@FRIBIDI_MSVC_BUILD_PLACEHOLDER@//' \
        -e 's/@configure_input@/generated/' "$F/lib/fribidi-config.h.in" > "$GEN/fribidi-config.h"
    printf '#define %s 1\n' STDC_HEADERS HAVE_STRINGIZE HAVE_STRING_H HAVE_STDLIB_H HAVE_MEMORY_H > "$GEN/config.h"
    U=$F/gen.tab/unidata
    host() { gcc -O1 -DHAVE_CONFIG_H -I"$GEN" -I"$F/lib" -I"$F/gen.tab" "$@"; }
    host -o "$GEN/gen-version" "$F/gen.tab/gen-unicode-version.c"
    "$GEN/gen-version" "$U/ReadMe.txt" "$U/BidiMirroring.txt" gen-unicode-version > "$GEN/fribidi-unicode-version.h"
    table() { # name inputs...
        local name=$1; shift
        host -o "$GEN/gen-$name" "$F/gen.tab/gen-$name-tab.c" "$F/gen.tab/packtab.c"
        "$GEN/gen-$name" 2 "$@" "gen-$name-tab" > "$GEN/$name.tab.i"
    }
    table bidi-type "$U/UnicodeData.txt"
    table joining-type "$U/UnicodeData.txt" "$U/ArabicShaping.txt"
    table arabic-shaping "$U/UnicodeData.txt"
    table mirroring "$U/BidiMirroring.txt"
    table brackets "$U/BidiBrackets.txt" "$U/UnicodeData.txt"
    table brackets-type "$U/BidiBrackets.txt"
    touch "$GEN/done"
fi

FT_SOURCES="base/ftsystem base/ftinit base/ftdebug base/ftbase base/ftbitmap base/ftglyph base/ftmm base/ftsynth
    base/ftstroke base/ftbbox base/ftfstype base/ftgxval base/ftwinfnt base/ftbdf base/ftcid base/ftpfr
    base/fttype1 base/ftpatent base/ftgasp base/ftotval autofit/autofit truetype/truetype type1/type1
    cff/cff cid/type1cid pfr/pfr type42/type42 winfonts/winfnt pcf/pcf psaux/psaux psnames/psnames pshinter/pshinter
    sfnt/sfnt smooth/smooth raster/raster sdf/sdf bdf/bdf svg/svg gzip/ftgzip lzw/ftlzw"

build() {
    local platform=$1 target arch os
    case $platform in
        linux-x64)     target=x86_64-linux-gnu.2.17  arch=x86_64  os=linux ;;
        linux-aarch64) target=aarch64-linux-gnu.2.17 arch=aarch64 os=linux ;;
        windows-x64)   target=x86_64-windows-gnu     arch=x86_64  os=windows ;;
        macos-x64)     target=x86_64-macos           arch=x86_64  os=macos ;;
        macos-aarch64) target=aarch64-macos          arch=aarch64 os=macos ;;
        *) echo "no platform $platform" >&2; exit 1 ;;
    esac
    echo "== $platform"
    local start dir
    start=$(date +%s)
    dir=$(mktemp -d "$WORK/build-$platform.XXXXXX")
    mkdir "$dir/obj"
    cd "$dir"

    local cflags=(-target $target -O2 -ffunction-sections -fdata-sections -fvisibility=hidden -fPIC -fno-sanitize=undefined)
    local posix=()
    [ $os != windows ] && posix=(-DHAVE_PTHREAD=1)
    local pids=()
    compile() { # object compiler args...
        local object=$1 tool=$2; shift 2
        "$ZIG" "$tool" "${cflags[@]}" "$@" -c -o "obj/$object.o" &
        pids+=($!)
        while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n; done
    }

    local f
    for f in $FT_SOURCES; do
        compile "ft-${f//\//-}" cc -DFT2_BUILD_LIBRARY -I"$WORK/freetype/include" "$WORK/freetype/src/$f.c"
    done
    compile harfbuzz c++ -std=c++17 -fno-exceptions -fno-rtti -DHAVE_FREETYPE=1 "${posix[@]}" \
        -I"$WORK/freetype/include" -I"$WORK/harfbuzz/src" "$WORK/harfbuzz/src/harfbuzz.cc"
    for f in "$WORK"/fribidi/lib/*.c; do
        compile "fb-$(basename "$f" .c)" cc -DHAVE_CONFIG_H -DFRIBIDI_LIB_STATIC -I"$GEN" -I"$WORK/fribidi/lib" "$f"
    done

    {
        echo '#define CONFIG_ASM 1'
        if [ $arch = x86_64 ]; then echo '#define ARCH_X86 1'; else echo '#define ARCH_AARCH64 1'; fi
        echo '#define CONFIG_LARGE_TILES 0'
        echo '#define CONFIG_SOURCEVERSION "libass 0.17.3"'
        echo '#define HAVE_STRDUP 1'
        echo '#define HAVE_FSTAT 1'
        if [ $os != windows ]; then echo '#define HAVE_STRNDUP 1'; fi
        # The system's fonts for what a file does not carry: DirectWrite is the only provider needing nothing at load
        if [ $os = windows ]; then echo '#define CONFIG_DIRECTWRITE 1'; fi
    } > config.h
    local ass=$WORK/libass/libass
    local includes=(-I"$dir" -I"$ass" -I"$WORK/freetype/include" -I"$WORK/harfbuzz/src" -I"$WORK/fribidi/lib" -I"$GEN")
    for f in "$ass"/*.c "$ass"/c/*.c; do
        case $(basename "$f") in
            ass_fontconfig.c | ass_coretext.c) continue ;;
            ass_directwrite.c) [ $os = windows ] || continue ;;
        esac
        compile "ass-$(basename "$f" .c)" cc -DFRIBIDI_LIB_STATIC "${includes[@]}" "$f"
    done
    if [ $arch = x86_64 ]; then
        local format=elf64 prefix=()
        [ $os = windows ] && format=win64
        [ $os = macos ] && format=macho64 prefix=(-DPREFIX)
        for f in "$ass"/x86/*.asm; do
            [ "$(basename "$f")" = x86inc.asm ] && continue
            nasm -f $format -Dprivate_prefix=ass -DPIC=1 -DARCH_X86_64=1 -DSTACK_ALIGNMENT=16 "${prefix[@]}" \
                -I"$ass/" -I"$ass/x86/" -o "obj/asm-$(basename "$f" .asm).o" "$f"
        done
    else
        local prefix=()
        [ $os = macos ] && prefix=(-DPREFIX)
        for f in "$ass"/aarch64/*.S; do
            [ "$(basename "$f")" = asm.S ] && continue
            compile "asm-$(basename "$f" .S)" cc "${prefix[@]}" -I"$dir" -I"$ass" -I"$ass/aarch64" "$f"
        done
    fi

    local headers=win32 names=() link=() prefix=lib suffix=so
    [ $os = linux ] && headers=linux && names=(-Wl,-soname,libcrystal_ass.so) && link=(-lm -lpthread)
    [ $os = macos ] && headers=darwin && suffix=dylib && names=(-install_name @rpath/libcrystal_ass.dylib)
    [ $os = windows ] && prefix= suffix=dll && link=(-lgdi32 -lole32 -luuid)
    compile shim cc -DFRIBIDI_LIB_STATIC -I"$ass" -I"$HERE/../../include/jni" -I"$HERE/../../include/jni/$headers" \
        -Wall -Wno-unused-parameter "$HERE/shim/crystal_ass.c"
    # One at a time: a bare wait drops a failed compile's status
    for f in "${pids[@]}"; do wait "$f"; done

    local library=${prefix}crystal_ass.$suffix
    "$ZIG" c++ -target $target -shared -s -Wl,--gc-sections "${names[@]}" -o "$library" obj/*.o "${link[@]}"
    mkdir -p "$NATIVES/$platform"
    cp "$library" "$NATIVES/$platform/$library"
    echo "  $library $(( $(stat -c %s "$library") / 1024 )) KB"
    echo "  built in $(( $(date +%s) - start ))s"
}

licenses=$HERE/../src/main/resources/licenses
mkdir -p "$licenses/libass" "$licenses/freetype" "$licenses/harfbuzz" "$licenses/fribidi"
cp "$WORK/libass/COPYING" "$licenses/libass/"
cp "$WORK/freetype/docs/FTL.TXT" "$licenses/freetype/"
cp "$WORK/harfbuzz/COPYING" "$licenses/harfbuzz/"
cp "$WORK/fribidi/COPYING" "$licenses/fribidi/"

[ $# -gt 0 ] || set -- linux-x64 linux-aarch64 windows-x64 macos-x64 macos-aarch64
for platform in "$@"; do build "$platform"; done
