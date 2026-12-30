package com.crystalgraphics.media.ffmpeg;

import java.nio.ByteBuffer;

/**
 * One decoded frame, held natively until the next {@link FfDecoder#receive} into it. Keep a few and reuse them.
 *
 * <pre>{@code
 * if (video.receive(frame) && frame.planes() > 0) {
 *     frame.copy(pixels);   // every plane, one after another, rows tight and top first
 *     for (int plane = 0, at = 0; plane < frame.planes(); plane++) {
 *         upload(plane, pixels, at, frame.planeWidth(plane), frame.planeHeight(plane));
 *         at += frame.planeBytes(plane);
 *     }
 * }
 * }</pre>
 *
 * <ul>
 *   <li>{@link #planes()} is 0 for a pixel format the engine cannot upload: nothing converts it.</li>
 *   <li>Above 8 bits a sample is two bytes, little-endian, in the low bits; {@code p010} puts it in the high bits.</li>
 *   <li>A {@link #semiPlanar()} frame's second plane holds U and V in turn.</li>
 * </ul>
 */
public final class FfFrame implements AutoCloseable {

    private final long[] info = new long[19];
    private long handle;

    public FfFrame() {
        Ffmpeg.load();
        handle = nNew();
        if (handle == 0) throw new OutOfMemoryError("A media frame");
    }

    void refresh(long decoder) {
        nInfo(handle, decoder, info);
    }

    /** Microseconds, {@link FfDemuxer#NO_TIME} where unknown. */
    public long pts() {
        return info[0];
    }

    public long duration() {
        return info[1];
    }

    public int width() {
        return (int) info[2];
    }

    public int height() {
        return (int) info[3];
    }

    public int planes() {
        return (int) info[4];
    }

    /** The picture stayed on the card ({@link FfDecoder#keepOnGpu}): {@link FfSurface#take} has it, not {@link #copy}. */
    public boolean onGpu() {
        return info[18] != 0;
    }

    /** What {@link #copy} writes. */
    public int bytes() {
        return (int) info[5];
    }

    public int bitDepth() {
        return (int) info[6];
    }

    public boolean semiPlanar() {
        return info[7] != 0;
    }

    /** A plane's width in samples; a semi-planar frame's second plane has that many pairs. */
    public int planeWidth(int plane) {
        return shifted(width(), isChroma(plane) ? (int) info[8] : 0);
    }

    public int planeHeight(int plane) {
        return shifted(height(), isChroma(plane) ? (int) info[9] : 0);
    }

    public int planeBytes(int plane) {
        int sample = (bitDepth() + 7) / 8;
        return planeWidth(plane) * planeHeight(plane) * sample * (semiPlanar() && plane == 1 ? 2 : 1);
    }

    private boolean isChroma(int plane) {
        return plane == 1 || plane == 2;
    }

    private static int shifted(int size, int shift) {
        return (size + (1 << shift) - 1) >> shift;
    }

    public boolean hasAlpha() {
        return info[10] != 0;
    }

    /** ISO/IEC 23091 matrix coefficients: 1 BT.709, 5 and 6 BT.601, 9 BT.2020, 2 unsaid. */
    public int matrix() {
        return (int) info[11];
    }

    /** Samples use the whole range, not 16 to 235. */
    public boolean fullRange() {
        return info[12] != 0;
    }

    /** ISO/IEC 23091 colour primaries. */
    public int primaries() {
        return (int) info[13];
    }

    /** ISO/IEC 23091 transfer: 1 BT.709, 13 sRGB, 16 PQ, 18 HLG, 2 unsaid. */
    public int transfer() {
        return (int) info[14];
    }

    /** FFmpeg's chroma position: 1 left, 2 centre, 3 top left, 0 unsaid. */
    public int chromaLocation() {
        return (int) info[15];
    }

    /** A sound frame's samples a channel, at the track's own rate. */
    public int sampleCount() {
        return (int) info[16];
    }

    public boolean interlaced() {
        return info[17] != 0;
    }

    /** FFmpeg's name, such as {@code yuv420p}. */
    public String pixelFormat() {
        return nPixelFormat(handle());
    }

    /**
     * Writes every plane into the start of {@code into}, whose position is left alone.
     *
     * @param into a direct buffer of at least {@link #bytes()}
     */
    public void copy(ByteBuffer into) {
        if (onGpu()) throw new IllegalStateException("The picture is on the card: an FfSurface takes it");
        if (planes() == 0) throw new IllegalStateException("No picture to copy: " + pixelFormat());
        if (!into.isDirect() || into.isReadOnly()) throw new IllegalArgumentException("The buffer must be direct and writable");
        if (into.capacity() < bytes()) throw new IllegalArgumentException("The buffer holds " + into.capacity() + " of " + bytes());
        nCopy(handle(), into, into.capacity());
    }

    /** Gives the frame's memory back to its decoder, ahead of the next receive. */
    public void unref() {
        nUnref(handle());
    }

    long handle() {
        if (handle == 0) throw new IllegalStateException("The frame is closed");
        return handle;
    }

    @Override
    public void close() {
        if (handle == 0) return;
        nFree(handle);
        handle = 0;
    }

    private static native long nNew();

    private static native void nInfo(long handle, long decoder, long[] out);

    private static native String nPixelFormat(long handle);

    private static native void nCopy(long handle, ByteBuffer into, int capacity);

    private static native void nUnref(long handle);

    private static native void nFree(long handle);
}
