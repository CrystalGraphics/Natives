# Media: pictures, video, sound and subtitles

Part of [Natives](../README.md), the native code of CrystalGraphics. Written and maintained by the CG team.

Reads AVIF and JPEG XL pictures, video and sound files (FFmpeg), and draws ASS subtitles (libass). Plain Java 8, on
five platforms.

This module decodes. Playing a file on screen, with sound, seeking and controls, is CrystalGraphics'
`com.crystalgraphics.media` and CrystalGUI's `<video>` and `<audio>`.

## What it reads

| | |
|---|---|
| Pictures | AVIF and JPEG XL, still and animated |
| Containers | MP4 and MOV, Matroska and WebM, MPEG-TS, Ogg, MP3, WAV, FLAC |
| Video | H.264, VP8, VP9, AV1; H.265 by the OS or the GPU only |
| Sound | AAC, MP3, Opus, Vorbis, FLAC, AC-3, E-AC-3, PCM, A-law, µ-law |
| Subtitles | WebVTT and SubRip by FFmpeg; ASS and SSA by libass |

H.265 decodes through D3D11VA on Windows, VA-API on Linux and VideoToolbox on macOS, and not at all where that cannot:
opening it throws. On Windows, H.264, VP9 and AV1 can decode on the GPU too. Everything else decodes on the CPU.

On Windows a GPU-decoded picture can also stay on the card (`FfSurface`): `shim/d3d_share.c` splits it into its planes
in Direct3D and shares them with OpenGL through `WGL_NV_DX_interop2`.

```java
FfSurface.sharing(true);                 // before opening the decoder, and only where OpenGL draws
decoder.keepOnGpu(true);
FfSurface surface = new FfSurface();
if (frame.onGpu() && surface.take(decoder)) surface.copy(lumaTexture, chromaTexture);   // on the GL thread
```

libva is loaded at run time (`shim/va_load.c`), so Linux needs it only to play H.265. The macOS libraries are built on
a Mac; the rest on Linux.

## Libraries

| Library | What is in it | Needs |
|---|---|---|
| `crystal_dav1d` | dav1d, the AV1 decoder | |
| `crystal_avif` | libavif, libyuv and the JNI calls | `crystal_dav1d` |
| `crystal_jxl` | libjxl's decoder, highway, Brotli and the JNI calls | |
| `avutil_crystal`, `swresample_crystal`, `avcodec_crystal`, `avformat_crystal` | FFmpeg n9.1: only the demuxers and decoders above, no encoders and no network protocols | `crystal_dav1d` |
| `crystal_ffmpeg` | the JNI shim over FFmpeg | the four above |
| `crystal_ass` | libass with FreeType, HarfBuzz and FriBidi inside it, and the JNI calls | |

A library loads the first time it is needed. They are separate so that codecs share one decoder, and an application
fetches only what it uses. A jar that doesn't carry one hands the file over first:

```java
Dav1d.LIBRARY.useFile(dav1dFile);
AvifDecoder.LIBRARY.useFile(avifFile);
AvifDecoder.load();                            // dav1d, then avif
```

## Pictures

```java
try (AvifDecoder avif = AvifDecoder.open(bytes, 4, 16384 * 16384, 10_000)) {
    ByteBuffer rgba = ByteBuffer.allocateDirect(avif.width() * avif.height() * 4);
    for (int frame = 0; frame < avif.frames(); frame++) {
        avif.decode(frame, rgba);              // rows top first, straight alpha
        show(rgba, avif.durationMs(frame));
    }
}
```

`JxlDecoder` is used the same way, with one more limit: the memory it may take.

```java
JxlDecoder.open(bytes, 4, 16384 * 16384, 10_000, 1L << 30);
```

## Video and sound

FFmpeg opens no file or address itself: an `FfInput` hands it bytes.

```java
try (FfDemuxer file = FfDemuxer.open(input);
     FfDecoder video = FfDecoder.video(file, track, 4, 4096 * 4096, true);   // true: the GPU where it can
     FfPacket packet = new FfPacket();
     FfFrame frame = new FfFrame()) {
    while (file.read(packet)) {
        if (packet.stream() != track.index()) continue;
        while (!video.send(packet)) drain(video, frame);                     // full: take frames, send again
        drain(video, frame);
    }
    // At the end, send null and receive until video.drained()
}

void drain(FfDecoder video, FfFrame frame) throws IOException {
    while (video.receive(frame)) frame.copy(pixels);                         // planes in turn, rows tight
}
```

`track` is one of `file.streams()`. Sound is the same with `FfDecoder.audio(file, track, 48_000, 2)` and
`sound.samples(frame, pcm)`.

## Subtitles

```java
try (AssRenderer ass = new AssRenderer("IBM Plex Sans")) {
    ass.addFont("IBMPlexSans.ttf", fontBytes);      // add fonts before the first render
    ass.script(Files.readAllBytes(assFile));        // or header() and event() from a container's track
    ass.videoSize(1280, 720);                       // the video's own, however large it is drawn
    int[] boxes = new int[AssRenderer.BOXES];       // the count, then x, y, width, height of each
    long changed = ass.render(millis, 2560, 1440, boxes, rgba);
}
```

`render` draws at any size, so subtitles stay sharp on an enlarged video. `rgba` is premultiplied and holds up to four
rectangles that do not overlap, one after another. The system's own fonts are used on Windows; elsewhere only the
fonts you add.

## Tests

CI loads and runs every library on Windows x64, Linux x64 and aarch64, and macOS x64 and aarch64. Its machines have
no GPU to decode on, so hardware decoding is only checked on a developer's Windows machine.

## Building

`crystal_dav1d`, `crystal_avif` and `crystal_jxl` are built by Gradle (`./gradlew :media:buildNatives`). FFmpeg and
libass have scripts of their own, run on Linux or WSL with the pinned Zig and pinned sources:

```bash
media/ffmpeg/build.sh              # every platform, or name some: windows-x64 linux-x64 ...
media/ass/build.sh
```

The x86 assembly needs NASM: downloaded on Windows, `apt install nasm` or `brew install nasm` elsewhere.
`native/config/` holds dav1d's per-platform configuration and the headers libjxl's build would generate. The test
fixtures are `ffmpeg`'s own test pattern and tone.

## Licences

The notices for everything compiled in ship with CrystalGraphics. Two are copyleft:

- **FFmpeg** (LGPL 2.1 or later) stays in libraries of its own. Replace one with yours through
  `Ffmpeg.AVCODEC.useFile(file)` and the like.
- **FriBidi** (LGPL 2.1 or later) is inside `crystal_ass`. Rebuild it with `ass/build.sh` and hand yours over with
  `AssRenderer.LIBRARY.useFile(file)`.

Each script is the whole configuration, and its pinned commits are the source.
