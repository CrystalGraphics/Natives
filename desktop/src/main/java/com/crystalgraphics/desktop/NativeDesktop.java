package com.crystalgraphics.desktop;

import com.crystalgraphics.natives.NativeLibrary;

/** The {@code crystal_desktop} library. */
final class NativeDesktop {

    private static final NativeLibrary LIBRARY =
            new NativeLibrary("crystal_desktop", NativeDesktop.class);
    private static Boolean available;

    private NativeDesktop() {
    }

    /** Whether the library loaded and serves this system. {@code -Dcrystal.desktop=false} turns it off. */
    static synchronized boolean available() {
        if (available == null) {
            available = false;
            if (!"false".equals(System.getProperty("crystal.desktop"))) {
                try {
                    LIBRARY.ensureLoaded();
                    available = supported();
                } catch (UnsatisfiedLinkError | UnsupportedOperationException e) {
                    System.err.println("[CrystalGraphics Natives] No desktop library: " + e.getMessage());
                }
            }
        }
        return available;
    }

    private static native boolean supported();

    static native long sequence();

    static native String[] formats();

    static native byte[] read(String format);

    static native boolean write(String[] formats, byte[][] data);

    static native boolean watch(long window, DesktopDrag.Bridge bridge);

    static native void unwatch(long window);

    static native byte[] dragged(long target, String format);

    static native int drag(String[] formats, byte[][] data, int allowed, Runnable during);

    static native byte[] icon(byte[] path, boolean real, int size);

    /** A hidden window of the calling thread's, for tests. */
    static native long testWindow();

    /** What another program dragging {@code formats} to the window would see done: the effect, or -1 unwatched. */
    static native int testDrop(long window, String[] formats, byte[][] data, int x, int y, int allowed);

    /**
     * Moves this process to a window station of its own, whose clipboard nothing else sees, and returns its name.
     * For tests, before this thread has made a window; {@code null} where it couldn't.
     */
    static native String isolate();

    /** The name of the window station this process is on. */
    static native String station();
}
