# FreeType + MSDFgen + HarfBuzz Java Bindings

Part of [Natives](../README.md), the native code of CrystalGraphics.

JNI bindings for [FreeType](https://freetype.org/), [MSDFgen](https://github.com/Chlumsky/msdfgen), and [HarfBuzz](https://harfbuzz.github.io/) — designed for LWJGL 2.9.3 and Java 8 compatibility.

This is a unified native bindings library that provides:
- **FreeType**: Font loading, glyph rasterization, bitmap rendering
- **MSDFgen**: Multi-Channel Signed Distance Field generation for GPU text rendering
- **HarfBuzz**: OpenType text shaping with full Unicode support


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

## Native Library Loading

One library holds all of it, `freetype_msdfgen_harfbuzz_jni`, loaded the first time it's needed: from
`-Dfreetype.harfbuzz.native.path=<folder>`, then the jar, then `java.library.path`. See
[Using a library](../README.md#using-a-library).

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

## Dependencies

- **FreeType** 2.13.2 (statically linked)
- **HarfBuzz** 8.3.0 (statically linked)
- **MSDFgen** v1.13 (statically linked)
- **OTS** 9.2.0, with **woff2**, **Brotli** 1.1.0 (decoder) and **zlib** 1.3.1 (statically linked): `OTSSanitizer`
- **Java** 8+
- No LWJGL 3.x dependency

## Version Compatibility

| This Library | FreeType | HarfBuzz | MSDFgen | Java | LWJGL 2.x |
|--------------|----------|----------|---------|------|-----------|
| 1.0.0        | 2.13.2   | 8.3.0    | v1.13   | 8+   | 2.9.3+    |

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
