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

    static native boolean watch(long window, long display, DesktopDrag.Bridge bridge);

    /** X11's: the connection {@link #testWindow} is on, and reading it as its toolkit would. */
    static native long testDisplay();

    static native void testEvents();

    static native void unwatch(long window);

    static native byte[] dragged(long target, String format);

    static native int drag(String[] formats, byte[][] data, int allowed, Runnable during);

    static native byte[] icon(byte[] path, boolean real, int size);

    /** Hands queued drags to their targets. X11's; nothing elsewhere. */
    static native void pump();

    /** Gives the clipboard to the system's manager before the process goes. X11's; nothing elsewhere. */
    static native void persist();

    // X11's tests: a second connection standing for another program, and the pointer.

    static native long testPeer();

    static native String[] testPeerTargets(long peer);

    static native byte[] testPeerRead(long peer, String target);

    static native boolean testPeerWrite(long peer, String[] formats, byte[][] data);

    static native void testPeerHang(long peer, int ms);

    static native boolean testPointer(long window, int x, int y, int button);

    static native boolean mediaShow(long window, byte[] title, byte[] artist, boolean playing, double position,
                                    double duration);

    static native boolean mediaArtwork(long window, byte[] image);

    static native void mediaClear();

    static native boolean keepAwake(int level);

    static native void alert();

    static native void pinSound(boolean pinned);

    /** A press's button and position, or null. */
    static native double[] mediaPoll();

    static native boolean dialogSupported();

    /** The calling thread, for {@link #answerDialog}. */
    static native long dialogThread();

    /** Blocks until answered. {@code text} is the title, the folder, then each filter's name and patterns. */
    static native byte[][] dialog(long window, byte[][] text, boolean folders, boolean many);

    static native boolean answerDialog(long thread, boolean accept);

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
