package com.crystalgraphics.media.ffmpeg;

import java.nio.ByteBuffer;

/**
 * One decoded picture kept on the GPU as two textures, luma and interleaved chroma, that OpenGL can copy from and
 * Vulkan can import without it passing through memory. Windows (D3D11VA) only. Keep a few and reuse them.
 *
 * <pre>{@code
 * FfSurface.sharing(true, 0);                       // before the decoder opens; Vulkan passes its card's LUID
 * decoder.keepOnGpu(true);
 * if (decoder.receive(frame)) {
 *     if (surface.take(decoder)) {
 *         surface.copy(lumaName, chromaName);       // OpenGL, its thread: textures of the planes' sizes
 *         long luma = surface.handle(0);            // or Vulkan: import it, the surface closes it
 *     } else {
 *         frame.copy(pixels);                       // decoded in software
 *     }
 * }
 * }</pre>
 *
 * <ul>
 *   <li>8-bit luma is {@code GL_R8} and chroma {@code GL_RG8}; above 8 bits they are {@code GL_RG8} and
 *       {@code GL_RGBA8}, each sample its two bytes, as {@link FfFrame#copy} writes them.</li>
 *   <li>{@link #copy} answers false for good where the driver will not share, as on a second graphics card:
 *       {@link #read} the picture instead.</li>
 *   <li>One size: {@link #close} it and make another when the picture's changes.</li>
 *   <li>{@link #close} on the GL thread once it has been copied.</li>
 *   <li>For Vulkan, {@link #take} returns once the picture is written. Take into the same surface again only after
 *       the last copy from it has run.</li>
 * </ul>
 */
public final class FfSurface implements AutoCloseable {

    private static volatile boolean sharing;
    private long handle;

    /**
     * Whether decoders opened from now on can keep pictures on the GPU: only where an OpenGL context draws, with
     * {@code adapter} 0, or a Vulkan device, with its card's LUID. One or the other for the process.
     */
    public static synchronized void sharing(boolean on, long adapter) {
        if (on == sharing) return;
        Ffmpeg.load();
        nSharing(on, adapter);
        sharing = on;
    }

    /**
     * Makes the shared device now, so the first picture decoded on the card does not wait for it. After
     * {@link #sharing}; does nothing where pictures are not shared.
     *
     * <pre>{@code
     * FfSurface.sharing(true, adapter);
     * FfSurface.prepare();                 // off the frame thread: a few hundred milliseconds
     * }</pre>
     */
    public static void prepare() {
        if (!sharing) return;
        try {
            nPrepare();
        } catch (UnsatisfiedLinkError e) {
            // A library built before this: the first decoder makes the device
        }
    }

    /** Takes the picture {@code decoder} holds; false where it holds none on the GPU, and {@code frame.copy} has it. */
    public boolean take(FfDecoder decoder) {
        long taken = nShare(decoder.handle(), handle);
        if (taken != 0) handle = taken;
        return taken != 0;
    }

    /** A plane as a D3D11 NT handle, this surface's to close; 0 where there is none. Only with an adapter shared. */
    public long handle(int plane) {
        return handle == 0 ? 0 : nHandle(handle, plane);
    }

    /** Copies the planes into these textures, on the GL thread. */
    public boolean copy(int lumaName, int chromaName) {
        return handle != 0 && nCopy(handle, lumaName, chromaName);
    }

    /** The planes into memory, as {@link FfFrame#copy} would have written them; {@code into} is direct. */
    public boolean read(ByteBuffer into) {
        if (!into.isDirect() || into.isReadOnly()) throw new IllegalArgumentException("The buffer must be direct and writable");
        return handle != 0 && nRead(handle, into, into.capacity());
    }

    @Override
    public void close() {
        if (handle == 0) return;
        nFree(handle);
        handle = 0;
    }

    private static native void nSharing(boolean on, long adapter);

    private static native void nPrepare();

    private static native long nHandle(long surface, int plane);

    private static native long nShare(long decoder, long surface);

    private static native boolean nRead(long surface, ByteBuffer into, int capacity);

    private static native boolean nCopy(long surface, int luma, int chroma);

    private static native void nFree(long surface);
}
