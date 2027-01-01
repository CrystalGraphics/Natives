package com.crystalgraphics.media.ffmpeg;

import org.junit.Test;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

/** The files are ffmpeg's test pattern at 96x64, five frames at 10 a second, and a 440 Hz tone, half a second each. */
public class FfmpegTest {

    private static final int RATE = 48_000;

    @Test
    public void everyContainerAndCodecDecodes() throws IOException {
        plays("h264-aac.mp4", "h264", "aac");
        plays("h264-aac.ts", "h264", "aac");
        plays("h264-mp3.mov", "h264", "mp3");
        plays("aac.m4a", null, "aac");
        plays("vp8-vorbis.webm", "vp8", "vorbis");
        plays("vp9-opus.webm", "vp9", "opus");
        plays("av1-opus.mkv", "av1", "opus");
        plays("h264-flac.mkv", "h264", "flac");
        plays("opus.ogg", null, "opus");
        plays("vorbis.ogg", null, "vorbis");
        plays("mp3.mp3", null, "mp3");
        plays("flac.flac", null, "flac");
        plays("pcm16.wav", null, "pcm_s16le");
        plays("pcmf32.wav", null, "pcm_f32le");
        plays("ac3.mp4", null, "ac3");
        plays("eac3.mkv", null, "eac3");
    }

    /** On the GPU where there is a decoder, in software where not: the same frames either way. */
    @Test
    public void hardwareDecodesAsSoftwareDoes() throws IOException {
        for (String name : new String[] {"h264-aac.mp4", "vp9-opus.webm", "vp9-256.webm", "av1-256.webm"}) {
            double[] software = luma(name, false), hardware = luma(name, true);
            assertEquals(name + " frames", software[0], hardware[0], 0);
            assertEquals(name + " brightness", software[1], hardware[1], 2);
        }
    }

    /**
     * The OS's H.265 or nothing: a machine without it refuses at open. {@code CRYSTAL_H265_REQUIRED=1} fails such a
     * refusal, for a machine known to decode it.
     */
    @Test
    public void h265DecodesByTheOsOnly() throws IOException {
        for (String name : new String[] {"hevc.mp4", "hevc10.mp4"}) {
            try (FfDemuxer file = open(name)) {
                FfStream video = stream(file, FfStream.Type.VIDEO);
                assertTrue(video.decodable());
                try {
                    FfDecoder.video(file, video, 2, 4096 * 4096, false).close();
                } catch (IOException refused) {
                    if ("1".equals(System.getenv("CRYSTAL_H265_REQUIRED"))) throw refused;
                    System.out.println(name + ": no H.265 here, so it does not play: " + refused.getMessage());
                    continue;
                }
            }
            double[] got = luma(name, true);
            assertEquals(name + " frames", 10, got[0], 0);
            // FFmpeg's own decoder's figure for the 8-bit clip; 10 bits are two bytes a sample, which this does not read
            if (name.equals("hevc.mp4")) assertEquals(120.1, got[1], 2);
        }
    }

    /** How many frames, and their mean luma. */
    private double[] luma(String name, boolean hardware) throws IOException {
        try (FfDemuxer file = open(name);
             FfDecoder video = FfDecoder.video(file, stream(file, FfStream.Type.VIDEO), 2, 4096 * 4096, hardware);
             FfPacket packet = new FfPacket();
             FfFrame frame = new FfFrame()) {
            int track = stream(file, FfStream.Type.VIDEO).index(), frames = 0;
            double sum = 0;
            boolean ending = false, gpu = false;
            while (!video.drained()) {
                if (video.receive(frame)) {
                    ByteBuffer pixels = ByteBuffer.allocateDirect(frame.bytes());
                    frame.copy(pixels);
                    long total = 0;
                    for (int i = 0; i < frame.width() * frame.height(); i++) total += pixels.get(i) & 0xFF;
                    sum += total / (double) (frame.width() * frame.height());
                    frames++;
                    gpu |= video.hardware();
                } else if (ending) {
                    if (!video.drained()) break;
                } else if (!file.read(packet)) {
                    video.send(null);
                    ending = true;
                } else if (packet.stream() == track) {
                    while (!video.send(packet)) assertTrue(video.receive(frame));
                }
            }
            if (hardware) System.out.println(name + " decoded " + (gpu ? "on the GPU" : "in software"));
            return new double[] {frames, sum / frames};
        }
    }

    @Test
    public void tenBitsAndPlaneSizesAreReported() throws IOException {
        try (FfDemuxer file = open("av1-opus.mkv");
             FfDecoder video = FfDecoder.video(file, stream(file, FfStream.Type.VIDEO), 1, 4096 * 4096);
             FfPacket packet = new FfPacket();
             FfFrame frame = new FfFrame()) {
            while (file.read(packet)) {
                if (packet.stream() != stream(file, FfStream.Type.VIDEO).index()) continue;
                video.send(packet);
                if (video.receive(frame)) break;
            }
            if (frame.planes() == 0) {
                video.send(null);
                assertTrue(video.receive(frame));
            }
            assertEquals("yuv420p10le", frame.pixelFormat());
            assertEquals(10, frame.bitDepth());
            assertEquals(3, frame.planes());
            assertEquals(48, frame.planeWidth(1));
            assertEquals(96 * 64 * 2 * 3 / 2, frame.bytes());
            ByteBuffer pixels = ByteBuffer.allocateDirect(frame.bytes());
            frame.copy(pixels);
        }
    }

    @Test
    public void seekingGoesBackToAKeyframe() throws IOException {
        try (FfDemuxer file = open("h264-aac.mp4"); FfPacket packet = new FfPacket()) {
            FfStream video = stream(file, FfStream.Type.VIDEO);
            while (file.read(packet)) {
            }
            // Keyframes every five frames: before 0.4 s there is only the first
            file.seek(400_000);
            do assertTrue(file.read(packet)); while (packet.stream() != video.index());
            assertTrue(packet.isKey());
            assertEquals(0, packet.pts());
        }
    }

    @Test
    public void subtitlesComeAsTimedText() throws IOException {
        for (String name : new String[] {"cue.srt", "cue.vtt", "subs.mkv"}) {
            try (FfDemuxer file = open(name); FfPacket packet = new FfPacket()) {
                FfStream subs = stream(file, FfStream.Type.SUBTITLE);
                List<String> cues = new ArrayList<>();
                while (file.read(packet)) {
                    if (packet.stream() != subs.index()) continue;
                    byte[] text = new byte[packet.size()];
                    packet.data(text);
                    cues.add(new String(text, StandardCharsets.UTF_8).trim());
                    assertEquals(name, cues.size() == 1 ? 100_000 : 300_000, packet.pts());
                }
                assertEquals(name, 2, cues.size());
                assertEquals(name, "First line", cues.get(0));
            }
        }
    }

    @Test
    public void anAssTracksHeaderAndAttachedFontsAreRead() throws IOException {
        try (FfDemuxer file = open("ass.mkv")) {
            FfStream words = stream(file, FfStream.Type.SUBTITLE), font = stream(file, FfStream.Type.ATTACHMENT);
            assertEquals("ass", words.codec());
            assertTrue(new String(file.codecData(words.index()), StandardCharsets.UTF_8).contains("[V4+ Styles]"));
            assertEquals("Fake.ttf", file.tag(font.index(), "filename"));
            assertEquals("not really a font", new String(file.codecData(font.index()), StandardCharsets.UTF_8));
        }
    }

    @Test
    public void tagsAndLanguagesAreRead() throws IOException {
        try (FfDemuxer file = open("mp3.mp3")) {
            assertEquals("Sine", file.tag("title"));
            assertEquals("", file.tag("artist"));
        }
        try (FfDemuxer file = open("subs.mkv")) {
            assertEquals("eng", stream(file, FfStream.Type.SUBTITLE).language());
        }
    }

    @Test
    public void junkAndAFailingSourceAreRefused() throws IOException {
        byte[] junk = new byte[4096];
        for (int i = 0; i < junk.length; i++) junk[i] = (byte) (i * 31);
        try {
            FfDemuxer.open(input(junk));
            fail("Junk opened");
        } catch (IOException expected) {
        }
        final IOException broken = new IOException("the source broke");
        try {
            FfDemuxer.open(new FfInput() {
                public int read(long position, ByteBuffer into) throws IOException {
                    throw broken;
                }

                public long length() {
                    return -1;
                }

                public boolean seekable() {
                    return false;
                }
            });
            fail("A broken source opened");
        } catch (IOException e) {
            assertEquals(broken, e);
        }
    }

    private static void plays(String name, String videoCodec, String audioCodec) throws IOException {
        try (FfDemuxer file = open(name);
             FfPacket packet = new FfPacket();
             FfFrame frame = new FfFrame()) {
            FfStream video = videoCodec == null ? null : stream(file, FfStream.Type.VIDEO);
            FfStream audio = stream(file, FfStream.Type.AUDIO);
            assertEquals(name, audioCodec, audio.codec());
            assertTrue(name, audio.decodable());
            if (video != null) {
                assertEquals(name, videoCodec, video.codec());
                assertEquals(name, 96, video.width());
            }
            ByteBuffer pcm = ByteBuffer.allocateDirect(8192 * 8).order(ByteOrder.nativeOrder());
            int pictures = 0;
            long samples = 0;
            double energy = 0;
            try (FfDecoder sound = FfDecoder.audio(file, audio, RATE, 2);
                 FfDecoder picture = video == null ? null : FfDecoder.video(file, video, 2, 4096 * 4096)) {
                boolean more = true;
                while (more) {
                    more = file.read(packet);
                    FfDecoder[] to = more
                            ? new FfDecoder[] {packet.stream() == audio.index() ? sound : picture}
                            : new FfDecoder[] {sound, picture};
                    for (FfDecoder decoder : to) {
                        if (decoder == null) continue;
                        boolean sent = false;
                        while (!sent) {
                            sent = decoder.send(more ? packet : null);
                            while (decoder.receive(frame)) {
                                if (decoder == picture) {
                                    assertEquals(name, 3, frame.planes());
                                    pictures++;
                                    continue;
                                }
                                int n = decoder.samples(frame, pcm);
                                for (int i = 0; i < n * 2; i++) energy += pcm.getFloat(i * 4) * pcm.getFloat(i * 4);
                                samples += n;
                            }
                        }
                    }
                }
                assertTrue(name, sound.drained());
                samples += sound.samples(null, pcm);
            }
            assertEquals(name, video == null ? 0 : 5, pictures);
            // Half a second, give or take an encoder's padding
            assertEquals(name, RATE / 2, samples, 3000);
            assertTrue(name + " is silent", energy / samples > 0.001);
        }
    }

    private static FfStream stream(FfDemuxer file, FfStream.Type type) {
        FfStream found = null;
        for (FfStream stream : file.streams()) if (stream.type() == type && found == null) found = stream;
        assertNotNull(type + " missing", found);
        assertFalse(found.isAttachedPicture());
        return found;
    }

    private static FfDemuxer open(String name) throws IOException {
        try (InputStream in = FfmpegTest.class.getResourceAsStream("/ffmpeg/" + name)) {
            assertNotNull(name, in);
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[8192];
            for (int n = in.read(buffer); n != -1; n = in.read(buffer)) out.write(buffer, 0, n);
            return FfDemuxer.open(input(out.toByteArray()));
        }
    }

    private static FfInput input(final byte[] bytes) {
        return new FfInput() {
            public int read(long position, ByteBuffer into) {
                if (position >= bytes.length) return -1;
                int n = (int) Math.min(into.remaining(), bytes.length - position);
                into.put(bytes, (int) position, n);
                return n;
            }

            public long length() {
                return bytes.length;
            }

            public boolean seekable() {
                return true;
            }
        };
    }
}
