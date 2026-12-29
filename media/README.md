# Media: pictures, and later video and sound

Part of [Natives](../README.md), the native code of CrystalGraphics. Written and maintained by the CG team.

Decodes AVIF and JPEG XL, still and animated. Plain Java 8.

```java
try (AvifDecoder avif = AvifDecoder.open(bytes, 4, 16384 * 16384, 10_000)) {
    ByteBuffer rgba = ByteBuffer.allocateDirect(avif.width() * avif.height() * 4);
    for (int frame = 0; frame < avif.frames(); frame++) {
        avif.decode(frame, rgba);              // rows top first, straight alpha
        show(rgba, avif.durationMs(frame));
    }
}
```

```java
try (JxlDecoder jxl = JxlDecoder.open(bytes, 4, 16384 * 16384, 10_000, 1L << 30)) {
    ByteBuffer rgba = ByteBuffer.allocateDirect(jxl.width() * jxl.height() * 4);
    for (int frame = 0; frame < jxl.frames(); frame++) {
        jxl.decode(frame, rgba);
        show(rgba, jxl.durationMs(frame));
    }
}
```

## Libraries

| Library | What is in it | Needs |
|---|---|---|
| `crystal_dav1d` | dav1d, the AV1 decoder | |
| `crystal_avif` | libavif, libyuv and the JNI calls | `crystal_dav1d` |
| `crystal_jxl` | libjxl's decoder, highway, Brotli and the JNI calls | |

They are separate so that another codec shares the one decoder, and an application fetches only what it uses. A jar
that doesn't carry them hands over both files first:

```java
Dav1d.LIBRARY.useFile(dav1dFile);
AvifDecoder.LIBRARY.useFile(avifFile);
AvifDecoder.load();                            // dav1d, then avif
```

Building the x86 assembly needs NASM: downloaded on Windows, `apt install nasm` or `brew install nasm` elsewhere.
`native/config/` holds dav1d's per-platform configuration and the headers libjxl's build would generate.
