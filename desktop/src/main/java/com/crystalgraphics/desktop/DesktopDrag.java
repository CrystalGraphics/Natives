package com.crystalgraphics.desktop;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Map;

/**
 * Drag and drop between a window of yours and other programs, natively, in the formats of {@link DesktopClipboard}:
 * {@link #watch} takes what they drop on the window, and {@link #start} drags content out of it.
 *
 * <p>Taking drops, with the window's native handle ({@code HWND} on Windows):</p>
 *
 * <pre>{@code
 * DesktopDrag.watch(hwnd, new DesktopDrag.Target() {
 *     public int over(DesktopDrag.Incoming drag) {
 *         return drag.formats().contains(DesktopClipboard.FILES) ? DesktopDrag.COPY : DesktopDrag.NONE;
 *     }
 *
 *     public int drop(DesktopDrag.Incoming drag) {
 *         open(drag.read(DesktopClipboard.FILES), drag.x(), drag.y());
 *         return DesktopDrag.COPY;
 *     }
 * });
 * }</pre>
 *
 * <p>On X11 pass the toolkit's {@code Display*} too, since a window's drags reach only the connection that made it; and
 * there is no system loop that calls a window back, so hand the drags over once a frame:</p>
 *
 * <pre>{@code
 * DesktopDrag.watch(glfwGetX11Window(window), glfwGetX11Display(), target);
 *
 * glfwPollEvents();
 * DesktopDrag.pump();     // the Target's methods run in here
 * }</pre>
 *
 * <p>Dragging out, when the user has pressed and moved on something that can leave:</p>
 *
 * <pre>{@code
 * Map<String, byte[]> forms = new LinkedHashMap<>();
 * forms.put(DesktopClipboard.FILES, "file:///C:/shots/wolf.png\r\n".getBytes(StandardCharsets.UTF_8));
 * int done = DesktopDrag.start(forms, DesktopDrag.COPY, this::drawFrame);
 * }</pre>
 *
 * <ul>
 *   <li>Call them all on the thread that pumps the window's events.</li>
 *   <li>{@link #start} returns when the user lets go. Its {@code during} is how the window keeps drawing.</li>
 *   <li>An {@link Incoming} is good only inside the call it was handed to.</li>
 *   <li>What a target refuses goes to whoever took the window's drops before it, and files to a window that
 *       asked for {@code WM_DROPFILES}.</li>
 *   <li>On X11 Escape cancels a drag, Shift asks for a move and Control with Shift for a link; a window's own
 *       toolkit hears no drops while it is watched.</li>
 *   <li>Windows and X11 (a native Wayland program is out of reach of an X11 window); elsewhere {@link #watch}
 *       answers {@code false} and {@link #start} {@link #NONE}.</li>
 * </ul>
 */
public final class DesktopDrag {

    public static final int NONE = 0;
    public static final int COPY = 1;
    public static final int MOVE = 2;
    public static final int LINK = 4;

    /** Bits of {@link Incoming#keys()}. */
    public static final int SHIFT = 4;
    public static final int CONTROL = 8;
    public static final int ALT = 32;

    private DesktopDrag() {
    }

    /** A window's answer to what another program drags over it. */
    public interface Target {
        /**
         * The pointer came in or moved: the effect a drop here would have, or {@link #NONE}. Asked again several times a
         * second while the pointer rests, so answer cheaply; the last answer is what a drop is held to.
         */
        int over(Incoming drag);

        /** The drop, answering what was done. */
        int drop(Incoming drag);

        /** The drag left, or was dropped somewhere this refused. */
        default void leave() {
        }
    }

    /** What is dragged, and where it is. */
    public static final class Incoming {
        private final long target;
        private final List<String> formats;
        private final int x, y, allowed, keys;

        private Incoming(long target, String[] formats, int x, int y, int allowed, int keys) {
            this.target = target;
            this.formats = new ArrayList<>(Arrays.asList(formats));
            this.x = x;
            this.y = y;
            this.allowed = allowed;
            this.keys = keys;
        }

        public List<String> formats() {
            return formats;
        }

        /** The content in {@code format}, or {@code null}. Some programs make it only once it's dropped. */
        public byte[] read(String format) {
            return NativeDesktop.dragged(target, format);
        }

        /** From the left of the window's client area, in its pixels. */
        public int x() {
            return x;
        }

        public int y() {
            return y;
        }

        /** The effects the other program allows. */
        public int allowed() {
            return allowed;
        }

        public int keys() {
            return keys;
        }
    }

    /** What the library calls. */
    static final class Bridge {
        private final Target target;

        Bridge(Target target) {
            this.target = target;
        }

        int over(long from, String[] formats, int x, int y, int allowed, int keys) {
            return target.over(new Incoming(from, formats, x, y, allowed, keys));
        }

        int drop(long from, String[] formats, int x, int y, int allowed, int keys) {
            return target.drop(new Incoming(from, formats, x, y, allowed, keys));
        }

        void leave() {
            target.leave();
        }
    }

    /** Takes the drops on {@code window} until {@link #unwatch}; {@code false} where it couldn't. */
    public static boolean watch(long window, Target target) {
        return watch(window, 0, target);
    }

    /**
     * As {@link #watch(long, Target)}, with the {@code Display*} of the connection that made the window: needed on X11,
     * ignored elsewhere.
     */
    public static boolean watch(long window, long display, Target target) {
        return DesktopClipboard.isAvailable() && NativeDesktop.watch(window, display, new Bridge(target));
    }

    /** Gives the window's drops back. Call it before the window goes. */
    public static void unwatch(long window) {
        if (DesktopClipboard.isAvailable()) NativeDesktop.unwatch(window);
    }

    /** Calls the watching targets with what has arrived. Once a frame; it costs nothing with no drag. */
    public static void pump() {
        if (DesktopClipboard.isAvailable()) NativeDesktop.pump();
    }

    /** Drags {@code forms} out, the best first, and answers what the receiver did with them. */
    public static int start(Map<String, byte[]> forms, int allowed, Runnable during) {
        if (!DesktopClipboard.isAvailable() || forms.isEmpty()) return NONE;
        String[] formats = new String[forms.size()];
        byte[][] data = new byte[forms.size()][];
        int i = 0;
        for (Map.Entry<String, byte[]> form : forms.entrySet()) {
            formats[i] = form.getKey();
            data[i++] = form.getValue();
        }
        return NativeDesktop.drag(formats, data, allowed, during);
    }
}
