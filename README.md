# Natives

**The native code of CrystalGraphics**, and the Java that binds it: text shaping and glyph generation; the operating
system's clipboard, drag-and-drop, file dialog and file icons; and decoders for pictures, video, sound and subtitles.
Everything is built for five platforms from any one machine.

Written and maintained by the CG team. CrystalGraphics takes this repository as its `natives` submodule; each module
is also a plain Java library that runs on Java 8 and up, inside Minecraft or anywhere else.

## Modules

| Module | What it does | Native library |
|---|---|---|
| [`fonts/`](fonts/README.md) | Loads fonts (FreeType), shapes text (HarfBuzz), generates distance-field glyphs (MSDFgen), and checks fonts from strangers before FreeType sees them (OTS, with WOFF and WOFF2) | `freetype_msdfgen_harfbuzz_jni` |
| [`desktop/`](desktop/README.md) | The clipboard by format (text, HTML, pictures, SVG, files), drags to and from other programs, the system's open dialog and its file icons | `crystal_desktop` |
| [`media/`](media/README.md) | Decodes pictures (AVIF, JPEG XL), video and sound (FFmpeg) and ASS subtitles (libass) | `crystal_dav1d`, `crystal_avif`, `crystal_jxl`, `crystal_ffmpeg` and FFmpeg's four, `crystal_ass` |
| [`loader/`](loader/README.md) | Java only: finds a native library, unpacks it and loads it once | none |

The Gradle project of the fonts module is `:freetype-msdfgen-harfbuzz-bindings`, the name its artifact is known by.

## Platforms

| | x64 | aarch64 |
|---|---|---|
| Windows | ✅ | |
| Linux (glibc) | ✅ | ✅ |
| macOS | ✅ | ✅ |

All of these are built, and CI tests each. What each library does on each system is in its module's README: some
parts of `desktop` are not written for macOS, and GPU video decoding is Windows only.

## Sizes

What the libraries take inside a jar (deflated), in MB, measured from the committed binaries:

| | Windows x64 | Linux x64 | Linux aarch64 | macOS x64 | macOS aarch64 | All five |
|---|---|---|---|---|---|---|
| FFmpeg, its four and `crystal_ffmpeg` | 2.60 | 2.10 | 1.83 | 2.18 | 1.88 | 10.6 |
| `freetype_msdfgen_harfbuzz_jni` | 1.34 | 1.40 | 1.32 | 1.47 | 1.44 | 7.0 |
| `crystal_ass` | 0.82 | 0.86 | 0.80 | 0.86 | 0.83 | 4.2 |
| `crystal_jxl` | 0.79 | 0.71 | 0.58 | 0.63 | 0.53 | 3.2 |
| `crystal_dav1d` | 0.85 | 0.75 | 0.35 | 0.86 | 0.37 | 3.2 |
| `crystal_desktop` | 0.20 | 0.17 | 0.16 | 0.22 | 0.21 | 1.0 |
| `crystal_avif` | 0.37 | 0.12 | 0.10 | 0.11 | 0.10 | 0.8 |
| **Total** | **7.0** | **6.1** | **5.1** | **6.3** | **5.4** | **29.9** |

Unpacked they come to 12 to 17 MB a platform, 75 MB in all. Update the table when a library is rebuilt.

## Using a library

Each binding loads its own library the first time it's needed, so there's nothing to set up. A library is looked for:

1. in the jar, under `natives/<platform>/`, from where it's unpacked into the temp folder,
2. on `java.library.path`.

A jar that doesn't carry a library hands the loader a file first, as `NativeLoader.useFile(downloaded)` does for the
text library. `-Dcrystal.desktop=false` turns the desktop library off.

A module of your own loads the same way:

```java
private static final NativeLibrary LIBRARY =
        new NativeLibrary("mylibrary", MyBindings.class);

LIBRARY.ensureLoaded();   // before the first native call
```

## Building

You need a JDK 17 or newer to run Gradle. You don't need a C or C++ toolchain: the build downloads Zig into
`build/zig` and cross-compiles with it, and fetches each library's sources at a pinned version.

```bash
./gradlew build            # every module, and its tests on this system
./gradlew buildNatives     # every library Gradle builds, for all five platforms

# one library, one platform
./gradlew :desktop:buildNatives -PnativeBuild.targets=x86_64-windows
```

The targets are `x86_64-windows`, `x86_64-linux-gnu`, `aarch64-linux-gnu`, `x86_64-macos` and `aarch64-macos`.

- The built binaries are committed under each module's `src/main/resources/natives/`, so **building Java needs no
  native build**. Commit the binaries with the source change that made them.
- What a library is compiled from is listed in its module's `gradle.properties`; `native-build.gradle.kts` is the one
  build they share.
- FFmpeg and libass are the exception: [`media`](media/README.md#building) builds each with a script, on Linux or WSL.
- A push runs [the workflow](.github/workflows/natives.yml): it builds what Gradle builds, then loads and tests every
  library on Windows, Linux and macOS, on both processor types where there are two.

## Releases

Each library is released on its own, tagged `<module>-v<version>`, so a change to one never makes players download the
other again. `v1.0.0` is the text library's, from before there were modules.

CrystalGraphics' jar doesn't carry the text library: a client downloads the one for its platform from the release, and
checks its digest. **A release is never edited**; a rebuilt library is a new release. The desktop and media libraries
have no release yet, so their binaries ship in the jar.

## Licence

This repository is MIT. What is compiled into the libraries keeps its own licence:

- **FreeType**: FTL or GPL-2.0
- **HarfBuzz**: "Old MIT"
- **MSDFgen**: MIT
- **OTS**: BSD-3-Clause
- **woff2**: MIT
- **Brotli**: MIT
- **zlib**: the zlib licence
- **dav1d**, **libavif**: BSD-2-Clause
- **libyuv**, **libjxl**, **highway**: BSD-3-Clause
- **libass**: ISC
- **FFmpeg**: LGPL 2.1 or later, in shared libraries of its own, replaceable
- **FriBidi**: LGPL 2.1 or later, inside `crystal_ass`, which is rebuildable and replaceable

`desktop` follows **Chromium** (BSD-3-Clause) in the formats it offers.

An application that ships these libraries ships their notices with them.
