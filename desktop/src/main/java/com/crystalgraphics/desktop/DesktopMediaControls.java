package com.crystalgraphics.desktop;

import java.nio.charset.StandardCharsets;

/**
 * The system's media controls for a window: the keyboard's play/pause key, and the card by the volume slider with a
 * title, a picture and a seek bar. Windows' SystemMediaTransportControls, macOS's Now Playing, Linux's MPRIS (the last
 * two untested, and with no picture).
 *
 * <p>{@link #keepAwake} keeps the machine, or its screen, from sleeping while something plays.</p>
 *
 * <p>Show what is playing, then once a frame take what was pressed:</p>
 *
 * <pre>{@code
 * DesktopMediaControls.show(hwnd, "Intro.mp4", "", true, 12.5, 90);
 * DesktopMediaControls.artwork(hwnd, png);      // kept until changed or cleared
 * for (DesktopMediaControls.Press press; (press = DesktopMediaControls.poll()) != null; ) {
 *     if (press.button == DesktopMediaControls.PAUSE) player.pause();
 *     if (press.button == DesktopMediaControls.SEEK) player.seek(press.position);
 * }
 * }</pre>
 *
 * <ul>
 *   <li>Call it from any thread, one at a time.</li>
 *   <li>{@link #show} crosses into another process: call it when something changes, not every frame.</li>
 *   <li>{@link #clear} when nothing is left to control, or the card stays.</li>
 *   <li>The play key arrives as {@link #PLAY} or {@link #PAUSE}, by what was last shown.</li>
 * </ul>
 */
public final class DesktopMediaControls {

    public static final int PLAY = 1;
    public static final int PAUSE = 2;
    public static final int STOP = 3;
    public static final int SEEK = 4;

    public static final int AWAKE_NOT = 0;
    public static final int AWAKE_SYSTEM = 1;
    public static final int AWAKE_DISPLAY = 2;

    public static final class Press {
        public final int button;
        /** Where to, in seconds, for {@link #SEEK}. */
        public final double position;

        private Press(int button, double position) {
            this.button = button;
            this.position = position;
        }
    }

    private DesktopMediaControls() {
    }

    public static boolean isAvailable() {
        return NativeDesktop.available();
    }

    /**
     * @param window   the {@code HWND}
     * @param duration in seconds; 0 or less for no seek bar, as for a live stream
     * @return false where there are no controls to show it on
     */
    public static boolean show(long window, String title, String artist, boolean playing, double position,
                               double duration) {
        return isAvailable() && NativeDesktop.mediaShow(window, title.getBytes(StandardCharsets.UTF_8),
                artist.getBytes(StandardCharsets.UTF_8), playing, position, duration);
    }

    /**
     * The picture on the card: a PNG, JPEG or BMP file, or null for none. It stays as the title changes, so take it away
     * when what plays changes.
     */
    public static boolean artwork(long window, byte[] image) {
        return isAvailable() && NativeDesktop.mediaArtwork(window, image == null ? new byte[0] : image);
    }

    public static void clear() {
        if (isAvailable()) NativeDesktop.mediaClear();
    }

    /**
     * How awake to keep the machine from now: {@link #AWAKE_NOT} as it pleases, {@link #AWAKE_SYSTEM} from sleeping,
     * {@link #AWAKE_DISPLAY} its screen on too. False where the system would not.
     */
    public static boolean keepAwake(int level) {
        return isAvailable() && NativeDesktop.keepAwake(level);
    }

    /** The oldest press not yet taken, or null. */
    public static Press poll() {
        if (!isAvailable()) return null;
        double[] press = NativeDesktop.mediaPoll();
        return press == null ? null : new Press((int) press[0], press[1]);
    }
}
