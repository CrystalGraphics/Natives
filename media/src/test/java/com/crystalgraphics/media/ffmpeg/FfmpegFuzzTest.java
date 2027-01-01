package com.crystalgraphics.media.ffmpeg;

import org.junit.Test;

import static org.junit.Assert.assertNotNull;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.Random;

/**
 * Damaged files must fail with an {@link IOException} or play what they can, never crash. {@code FFMPEG_FUZZ} sets
 * the cases per fixture; a crash leaves the file that did it in {@code build/fuzz-last.bin}.
 *
 * <p>H.265 is demuxed but not decoded: only the GPU decodes it, and a damaged stream can take a video driver down with
 * the machine (it did, over WSL's). {@code FFMPEG_FUZZ_GPU=1} decodes it too.</p>
 */
public class FfmpegFuzzTest {

    private static final String[] FIXTURES = {
            "h264-aac.mp4", "h264-flac.mkv", "h264-mp3.mov", "vp9-opus.webm", "av1-opus.mkv", "vp8-vorbis.webm", "subs.mkv",
            "aac.m4a", "mp3.mp3", "flac.flac", "opus.ogg", "vorbis.ogg", "pcm16.wav", "pcmf32.wav", "cue.srt", "cue.vtt",
            "ac3.mp4", "eac3.mkv", "hevc.mp4", "hevc10.mp4", "h264-aac.ts", "ass.mkv",
            "chapters.mka", "cover.m4a",
    };
    private static final int MOST_PACKETS = 400;
    private static final boolean GPU = "1".equals(System.getenv("FFMPEG_FUZZ_GPU"));

    @Test(timeout = 3_600_000)
    public void damagedFilesDoNotCrash() throws IOException {
        String asked = System.getenv("FFMPEG_FUZZ");
        int cases = asked == null ? 150 : Integer.parseInt(asked);
        File last = new File("build/fuzz-last.bin");
        last.getParentFile().mkdirs();
        int ran = 0, opened = 0;
        for (String name : FIXTURES) {
            byte[] good = read(name);
            assertNotNull(name, good);
            for (int seed = 0; seed < cases; seed++) {
                byte[] bad = damage(good, new Random(name.hashCode() * 31L + seed));
                try (OutputStream out = new FileOutputStream(last)) {
                    out.write(bad);
                }
                if (decode(bad)) opened++;
                ran++;
            }
        }
        System.out.println("fuzzed " + ran + " files, " + opened + " opened");
    }

    private static byte[] damage(byte[] good, Random random) {
        byte[] bad = good.clone();
        for (int change = 1 + random.nextInt(4); change > 0; change--) {
            // Headers are where the lengths and sizes are, so half the damage lands near the start
            int at = random.nextInt(random.nextBoolean() ? Math.min(2048, bad.length) : bad.length);
            int span = Math.min(1 + random.nextInt(64), bad.length - at);
            int kind = random.nextInt(6);
            if (kind == 0) {
                for (int i = 0; i < span; i++) bad[at + i] = (byte) random.nextInt(256);
            } else if (kind == 1) {
                bad[at] ^= (byte) (1 << random.nextInt(8));
            } else if (kind == 2) {
                Arrays.fill(bad, at, at + span, (byte) 0);
            } else if (kind == 3) {
                Arrays.fill(bad, at, Math.min(at + 4, bad.length), (byte) 0xFF);
            } else if (kind == 4) {
                System.arraycopy(bad, random.nextInt(bad.length - span + 1), bad, at, span);
            } else {
                bad = Arrays.copyOf(bad, Math.max(1, at));
            }
        }
        return bad;
    }

    /** Whether it opened. */
    private static boolean decode(final byte[] file) {
        FfInput input = new FfInput() {
            @Override
            public int read(long position, ByteBuffer into) {
                if (position >= file.length) return -1;
                int length = (int) Math.min(into.remaining(), file.length - position);
                into.put(file, (int) position, length);
                return length;
            }

            @Override
            public long length() {
                return file.length;
            }

            @Override
            public boolean seekable() {
                return true;
            }
        };
        try (FfDemuxer demuxer = FfDemuxer.open(input, 16, 1 << 20);
             FfPacket packet = new FfPacket();
             FfFrame frame = new FfFrame()) {
            FfDecoder[] decoders = new FfDecoder[demuxer.streams().size()];
            boolean[] sounds = new boolean[decoders.length];
            try {
                for (FfStream stream : demuxer.streams()) {
                    if (!stream.decodable() || (!GPU && stream.codec().equals("hevc"))) continue;
                    try {
                        if (stream.type() == FfStream.Type.VIDEO) {
                            decoders[stream.index()] = FfDecoder.video(demuxer, stream, 2, 1 << 20);
                        } else if (stream.type() == FfStream.Type.AUDIO) {
                            sounds[stream.index()] = true;
                            decoders[stream.index()] = FfDecoder.audio(demuxer, stream, 48000, 2);
                        }
                    } catch (IOException refused) {
                        // A track that will not open leaves the others
                    }
                }
                ByteBuffer pcm = ByteBuffer.allocateDirect(8192 * 8);
                for (int read = 0; read < MOST_PACKETS && demuxer.read(packet); read++) {
                    if (packet.stream() >= decoders.length || decoders[packet.stream()] == null) continue;
                    FfDecoder decoder = decoders[packet.stream()];
                    boolean sound = sounds[packet.stream()];
                    try {
                        for (int tries = 0; tries < 64 && !decoder.send(packet); tries++) drain(decoder, sound, frame, pcm);
                        drain(decoder, sound, frame, pcm);
                    } catch (IOException failed) {
                        decoders[packet.stream()] = null;
                        decoder.close();
                    }
                }
                demuxer.seek(0);
                for (int i = 0; i < demuxer.chapters().length / 2; i++) demuxer.chapterTitle(i);
                for (FfStream stream : demuxer.streams()) {
                    if (stream.isAttachedPicture()) demuxer.attachedPicture(stream.index());
                }
            } finally {
                for (FfDecoder decoder : decoders) if (decoder != null) decoder.close();
            }
            return true;
        } catch (IOException refused) {
            return false;
        }
    }

    private static void drain(FfDecoder decoder, boolean sound, FfFrame frame, ByteBuffer pcm) throws IOException {
        for (int i = 0; i < 64 && decoder.receive(frame); i++) {
            if (sound) decoder.samples(frame, pcm);
            else if (frame.planes() > 0) frame.copy(ByteBuffer.allocateDirect(frame.bytes()));
        }
    }

    private static byte[] read(String name) throws IOException {
        try (InputStream in = FfmpegFuzzTest.class.getResourceAsStream("/ffmpeg/" + name)) {
            if (in == null) return null;
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] chunk = new byte[8192];
            int n;
            while ((n = in.read(chunk)) >= 0) out.write(chunk, 0, n);
            return out.toByteArray();
        }
    }
}
