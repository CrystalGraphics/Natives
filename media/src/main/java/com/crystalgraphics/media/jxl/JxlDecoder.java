package com.crystalgraphics.media.jxl;

import com.crystalgraphics.natives.NativeLibrary;

import java.io.IOException;
import java.nio.ByteBuffer;

/**
 * A JPEG XL picture, still or animated, decoded to RGBA a frame at a time, by libjxl.
 *
 * <pre>{@code
 * try (JxlDecoder jxl = JxlDecoder.open(bytes, 4, 16384 * 16384, 10_000, 1L << 30)) {
 *     ByteBuffer rgba = ByteBuffer.allocateDirect(jxl.width() * jxl.height() * 4);
 *     for (int frame = 0; frame < jxl.frames(); frame++) {
 *         jxl.decode(frame, rgba);              // rows top first, straight alpha
 *         show(rgba, jxl.durationMs(frame));    // 0 for a still
 *     }
 * }
 * }</pre>
 *
 * <p>Any frame can be asked for. The next one in order is cheapest; going back starts from the file's first.</p>
 *
 * <ul>
 *   <li>Colours come out in sRGB, except a lossless file in another space, which keeps its own values.</li>
 *   <li>Not thread safe: one thread at a time, though it may change between calls. It decodes on its own threads.</li>
 *   <li>Close it. Its memory is native, and no finalizer frees it.</li>
 *   <li>A broken file fails with {@link IOException} from {@link #open}, or from the frame that is broken.</li>
 * </ul>
 */
public final class JxlDecoder implements AutoCloseable {

    public static final NativeLibrary LIBRARY = new NativeLibrary("crystal_jxl", JxlDecoder.class);

    private final int width, height, frames, loopCount;
    private final boolean alpha;
    private long handle;
    private int next;

    private JxlDecoder(long handle) {
        int[] info = new int[5];
        nInfo(handle, info);
        this.handle = handle;
        width = info[0];
        height = info[1];
        frames = info[2];
        loopCount = frames == 1 ? 1 : Math.max(0, info[3]);
        alpha = info[4] != 0;
    }

    /**
     * Loads the library.
     *
     * @throws UnsatisfiedLinkError naming where it was looked for
     */
    public static void load() {
        LIBRARY.ensureLoaded();
    }

    /**
     * Reads the header and every frame's. No pixel is decoded.
     *
     * @param file      the whole file, which is copied
     * @param threads   how many this picture decodes on, at least 1
     * @param maxPixels the most pixels the picture may have
     * @param maxFrames the most frames it may have
     * @param maxMemory the most bytes the decoder may hold at once; a file that needs more fails
     */
    public static JxlDecoder open(byte[] file, int threads, int maxPixels, int maxFrames, long maxMemory)
            throws IOException {
        if (file == null) throw new NullPointerException("file");
        load();
        return new JxlDecoder(nOpen(file, Math.max(1, threads), maxPixels, maxFrames, maxMemory));
    }

    public int width() {
        return width;
    }

    public int height() {
        return height;
    }

    /** The frames that can be read, which for a file cut short is fewer than were saved. */
    public int frames() {
        return frames;
    }

    /** How many times it plays, 0 forever. */
    public int loopCount() {
        return loopCount;
    }

    public boolean hasAlpha() {
        return alpha;
    }

    /** How long {@code frame} shows; 0 for a still. */
    public int durationMs(int frame) {
        check(frame);
        return frames == 1 ? 0 : nDurationMs(handle, frame);
    }

    /**
     * Decodes {@code frame} into the start of {@code rgba}, whose position is left alone.
     *
     * @param rgba a direct buffer of at least {@code width() * height() * 4} bytes
     */
    public void decode(int frame, ByteBuffer rgba) throws IOException {
        check(frame);
        if (!rgba.isDirect()) throw new IllegalArgumentException("The buffer must be direct");
        if (rgba.isReadOnly()) throw new IllegalArgumentException("The buffer is read-only");
        if (rgba.capacity() < (long) width * height * 4) {
            throw new IllegalArgumentException("The buffer holds " + rgba.capacity() + " bytes of " + (long) width * height * 4);
        }
        if (frame != next) nSkip(handle, frame < next ? frame : frame - next, frame < next);
        // Unknown until the frame is out: a failure part way leaves the decoder to be rewound
        next = frames;
        nNext(handle, rgba);
        next = frame + 1;
    }

    @Override
    public void close() {
        if (handle == 0) return;
        nClose(handle);
        handle = 0;
    }

    private void check(int frame) {
        if (handle == 0) throw new IllegalStateException("The decoder is closed");
        if (frame < 0 || frame >= frames) throw new IndexOutOfBoundsException("Frame " + frame + " of " + frames);
    }

    private static native long nOpen(byte[] file, int threads, int maxPixels, int maxFrames, long maxMemory)
            throws IOException;

    private static native void nInfo(long handle, int[] out);

    private static native int nDurationMs(long handle, int frame);

    private static native void nSkip(long handle, int skip, boolean rewind) throws IOException;

    private static native void nNext(long handle, ByteBuffer rgba) throws IOException;

    private static native void nClose(long handle);
}
