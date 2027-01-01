package com.crystalgraphics.desktop;

/**
 * The operating system's own sounds: its alert, on Windows the Default Beep a blocking dialog plays, and on Windows the
 * pair PowerToys plays as a window is pinned and unpinned.
 *
 * <pre>{@code
 * DesktopAlert.play();
 * DesktopAlert.pin(true);    // pinned; false for unpinned
 * }</pre>
 *
 * <ul>
 *   <li>Silent where the library doesn't load, and on a Linux desktop that mutes the X11 bell.</li>
 *   <li>{@link #pin} plays nothing off Windows and answers false, for the caller to play its own.</li>
 *   <li>Any thread. It returns at once.</li>
 * </ul>
 */
public final class DesktopAlert {

    private DesktopAlert() {
    }

    public static void play() {
        if (NativeDesktop.available()) NativeDesktop.alert();
    }

    /** Asked of the library on Windows alone, so the other systems' builds need no such call. */
    private static final boolean WINDOWS = System.getProperty("os.name", "").startsWith("Windows");

    /** Whether the system has a sound for it, which is then playing. */
    public static boolean pin(boolean pinned) {
        if (!WINDOWS || !NativeDesktop.available()) return false;
        NativeDesktop.pinSound(pinned);
        return true;
    }
}
