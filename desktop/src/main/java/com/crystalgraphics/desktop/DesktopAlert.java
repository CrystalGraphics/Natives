package com.crystalgraphics.desktop;

/**
 * The operating system's alert sound: on Windows the Default Beep, which a dialog that blocks a window plays.
 *
 * <pre>{@code
 * DesktopAlert.play();
 * }</pre>
 *
 * <ul>
 *   <li>Silent where the library doesn't load, and on a Linux desktop that mutes the X11 bell.</li>
 *   <li>Any thread. It returns at once.</li>
 * </ul>
 */
public final class DesktopAlert {

    private DesktopAlert() {
    }

    public static void play() {
        if (NativeDesktop.available()) NativeDesktop.alert();
    }
}
