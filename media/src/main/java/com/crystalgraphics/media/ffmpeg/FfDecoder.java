package com.crystalgraphics.media.ffmpeg;

import java.io.IOException;
import java.nio.ByteBuffer;

/**
 * Turns one track's packets into frames: pictures, or sound as interleaved float.
 *
 * <pre>{@code
 * FfDecoder sound = FfDecoder.audio(file, track, 48_000, 2);
 * while (!sound.send(packet)) drain(sound);          // full: take frames, then send again
 * while (sound.receive(frame)) {
 *     int n = sound.samples(frame, pcm);             // n samples a channel, at 48 kHz stereo
 * }
 * }</pre>
 *
 * <ul>
 *   <li>Send, then receive until it answers false. At the end of the file send null and receive until
 *       {@link #drained()}.</li>
 *   <li>{@link #flush()} after a seek.</li>
 *   <li>A damaged packet is passed over; a decoder that fails throws, and stays failed.</li>
 *   <li>One thread at a time. It may decode on threads of its own.</li>
 * </ul>
 */
public final class FfDecoder implements AutoCloseable {

    private final int channels;
    private long handle;
    private boolean drained, keeping;

    private FfDecoder(long handle, int channels) {
        this.handle = handle;
        this.channels = channels;
    }

    /**
     * @param threads   how many it decodes on, at least 1
     * @param maxPixels a picture larger than this is refused
     */
    public static FfDecoder video(FfDemuxer file, FfStream stream, int threads, long maxPixels) throws IOException {
        return video(file, stream, threads, maxPixels, false);
    }

    /**
     * @param hardware decode on the GPU where the platform and the stream allow (H.264, VP9 and AV1 on Windows),
     *                 in software where not. H.265 ignores it: only the OS decodes it, and opening throws where it cannot.
     *                 Frames arrive in memory either way; {@link #hardware()} says which.
     */
    public static FfDecoder video(FfDemuxer file, FfStream stream, int threads, long maxPixels, boolean hardware)
            throws IOException {
        return open(file, stream, Math.max(1, threads), maxPixels, 0, 0, hardware);
    }

    /** Whether the last frame received was decoded by the GPU. */
    public boolean hardware() {
        return nHardware(handle());
    }

    /**
     * Leaves pictures the GPU decoded on it, where {@link FfSurface#sharing} was on when this opened: the frame received
     * then says what the picture is and holds no bytes, and {@link FfSurface#take} takes it before the next receive.
     */
    public void keepOnGpu(boolean keep) {
        // Only on a change: nothing calls into a library built before there were surfaces
        if (keep == keeping) return;
        keeping = keep;
        nKeepOnGpu(handle(), keep);
    }

    /** Sound comes out resampled to {@code sampleRate}, mixed to {@code channels}. */
    public static FfDecoder audio(FfDemuxer file, FfStream stream, int sampleRate, int channels) throws IOException {
        return open(file, stream, 1, 0x7fffffffL, sampleRate, channels, false);
    }

    private static FfDecoder open(FfDemuxer file, FfStream stream, int threads, long maxPixels, int rate, int channels,
                                  boolean hardware) throws IOException {
        long handle = nOpen(file.handle(), stream.index(), threads, maxPixels, rate, channels, hardware);
        if (handle == 0) throw new IOException("Out of memory");
        return new FfDecoder(handle, channels);
    }

    /** False when it is full: receive, then send this packet again. Null says no more are coming. */
    public boolean send(FfPacket packet) throws IOException {
        return nSend(handle(), packet == null ? 0 : packet.handle()) != 0;
    }

    /** Puts the next frame in {@code frame}; false when it needs more packets, or has none left. */
    public boolean receive(FfFrame frame) throws IOException {
        frame.unref();
        int got = nReceive(handle(), frame.handle());
        drained = got < 0;
        if (got <= 0) return false;
        frame.refresh(handle);
        return true;
    }

    /** Every frame has come out since null was sent. */
    public boolean drained() {
        return drained;
    }

    public void flush() {
        nFlush(handle());
        drained = false;
    }

    /** Skips the frames no other frame needs, while the decoder is behind. */
    public void hurry(boolean behind) {
        nHurry(handle(), behind);
    }

    /**
     * Writes a sound frame into the start of {@code pcm} as interleaved floats, resampled.
     *
     * @param frame the frame received, or null for what an earlier call had no room for
     * @param pcm   a direct buffer in native order; its position is left alone
     * @return samples written for each channel
     */
    public int samples(FfFrame frame, ByteBuffer pcm) throws IOException {
        if (!pcm.isDirect() || pcm.isReadOnly()) throw new IllegalArgumentException("The buffer must be direct and writable");
        if (channels == 0) throw new IllegalStateException("This decodes pictures");
        return nSamples(handle(), frame == null ? 0 : frame.handle(), pcm, pcm.capacity() / (channels * 4));
    }

    long handle() {
        if (handle == 0) throw new IllegalStateException("The decoder is closed");
        return handle;
    }

    @Override
    public void close() {
        if (handle == 0) return;
        nClose(handle);
        handle = 0;
    }

    private static native long nOpen(long demuxer, int stream, int threads, long maxPixels, int rate, int channels,
                                     boolean hardware) throws IOException;

    private static native boolean nHardware(long handle);

    private static native int nSend(long handle, long packet) throws IOException;

    private static native int nReceive(long handle, long frame) throws IOException;

    private static native void nFlush(long handle);

    private static native void nHurry(long handle, boolean hurry);

    private static native void nKeepOnGpu(long handle, boolean keep);

    private static native int nSamples(long handle, long frame, ByteBuffer pcm, int capacity) throws IOException;

    private static native void nClose(long handle);
}
