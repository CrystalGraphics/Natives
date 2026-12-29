package com.crystalgraphics.desktop;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Map;

/**
 * The operating system's clipboard, read and written natively: every format another program puts there, not only the
 * text a Java window toolkit can reach. A format is a MIME name and its bytes; the library translates it to and from
 * what each system calls it (on Windows {@code text/html} is "HTML Format" and {@code text/uri-list} a file drop).
 *
 * <p>It stands alone: any Java program with this module can use it, with no engine and no window toolkit.</p>
 *
 * <pre>{@code
 * if (DesktopClipboard.isAvailable() && DesktopClipboard.formats().contains(DesktopClipboard.PNG)) {
 *     byte[] png = DesktopClipboard.read(DesktopClipboard.PNG);    // a screenshot someone copied
 * }
 * }</pre>
 *
 * <p>A write replaces what was there, with every form at once, so each program takes the one it understands:</p>
 *
 * <pre>{@code
 * Map<String, byte[]> forms = new LinkedHashMap<>();               // the best form first
 * forms.put(DesktopClipboard.HTML, "<b>Five</b> fangs".getBytes(StandardCharsets.UTF_8));
 * forms.put(DesktopClipboard.TEXT, "Five fangs".getBytes(StandardCharsets.UTF_8));
 * DesktopClipboard.write(forms);
 * }</pre>
 *
 * <p>Any name with a slash in it is carried as a format of its own, for a program's private data:</p>
 *
 * <pre>{@code
 * DesktopClipboard.write(Collections.singletonMap("application/x-mymod-recipe", json));
 * }</pre>
 *
 * <ul>
 *   <li>Call it on the thread that pumps the window's events: another program waits on that thread when it takes
 *       the clipboard over.</li>
 *   <li>Another program can hold the clipboard. A read then answers nothing and a write {@code false}.</li>
 *   <li>Nothing over 256 MiB is read.</li>
 *   <li>Windows, macOS and X11 (a Wayland session through XWayland); with no display, or
 *       {@code -Dcrystal.desktop=false}, {@link #isAvailable()} is {@code false} and every call does nothing.</li>
 *   <li>On X11 what was written is handed to the session's clipboard manager as the program exits; with no
 *       manager it goes with the program.</li>
 *   <li>On X11 an owner that doesn't answer is waited on for 250 ms by {@link #formats()} and a second by
 *       {@link #read}, once per content.</li>
 *   <li>Inside CrystalGraphics call {@code CgClipboard}, which uses this where it can and works where it can't.</li>
 * </ul>
 */
public final class DesktopClipboard {

    /** UTF-8, with {@code \n} between lines on every system. */
    public static final String TEXT = "text/plain";
    /** A UTF-8 HTML fragment. */
    public static final String HTML = "text/html";
    /** A PNG file's bytes. */
    public static final String PNG = "image/png";
    public static final String SVG = "image/svg+xml";
    /** Files and folders, as {@code file:} URIs, one a line. */
    public static final String FILES = "text/uri-list";
    /**
     * A picture's pixels: width and height as little-endian ints, then RGBA rows from the top. Write it beside
     * {@link #PNG}, for the programs that take no PNG.
     */
    public static final String BITMAP = "image/x-cg-bitmap";
    /** Present where the {@link #FILES} were cut and should be moved. Its bytes are empty. */
    public static final String CUT = "application/x-cg-cut";

    private DesktopClipboard() {
    }

    public static boolean isAvailable() {
        return NativeDesktop.available();
    }

    /** A number that changes whenever the clipboard's content does. */
    public static long sequence() {
        return isAvailable() ? NativeDesktop.sequence() : 0;
    }

    /** What the clipboard holds, without reading any of it. */
    public static List<String> formats() {
        if (!isAvailable()) return new ArrayList<>();
        String[] formats = NativeDesktop.formats();
        return formats == null ? new ArrayList<String>() : new ArrayList<>(Arrays.asList(formats));
    }

    /** The clipboard's content in {@code format}, or {@code null} where it has none. */
    public static byte[] read(String format) {
        return isAvailable() ? NativeDesktop.read(format) : null;
    }

    /** Replaces the clipboard with {@code forms}, the best first. An empty map clears it. */
    public static boolean write(Map<String, byte[]> forms) {
        if (!isAvailable()) return false;
        String[] formats = new String[forms.size()];
        byte[][] data = new byte[forms.size()][];
        int i = 0;
        for (Map.Entry<String, byte[]> form : forms.entrySet()) {
            formats[i] = form.getKey();
            data[i++] = form.getValue();
        }
        boolean written = NativeDesktop.write(formats, data);
        if (written) keepAtExit();
        return written;
    }

    private static boolean keeping;

    // X11 asks the writer for the content at every paste, so it has to be handed on before the process goes
    private static synchronized void keepAtExit() {
        if (keeping) return;
        keeping = true;
        Runtime.getRuntime().addShutdownHook(new Thread(NativeDesktop::persist, "crystal-clipboard-keep"));
    }
}
