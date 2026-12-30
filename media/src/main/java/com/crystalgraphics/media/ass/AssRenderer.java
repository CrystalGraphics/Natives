package com.crystalgraphics.media.ass;

import com.crystalgraphics.natives.NativeLibrary;

import java.nio.ByteBuffer;

/**
 * Draws ASS and SSA subtitles with <a href="https://github.com/libass/libass">libass</a>: one track's events in, the
 * pictures of a moment out, as up to {@link #MOST} premultiplied RGBA rectangles.
 *
 * <pre>{@code
 * try (AssRenderer ass = new AssRenderer("IBM Plex Sans")) {
 *     ass.addFont("IBMPlexSans.ttf", bytes);          // fonts the file carries, and the fallback named above
 *     ass.header(codecPrivate);                       // a container's track, then its packets
 *     ass.event(packet, startMillis, durationMillis);
 *     ass.videoSize(1280, 720);                       // the video's own, however large it is drawn
 *     int[] boxes = new int[BOXES];                   // the count, then x, y, width, height of each
 *     long n = ass.render(millis, 2560, 1440, boxes, pixels);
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

    /** The most rectangles one frame is drawn into. */
    public static final int MOST = 4;
    /** The length of the array {@link #render} fills. */
    public static final int BOXES = 1 + 4 * MOST;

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
     * The video's own size, which blur, borders and rotations are scaled by; the size drawn at until this is called.
     */
    public void videoSize(int width, int height) {
        nVideoSize(open(), width, height);
    }

    /**
     * How far up the frame the lines a script leaves at the bottom are drawn: 0, the default, where it says; 100 at
     * the top. Lines it places itself stay put.
     *
     * <pre>{@code
     * ass.linePosition(12);    // clear of a control bar over the bottom eighth
     * }</pre>
     */
    public void linePosition(double percent) {
        nLinePosition(open(), percent);
    }

    /**
     * The frame at {@code millis}, drawn {@code width} by {@code height} into the start of {@code out}, a direct
     * buffer: each rectangle's rows, {@code its width * 4} bytes each, after the rectangle before. They never overlap.
     *
     * @param boxes set to the count of rectangles, then each one's x, y, width and height within the frame
     * @return 0 where nothing changed since the last call, with {@code boxes} and {@code out} untouched; positive
     *         where it did; negative where {@code out} is too small, by the bytes it needs
     */
    public long render(long millis, int width, int height, int[] boxes, ByteBuffer out) {
        if (boxes.length < BOXES || !out.isDirect()) throw new IllegalArgumentException("boxes of BOXES and a direct buffer");
        return nRender(open(), millis, width, height, boxes, out);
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

    private static native void nVideoSize(long handle, int width, int height);

    private static native void nLinePosition(long handle, double percent);

    private static native long nRender(long handle, long time, int width, int height, int[] box, ByteBuffer out);

    private static native void nClear(long handle);

    private static native void nFree(long handle);
}
