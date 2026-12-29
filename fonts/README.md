# Fonts: FreeType, HarfBuzz, MSDFgen and OTS

Part of [Natives](../README.md), the native code of CrystalGraphics.

Java bindings for everything it takes to get from a font file to text on screen, in one native library. Java 8+.

| What | Does | Java |
|---|---|---|
| [FreeType](https://freetype.org/) | loads fonts and rasterises glyphs | `com.crystalgraphics.freetype` |
| [HarfBuzz](https://harfbuzz.github.io/) | shapes text: which glyphs, and where each goes | `com.crystalgraphics.harfbuzz`; `com.crystalgraphics.text` joins it to FreeType |
| [MSDFgen](https://github.com/Chlumsky/msdfgen) | makes distance-field glyphs that stay sharp at any size | `com.crystalgraphics.msdfgen` |
| [OTS](https://github.com/khaledhosny/ots) | checks a font from a stranger and rewrites it, before FreeType reads it | `com.crystalgraphics.ots` |

OTS reads WOFF and WOFF2 web fonts too. It unpacks them with [woff2](https://github.com/google/woff2),
[Brotli](https://github.com/google/brotli) and [zlib](https://zlib.net/), which are built into the library for OTS
alone: none of the three has a Java API.

## Supported Platforms

Windows x64, Linux x64 and aarch64, macOS x64 and aarch64.

## Quick Start — FreeType + HarfBuzz

```java
FreeTypeLibrary ft = FreeTypeLibrary.create();
FTFace face = ft.newFace("/path/to/font.ttf", 0);
face.setPixelSizes(0, 24);

// Create HarfBuzz font from FreeType face
HBFont hbFont = FreeTypeHarfBuzzIntegration.createHBFontFromFTFace(face);

// Shape text
HBBuffer buffer = HBBuffer.create();
buffer.addUTF8("Hello, World!");
buffer.guessSegmentProperties();
HBShape.shape(hbFont, buffer);

// Get results
HBGlyphInfo[] infos = buffer.getGlyphInfos();
HBGlyphPosition[] positions = buffer.getGlyphPositions();

// Render each glyph
for (int i = 0; i < infos.length; i++) {
    face.loadGlyph(infos[i].getCodepoint(), FTLoadFlags.FT_LOAD_RENDER);
    FTBitmap bitmap = face.getGlyphBitmap();
    // ... upload bitmap to GL texture at positioned offset ...
}

// Cleanup (order matters: HB before FT)
buffer.destroy();
hbFont.destroy();
face.destroy();
ft.destroy();
```

## Quick Start — MSDFgen

```java
import com.crystalgraphics.msdfgen.*;

// Create a simple square shape
MSDFShape shape = MSDFShape.create();
MSDFContour contour = shape.addContour();

MSDFSegment top = MSDFSegment.createLinear();
top.setPoint(0, 0, 1);
top.setPoint(1, 1, 1);
contour.addEdge(top);

// ... add more segments ...

// Prepare shape
shape.normalize();
shape.edgeColoringSimple(3.0);

// Generate MSDF
MSDFBitmap bitmap = MSDFBitmap.allocMsdf(32, 32);
MSDFTransform transform = MSDFTransform.autoFrame(shape, 32, 32, 4.0);
MSDFGenerator.generateMsdf(bitmap, shape, transform);

// Get pixel data
float[] pixels = bitmap.getPixelData(); // 32 * 32 * 3 floats

// Clean up native memory
bitmap.free();
shape.free();
```

## Quick Start — OTS

Run any font you didn't ship through it first: a download, or one a server sent.

```java
byte[] safe = OTSSanitizer.sanitize(downloaded, 128 << 20);   // TTF, OTF, TTC, WOFF or WOFF2 in; TTF, OTF or TTC out
```

It throws `IllegalArgumentException`, saying why, for a font it refuses or one over the size cap. Tables it cannot
check are dropped, Graphite and AAT shaping (`morx`) among them.

## Native Library Loading

One library holds all of it, `freetype_msdfgen_harfbuzz_jni`, loaded the first time it's needed: from the jar, then
`java.library.path`, or from a file handed to `NativeLoader.useFile`. See [Using a library](../README.md#using-a-library).

## Building from Source

[Building](../README.md#building) covers every module; [`AGENTS.md`](AGENTS.md) has this one's pinned sources, targets
and troubleshooting.

## API Reference

### FreeType + HarfBuzz
- [FreeType API](docs/FREETYPE_API.md)
- [HarfBuzz API](docs/HARFBUZZ_API.md)
- [Text Rendering Guide](docs/TEXT_RENDERING_GUIDE.md)
- [macOS Compatibility](docs/MACOS_COMPATIBILITY.md)

### MSDFgen
- [MSDFgen FreeType Integration](docs/MSDFGEN_FREETYPE_INTEGRATION.md)
- [MSDFgen Integration Guide](docs/MSDFGEN_INTEGRATION_GUIDE.md)

### MSDFgen API Design
- `MSDFShape` / `MSDFContour` / `MSDFSegment` - vector shape construction (mirrors msdfgen C++ API)
- `MSDFBitmap` - pixel data container (SDF/PSDF/MSDF/MTSDF types)
- `MSDFGenerator` - SDF generation entry points
- `MSDFTransform` - projection + distance range configuration
- All native objects must be explicitly `free()`'d

## What is built in

All statically linked, so there is nothing else to install:

| Library | Version | Used by |
|---|---|---|
| FreeType | 2.13.2 | |
| HarfBuzz | 8.3.0 | |
| MSDFgen | 1.13 | |
| OTS | 9.2.0 | |
| woff2 | `4edca8e` | OTS |
| Brotli (decoder) | 1.1.0 | woff2 |
| zlib | 1.3.1 | OTS |

## License

This module is MIT. What is compiled into the library keeps its own licence:

- **FreeType**: FTL or GPL-2.0
- **HarfBuzz**: "Old MIT"
- **MSDFgen**: MIT
- **OTS**: BSD-3-Clause
- **woff2**: MIT
- **Brotli**: MIT
- **zlib**: the zlib licence

Two upstream files are replaced at build time, from `native/freetype-msdfgen-harfbuzz-jni/overrides/`:
FreeType's `src/base/ftsystem.c` (a Windows file stream) and msdfgen's `ext/import-font.cpp`
(face-index and no-copy loaders). Each carries its upstream licence header.
