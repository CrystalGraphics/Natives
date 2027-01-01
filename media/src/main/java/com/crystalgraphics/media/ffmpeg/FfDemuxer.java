package com.crystalgraphics.media.ffmpeg;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * An open media file: its tracks, and its compressed packets in the order the file holds them.
 *
 * <pre>{@code
 * try (FfDemuxer file = FfDemuxer.open(input);
 *      FfPacket packet = new FfPacket()) {
 *     while (file.read(packet)) {
 *         FfStream stream = file.streams().get(packet.stream());
 *         ...
 *     }
 * }
 * }</pre>
 *
 * <ul>
 *   <li>One thread at a time, and not the frame thread: opening and reading call {@link FfInput#read}.</li>
 *   <li>Close it, after its decoders are made: they keep nothing of it.</li>
 *   <li>Containers: MP4 and MOV, Matroska and WebM, Ogg, MP3, WAV, FLAC, WebVTT and SubRip.</li>
 * </ul>
 */
public final class FfDemuxer implements AutoCloseable {

    /** A time the file does not give. */
    public static final long NO_TIME = Long.MIN_VALUE;

    private final FfInput input;
    private final ByteBuffer window = ByteBuffer.allocateDirect(32 * 1024);
    private final long[] info = new long[4];
    private List<FfStream> streams;
    private String format;
    private long handle;

    private FfDemuxer(FfInput input) {
        this.input = input;
    }

    /** Reads the header and enough packets to know every track. */
    public static FfDemuxer open(FfInput input) throws IOException {
        return open(input, 64, Integer.MAX_VALUE);
    }

    /**
     * {@link #open(FfInput)} for a file from someone else: at most {@code maxStreams} tracks (64 at most), and no
     * picture over {@code maxPixels} is decoded while it is probed.
     */
    public static FfDemuxer open(FfInput input, int maxStreams, long maxPixels) throws IOException {
        Ffmpeg.load();
        FfDemuxer demuxer = new FfDemuxer(input);
        demuxer.handle = nOpen(demuxer, demuxer.window, input.length(), input.seekable(), maxStreams, maxPixels);
        if (demuxer.handle == 0) throw new IOException("Out of memory");
        demuxer.describe();
        return demuxer;
    }

    private void describe() {
        nInfo(handle, info);
        format = nFormat(handle);
        List<FfStream> found = new ArrayList<>();
        for (int i = 0; i < info[3]; i++) {
            long[] stream = new long[16];
            nStream(handle, i, stream);
            found.add(new FfStream(i, stream, nCodec(handle, i), text(i, "language"), text(i, "title")));
        }
        streams = Collections.unmodifiableList(found);
    }

    /** FFmpeg's name for the container, such as {@code mov,mp4,m4a,3gp,3g2,mj2}. */
    public String format() {
        return format;
    }

    /** In microseconds, {@link #NO_TIME} where unknown. */
    public long duration() {
        return info[0];
    }

    /** The first time in the file, which is not always 0. */
    public long startTime() {
        return info[1];
    }

    public long bitRate() {
        return info[2];
    }

    /** The tracks found on opening, by index. */
    public List<FfStream> streams() {
        return streams;
    }

    /** What a track keeps beside its packets: an ASS track's header, an attachment's bytes. Empty where none. */
    public byte[] codecData(int stream) {
        checkOpen();
        if (stream < 0 || stream >= streams.size()) throw new IndexOutOfBoundsException("No track " + stream);
        return nExtra(handle, stream);
    }

    /** A tag of one track, such as an attachment's {@code filename}; empty where it has none. */
    public String tag(int stream, String key) {
        checkOpen();
        return text(stream, key);
    }

    /** A tag of the whole file, such as {@code title} or {@code artist}; empty where it has none. */
    public String tag(String key) {
        checkOpen();
        return text(-1, key);
    }

    private String text(int stream, String key) {
        byte[] value = nTag(handle, stream, key);
        return value == null ? "" : new String(value, StandardCharsets.UTF_8);
    }

    /** Each chapter's start and end in microseconds, in turn; empty where it has none or the library is older. */
    public long[] chapters() {
        checkOpen();
        try {
            return nChapters(handle);
        } catch (UnsatisfiedLinkError older) {
            return new long[0];
        }
    }

    /** The title of chapter {@code index}; empty where it names none. */
    public String chapterTitle(int index) {
        checkOpen();
        byte[] value = nChapterTitle(handle, index);
        return value == null ? "" : new String(value, StandardCharsets.UTF_8);
    }

    /** The picture attached as track {@code stream}, such as a cover; null where it has none or the library is older. */
    public byte[] attachedPicture(int stream) {
        checkOpen();
        try {
            return nPicture(handle, stream);
        } catch (UnsatisfiedLinkError older) {
            return null;
        }
    }

    /** Puts the next packet in {@code packet}; false at the end. */
    public boolean read(FfPacket packet) throws IOException {
        checkOpen();
        boolean read = nRead(handle, packet.handle());
        packet.refresh();
        return read;
    }

    /** Goes to the keyframe at or before {@code time}, in microseconds. Flush every decoder after it. */
    public void seek(long time) throws IOException {
        checkOpen();
        nSeek(handle, time);
    }

    long handle() {
        checkOpen();
        return handle;
    }

    @Override
    public void close() {
        if (handle == 0) return;
        nClose(handle);
        handle = 0;
    }

    private void checkOpen() {
        if (handle == 0) throw new IllegalStateException("The demuxer is closed");
    }

    /** Called by the native read callback. */
    @SuppressWarnings("unused")
    private int pull(long position, int count) throws IOException {
        window.clear();
        window.limit(count);
        return input.read(position, window);
    }

    private static native long nOpen(FfDemuxer owner, ByteBuffer window, long length, boolean seekable,
                                     int maxStreams, long maxPixels) throws IOException;

    private static native void nInfo(long handle, long[] out);

    private static native String nFormat(long handle);

    private static native void nStream(long handle, int index, long[] out);

    private static native String nCodec(long handle, int index);

    private static native byte[] nExtra(long handle, int index);

    private static native byte[] nTag(long handle, int index, String key);

    private static native long[] nChapters(long handle);

    private static native byte[] nChapterTitle(long handle, int index);

    private static native byte[] nPicture(long handle, int index);

    private static native boolean nRead(long handle, long packet) throws IOException;

    private static native void nSeek(long handle, long time) throws IOException;

    private static native void nClose(long handle);
}
