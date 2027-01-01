package com.crystalgraphics.media.avif;

import com.crystalgraphics.media.dav1d.Dav1d;
import com.crystalgraphics.natives.NativeLibrary;

import java.io.IOException;
import java.nio.ByteBuffer;

/**
 * An AVIF picture, still or animated, decoded to RGBA a frame at a time.
 *
 * <pre>{@code
 * try (AvifDecoder avif = AvifDecoder.open(bytes, 4, 16384 * 16384, 10_000)) {
 *     ByteBuffer rgba = ByteBuffer.allocateDirect(avif.width() * avif.height() * 4);
 *     for (int frame = 0; frame < avif.frames(); frame++) {
 *         avif.decode(frame, rgba);              // rows top first, straight alpha
 *         show(rgba, avif.durationMs(frame));    // 0 for a still
 *     }
 * }
 * }</pre>
 *
 * <p>Any frame can be asked for. The next one in order is cheapest; going elsewhere decodes from
 * {@link #keyframeAt} up to it.</p>
 *
 * <ul>
 *   <li>Not thread safe: one thread at a time, though it may change between calls. It decodes on its own threads.</li>
 *   <li>Close it. Its memory is native, and no finalizer frees it.</li>
 *   <li>A broken file fails with {@link IOException} from {@link #open}, or from the frame that is broken.</li>
 *   <li>Rotation and mirroring stored in the file are not applied yet.</li>
 * </ul>
 */
public final class AvifDecoder implements AutoCloseable {

    public static final NativeLibrary LIBRARY = new NativeLibrary("crystal_avif", AvifDecoder.class);

    private final int width, height, frames, loopCount, depth, threads;
    private final boolean alpha;
    private long handle;

    private AvifDecoder(long handle, int threads) {
        int[] info = new int[6];
        nInfo(handle, info);
        this.handle = handle;
        this.threads = threads;
        width = info[0];
        height = info[1];
        frames = info[2];
        // libavif counts repeats after the first showing, and has negative values for forever and unsaid
        loopCount = frames == 1 ? 1 : info[3] < 0 ? 0 : info[3] + 1;
        alpha = info[4] != 0;
        depth = info[5];
    }

    /**
     * Loads {@code dav1d}, then this library.
     *
     * @throws UnsatisfiedLinkError naming where either was looked for
     */
    public static void load() {
        Dav1d.LIBRARY.ensureLoaded();
        LIBRARY.ensureLoaded();
    }

    /**
     * Reads the header. No frame is decoded.
     *
     * @param file      the whole file, which is copied
     * @param threads   how many this picture decodes on, at least 1
     * @param maxPixels the most pixels a frame may have; a bigger file fails here. Never over {@code 16384 * 16384}
     * @param maxFrames the most frames it may have
     */
    public static AvifDecoder open(byte[] file, int threads, int maxPixels, int maxFrames) throws IOException {
        if (file == null) throw new NullPointerException("file");
        load();
        int count = Math.max(1, threads);
        // libavif refuses a limit above its own default rather than clamping it
        long handle = nOpen(file, count, Math.min(maxPixels, 16384 * 16384), maxFrames);
        return new AvifDecoder(handle, count);
    }

    public int width() {
        return width;
    }

    public int height() {
        return height;
    }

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

    /** Bits a channel in the file: 8, 10 or 12. What {@link #decode} gives is always 8. */
    public int depth() {
        return depth;
    }

    /** How long {@code frame} shows, without decoding it; 0 for a still. */
    public int durationMs(int frame) throws IOException {
        check(frame);
        return frames == 1 ? 0 : nDurationMs(handle, frame);
    }

    /** The frame decoding starts from to reach {@code frame}: at most {@code frame}. */
    public int keyframeAt(int frame) {
        check(frame);
        return nKeyframe(handle, frame);
    }

    /**
     * Decodes {@code frame} into the start of {@code rgba}, whose position is left alone.
     *
     * @param rgba a direct buffer of at least {@code width() * height() * 4} bytes
     */
    public void decode(int frame, ByteBuffer rgba) throws IOException {
        decode(frame, rgba, width, height);
    }

    /**
     * Decodes {@code frame} at {@code width} x {@code height}, scaled before the colour is converted: much cheaper than
     * scaling what {@link #decode(int, ByteBuffer)} gives.
     *
     * <pre>{@code
     * ByteBuffer thumb = ByteBuffer.allocateDirect(320 * 200 * 4);
     * avif.decode(0, thumb, 320, 200);
     * }</pre>
     *
     * @param width  from 1 to the file's {@link #width()}
     * @param height from 1 to the file's {@link #height()}
     */
    public void decode(int frame, ByteBuffer rgba, int width, int height) throws IOException {
        check(frame);
        if (width < 1 || width > this.width || height < 1 || height > this.height) {
            throw new IllegalArgumentException(width + "x" + height + " of a " + this.width + "x" + this.height + " picture");
        }
        if (!rgba.isDirect()) throw new IllegalArgumentException("The buffer must be direct");
        if (rgba.isReadOnly()) throw new IllegalArgumentException("The buffer is read-only");
        if (rgba.capacity() < (long) width * height * 4) {
            throw new IllegalArgumentException("The buffer holds " + rgba.capacity() + " bytes of " + (long) width * height * 4);
        }
        nDecode(handle, frame, rgba, width, height, threads);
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

    private static native long nOpen(byte[] file, int threads, int maxPixels, int maxFrames) throws IOException;

    private static native void nInfo(long handle, int[] out);

    private static native int nDurationMs(long handle, int frame) throws IOException;

    private static native int nKeyframe(long handle, int frame);

    private static native void nDecode(long handle, int frame, ByteBuffer rgba, int width, int height, int threads)
            throws IOException;

    private static native void nClose(long handle);
}
