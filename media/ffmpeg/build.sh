#!/usr/bin/env bash
# Builds FFmpeg for the media module's five platforms: Linux and Windows with Zig on Linux, macOS with Apple's clang on a
# Mac, whose VideoToolbox headers Zig has none of.
#
#   ./build.sh                    every platform this machine builds
#   ./build.sh linux-x64 ...      some: linux-x64 linux-aarch64 windows-x64 macos-x64 macos-aarch64
#
# Needs git, make, curl, gcc, nasm and python3. Sources and objects go to $FFMPEG_WORK (~/.cache/crystal-ffmpeg);
# the libraries to ../src/main/resources/natives/<platform>/. LGPL: nothing here may turn on --enable-gpl or nonfree.
set -euo pipefail

FFMPEG_TAG=n9.1
FFMPEG_COMMIT=74e4393595cf2b5857f0da925c4e0dd74ea306e5
DAV1D_TAG=1.6.0
ZIG_VERSION=0.13.0
ZIG_SHA256=d45312e61ebcc48032b77bc4cf7fd6915c11fa16e4aad116b66c9468211230ea

HERE=$(cd "$(dirname "$0")" && pwd)
NATIVES=$HERE/../src/main/resources/natives
WORK=${FFMPEG_WORK:-$HOME/.cache/crystal-ffmpeg}
JOBS=${JOBS:-2}
mkdir -p "$WORK"

HOST=$(uname)
ZIG=$WORK/zig-linux-x86_64-$ZIG_VERSION/zig
if [ $HOST != Darwin ] && [ ! -x "$ZIG" ]; then
    curl -fsSL -o "$WORK/zig.tar.xz" "https://ziglang.org/download/$ZIG_VERSION/zig-linux-x86_64-$ZIG_VERSION.tar.xz"
    echo "$ZIG_SHA256  $WORK/zig.tar.xz" | sha256sum -c -
    tar -xJf "$WORK/zig.tar.xz" -C "$WORK"
fi

[ -d "$WORK/FFmpeg" ] || git clone -q --depth 1 --branch $FFMPEG_TAG https://git.ffmpeg.org/ffmpeg.git "$WORK/FFmpeg"
[ "$(git -C "$WORK/FFmpeg" rev-parse HEAD)" = "$FFMPEG_COMMIT" ] || { echo "FFmpeg is not $FFMPEG_TAG" >&2; exit 1; }
[ -d "$WORK/dav1d" ] || git clone -q --depth 1 --branch $DAV1D_TAG https://code.videolan.org/videolan/dav1d.git "$WORK/dav1d"

# Only what media-playback plays: no encoders, filters, programs, devices or protocols
LIBVA_TAG=2.14.0   # old on purpose: newer headers make FFmpeg call what an older distribution's libva lacks
[ $HOST = Darwin ] || [ -d "$WORK/libva-$LIBVA_TAG" ] \
    || git clone -q --depth 1 --branch $LIBVA_TAG https://github.com/intel/libva.git "$WORK/libva-$LIBVA_TAG"

DECODERS=h264,vp8,vp9,libdav1d,aac,aac_latm,mp3float,opus,vorbis,flac,webvtt,subrip,ac3,eac3
DECODERS+=,pcm_s16le,pcm_s16be,pcm_s24le,pcm_s24be,pcm_s32le,pcm_s32be,pcm_f32le,pcm_f64le,pcm_u8,pcm_alaw,pcm_mulaw
DEMUXERS=mov,matroska,ogg,mp3,wav,flac,webvtt,srt,mpegts,aac
PARSERS=h264,vp8,vp9,av1,aac,aac_latm,mpegaudio,opus,vorbis,flac,ac3

build() {
    local platform=$1 target arch os
    case $platform in
        linux-x64)     target=x86_64-linux-gnu.2.17  arch=x86_64  os=linux ;;
        linux-aarch64) target=aarch64-linux-gnu.2.17 arch=aarch64 os=linux ;;
        windows-x64)   target=x86_64-windows-gnu     arch=x86_64  os=mingw32 ;;
        macos-x64)     target=x86_64-apple-macos11   arch=x86_64  os=darwin ;;
        macos-aarch64) target=arm64-apple-macos11    arch=aarch64 os=darwin ;;
        *) echo "no platform $platform" >&2; exit 1 ;;
    esac
    echo "== $platform"
    # H.265 is decoded by the OS or not at all. H.264, VP9 and AV1 use the GPU on Windows alone
    local hw decoders=$DECODERS,hevc parsers=$PARSERS,hevc ldflags="-s -Wl,--gc-sections"
    case $os in
        # av1 is FFmpeg's own decoder, which only drives the GPU: libdav1d stays the software one
        mingw32) decoders+=,av1
                 hw=(--enable-d3d11va
                     --enable-hwaccel=h264_d3d11va,h264_d3d11va2,vp9_d3d11va,vp9_d3d11va2,hevc_d3d11va,hevc_d3d11va2,av1_d3d11va,av1_d3d11va2) ;;
        linux) hw=(--enable-vaapi --enable-hwaccel=hevc_vaapi) ;;
        darwin) hw=(--enable-videotoolbox --enable-hwaccel=hevc_videotoolbox) ldflags="-Wl,-dead_strip" ;;
    esac
    [ $os != darwin ] || [ $HOST = Darwin ] || { echo "$platform is built on a Mac" >&2; exit 1; }
    local start dir=$WORK/build/$platform
    start=$(date +%s)
    rm -rf "$dir" && mkdir -p "$dir/bin" && cd "$dir"

    local compile=("$ZIG cc" "$ZIG c++") t
    [ $os = darwin ] && compile=(clang clang++)
    tool() { printf '#!/bin/sh\nexec %s "$@"\n' "$1" > "bin/$2"; chmod +x "bin/$2"; }
    if [ $os = darwin ]; then tool ar ar; tool ranlib ranlib
    else tool "$ZIG ar" ar; tool "$ZIG ranlib" ranlib; tool "$ZIG dlltool" dlltool; fi
    # Zig's linker refuses these flags, which configure or make hand it, and its compiler a library beside -c
    for t in cc:0 cxx:1; do
        cat > "bin/${t%%:*}" <<EOF
#!/bin/sh
compile=
for a; do [ "\$a" = -c ] && compile=1; done
n=\$#
while [ \$n -gt 0 ]; do
  a=\$1; shift; n=\$((n-1))
  case \$a in
    -Wl,--pic-executable*|-Wl,-dynamic,*|*--disable-auto-image-base|*-single_module) ;;
    *.a) [ -n "\$compile" ] || set -- "\$@" "\$a" ;;
    *) set -- "\$@" "\$a" ;;
  esac
done
exec ${compile[${t#*:}]} -target $target "\$@"
EOF
        chmod +x "bin/${t%%:*}"
    done

    # dav1d is the media module's own library, shipped already: FFmpeg links it rather than building another
    local dav1d
    case $os in
        linux) dav1d=$NATIVES/$platform/libcrystal_dav1d.so ;;
        darwin) dav1d=$NATIVES/$platform/libcrystal_dav1d.dylib ;;
        mingw32)
            # An import library for the DLL, from the names its headers declare
            { echo "LIBRARY crystal_dav1d.dll"; echo EXPORTS
              grep -ho 'dav1d_[a-z0-9_]*(' "$WORK"/dav1d/include/dav1d/*.h | tr -d '(' | sort -u; } > dav1d.def
            bin/dlltool -m i386:x86-64 -d dav1d.def -l libcrystal_dav1d.a
            dav1d=$dir/libcrystal_dav1d.a ;;
    esac
    # libva's headers, and in place of the library our loader for it
    local va=$dir/va
    if [ $os = linux ]; then
        mkdir -p $va/va
        cp "$WORK/libva-$LIBVA_TAG"/va/*.h "$WORK/libva-$LIBVA_TAG"/va/drm/va_drm.h $va/va/
        local version=() part
        for part in MAJOR MINOR MICRO; do
            version+=(-e "s/@VA_API_${part}_VERSION@/$(sed -n "s/^m4_define(\[va_api_${part,,}_version\], \[\([0-9]*\)\])/\1/p" "$WORK/libva-$LIBVA_TAG/configure.ac")/g")
        done
        sed "${version[@]}" -e 's/@VA_API_VERSION@/1.14.0/g' "$WORK/libva-$LIBVA_TAG/va/va_version.h.in" > $va/va/va_version.h
        bin/cc -c -O2 -fPIC -o va_load.o "$HERE/shim/va_load.c"
        bin/ar rcs libva_load.a va_load.o
    fi
    cat > bin/pkg-config <<EOF
#!/bin/sh
case " \$* " in
  *libva*) cflags=-I$va libs="$dir/libva_load.a -ldl" version=1.14.0 ;;
  *) cflags=-I$WORK/dav1d/include libs=$dav1d version=$DAV1D_TAG ;;
esac
case " \$* " in
  *" --modversion "*) echo \$version ;;
  *" --cflags "*) echo \$cflags ;;
  *" --libs "*) echo \$libs ;;
esac
exit 0
EOF
    chmod +x bin/pkg-config

    "$WORK/FFmpeg/configure" --prefix="$dir/out" --enable-cross-compile --arch=$arch --target-os=$os \
        --cc="$dir/bin/cc" --cxx="$dir/bin/cxx" --ar="$dir/bin/ar" --ranlib="$dir/bin/ranlib" \
        --pkg-config="$dir/bin/pkg-config" --host-cc=gcc --nm=nm --strip=true --build-suffix=_crystal \
        --extra-cflags="-ffunction-sections -fdata-sections" --extra-ldflags="$ldflags" \
        --enable-shared --disable-static --disable-programs --disable-doc --disable-debug --disable-autodetect \
        --disable-everything --disable-network --disable-avdevice --disable-avfilter --disable-swscale \
        --enable-swresample --enable-protocol= --enable-libdav1d \
        --enable-decoder=$decoders --enable-demuxer=$DEMUXERS --enable-parser=$parsers "${hw[@]}" \
        > configure.out 2>&1 || { tail -30 configure.out; tail -30 ffbuild/config.log; exit 1; }
    grep -E '^(standalone assembly|x86 assembler|NEON enabled|threading|License)' configure.out

    # Zig's glibc has no sys/sysctl.h
    [ $os = linux ] && sed -i.bak 's/^#define HAVE_SYSCTL 1/#define HAVE_SYSCTL 0/' config.h
    if [ $os = darwin ]; then
        # configure learns the underscore from nm, and this one cannot read Mach-O
        sed -i.bak 's/^#define EXTERN_PREFIX ""/#define EXTERN_PREFIX "_"/' config.h
        sed -i.bak 's/^EXTERN_PREFIX=$/EXTERN_PREFIX=_/' ffbuild/config.mak
        # The same underscore, as x86 and as ARM assembly take it
        [ $arch = x86_64 ] && echo '%define PREFIX' >> config.asm
        sed -i.bak 's/^#define EXTERN_ASM $/#define EXTERN_ASM _/' config.h
        sed -i.bak 's/-compatibility_version,$(LIBMAJOR) /-compatibility_version,$(LIBMAJOR).0.0 /' ffbuild/config.mak
        # Each asks for the others by the name its file has here, and finds the one already loaded, as with dav1d
        sed -i.bak 's|$(INSTALL_NAME_DIR)/$(SLIBNAME_WITH_MAJOR)|@rpath/$(SLIBPREF)$(FULLNAME)-$(LIBMAJOR)$(SLIBSUF)|' ffbuild/config.mak
    fi

    nice -n 19 make -j"$JOBS" > make.out 2>&1 || { grep -m15 -iE 'error|undefined' make.out | cut -c1-300; exit 1; }

    # Named as NativeLibrary looks for them; what each calls the others is inside it, so the file's name is free
    local out=$NATIVES/$platform prefix=lib suffix=so
    [ $os = darwin ] && suffix=dylib
    [ $os = mingw32 ] && prefix= suffix=dll
    mkdir -p "$out"
    local lib link=()
    for lib in avutil:61 swresample:7 avcodec:63 avformat:63; do
        local name=${lib%:*} major=${lib#*:} built
        case $os in
            linux) built=lib$name/lib${name}_crystal.so.$major ;;
            darwin) built=lib$name/lib${name}_crystal.$major.dylib ;;
            mingw32) built=lib$name/${name}_crystal-$major.dll ;;
        esac
        cp -L "$built" "$out/$prefix${name}_crystal-$major.$suffix"
        if [ $os = mingw32 ]; then link+=("$dir/lib$name/lib${name}_crystal.dll.a"); else link+=("$dir/$built"); fi
    done

    make -s install-headers > /dev/null
    local headers=win32 names=()
    [ $os = linux ] && headers=linux && names=(-Wl,-soname,libcrystal_ffmpeg.so -I"$va" -ldl)
    [ $os = darwin ] && headers=darwin && names=(-install_name @rpath/libcrystal_ffmpeg.dylib)
    [ $os = mingw32 ] && names=("$HERE/shim/d3d_share.c")
    bin/cc -shared -O2 -s -fvisibility=hidden -fno-sanitize=undefined -Wall -Wno-unused-parameter \
        -I"$dir/out/include" -I"$HERE/../../include/jni" -I"$HERE/../../include/jni/$headers" \
        "${names[@]}" -o "$out/${prefix}crystal_ffmpeg.$suffix" "$HERE/shim/crystal_ffmpeg.c" "${link[@]}"
    rm -f "$out"/*.pdb "$out"/*.lib
    local file
    for file in "$out"/*crystal_ffmpeg* "$out"/*_crystal-*; do
        echo "  ${file##*/} $(( $(wc -c < "$file") / 1024 )) KB"
    done
    echo "  built in $(( $(date +%s) - start ))s"
}

mkdir -p "$HERE/../src/main/resources/licenses/ffmpeg"
cp "$WORK/FFmpeg/COPYING.LGPLv2.1" "$WORK/FFmpeg/LICENSE.md" "$HERE/../src/main/resources/licenses/ffmpeg/"

if [ $# = 0 ]; then
    if [ $HOST = Darwin ]; then set -- macos-x64 macos-aarch64; else set -- linux-x64 linux-aarch64 windows-x64; fi
fi
for platform in "$@"; do build "$platform"; done
