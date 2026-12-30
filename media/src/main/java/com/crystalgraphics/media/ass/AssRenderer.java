package com.crystalgraphics.media.ass;

import com.crystalgraphics.natives.NativeLibrary;

import java.nio.ByteBuffer;

/**
 * Draws ASS and SSA subtitles with <a href="https://github.com/libass/libass">libass</a>: one track's events in, the
 * pictures of a moment out, as one premultiplied RGBA rectangle.
 *
 * <pre>{@code
 * try (AssRenderer ass = new AssRenderer("IBM Plex Sans")) {
 *     ass.addFont("IBMPlexSans.ttf", bytes);          // fonts the file carries, and the fallback named above
 *     ass.header(codecPrivate);                       // a container's track, then its packets
 *     ass.event(packet, startMillis, durationMillis);
 *     int[] box = new int[4];                         // x, y, width, height
 *     long n = ass.render(millis, 1280, 720, box, pixels);
 * }
 * }</pre>
 *
 * <pre>{@code
 * ass.script(Files.readAllBytes(path));               // or a whole .ass file
 * }</pre>
 *
 * <ul>
 *   <li>Add fonts before the first {@link #render}.</li>
 *   <li>One thread at a time; {@link #close} frees it.</li>
 *   <li>The system's own fonts are used on Windows. Elsewhere only the fonts added here draw.</li>
 * </ul>
 */
public final class AssRenderer implements AutoCloseable {

    public static final NativeLibrary LIBRARY = new NativeLibrary("crystal_ass", AssRenderer.class);

    private long handle;

    /** @param family what an event draws in where it names a font nothing has */
    public AssRenderer(String family) {
        LIBRARY.ensureLoaded();
        handle = nNew(family);
        if (handle == 0) throw new IllegalStateException("libass could not start");
    }

    public void addFont(String name, byte[] font) {
        nAddFont(open(), name, font);
    }

    /** The script's header and styles, as a container keeps them beside its track. */
    public void header(byte[] codecPrivate) {
        nHeader(open(), codecPrivate);
    }

    /** One packet of a container's ASS track. One already given is dropped, so a seek may give it again. */
    public void event(byte[] packet, long startMillis, long durationMillis) {
        nEvent(open(), packet, startMillis, durationMillis);
    }

    /** A whole script file, replacing what there was; false where it is not one. */
    public boolean script(byte[] file) {
        return nScript(open(), file);
    }

    /** Forgets every event. */
    public void clear() {
        nClear(open());
    }

    /**
     * The frame at {@code millis}, drawn into the start of {@code out}, a direct buffer, in rows of
     * {@code box[2] * 4} bytes.
     *
     * @param box set to the rectangle's x, y, width and height within the frame; all zero where nothing shows
     * @return 0 where nothing changed since the last call, with {@code box} and {@code out} untouched; positive where
     *         it did; negative where {@code out} is too small, by the bytes it needs
     */
    public long render(long millis, int width, int height, int[] box, ByteBuffer out) {
        if (box.length < 4 || !out.isDirect()) throw new IllegalArgumentException("a box of 4 and a direct buffer");
        return nRender(open(), millis, width, height, box, out);
    }

    @Override
    public void close() {
        if (handle == 0) return;
        nFree(handle);
        handle = 0;
    }

    private long open() {
        if (handle == 0) throw new IllegalStateException("The renderer is closed");
        return handle;
    }

    private static native long nNew(String family);

    private static native void nAddFont(long handle, String name, byte[] font);

    private static native void nHeader(long handle, byte[] data);

    private static native void nEvent(long handle, byte[] data, long start, long duration);

    private static native boolean nScript(long handle, byte[] file);

    private static native long nRender(long handle, long time, int width, int height, int[] box, ByteBuffer out);

    private static native void nClear(long handle);

    private static native void nFree(long handle);
}
