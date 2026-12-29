package com.crystalgraphics.desktop;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * The operating system's own open dialog, the one its file manager shows.
 *
 * <pre>{@code
 * DesktopFileDialog dialog = new DesktopFileDialog("Open File", "C:\\Users\\sam", false, true,
 *         new String[] {"Pictures", "*.png;*.jpg"});
 * new Thread(() -> {
 *     List<String> paths = dialog.show(window);   // empty when cancelled
 * }).start();
 * }</pre>
 *
 * <ul>
 *   <li>{@link #show} holds its thread until the dialog is answered: give it a thread of its own, one per dialog, never
 *       the window's.</li>
 *   <li>It picks files or folders, never both: the system's dialog can't.</li>
 *   <li>{@code filters} are pairs of name and patterns, ignored for folders.</li>
 *   <li>Windows' {@code IFileOpenDialog}, macOS' {@code NSOpenPanel}, or on Linux the XDG portal's chooser, where a
 *       session runs one: {@link #isAvailable()} says.</li>
 *   <li>macOS has no list of types to pick from, so every filter's files are allowed at once; {@code window} is
 *       ignored there, and the panel is a sheet on the program's key window.</li>
 * </ul>
 */
public final class DesktopFileDialog {

    private final String[] text;
    private final boolean folders;
    private final boolean many;
    private volatile long thread;
    private volatile boolean closed;

    /** @param title null for the system's own; {@code folder} is where it opens, null for wherever the system likes */
    public DesktopFileDialog(String title, String folder, boolean folders, boolean many, String... filters) {
        this.text = new String[2 + filters.length];
        text[0] = title == null ? "" : title;
        text[1] = folder == null ? "" : folder;
        System.arraycopy(filters, 0, text, 2, filters.length);
        this.folders = folders;
        this.many = many;
    }

    public static boolean isAvailable() {
        return NativeDesktop.available() && NativeDesktop.dialogSupported();
    }

    /** Over {@code window}, the operating system's handle, or on its own for 0. */
    public List<String> show(long window) {
        List<String> paths = new ArrayList<>();
        if (!isAvailable()) return paths;
        thread = NativeDesktop.dialogThread();
        try {
            if (closed) return paths;
            byte[][] bytes = new byte[text.length][];
            for (int i = 0; i < text.length; i++) bytes[i] = text[i].getBytes(StandardCharsets.UTF_8);
            byte[][] picked = NativeDesktop.dialog(window, bytes, folders, many);
            if (picked != null) {
                for (byte[] path : picked) paths.add(new String(path, StandardCharsets.UTF_8));
            }
            return paths;
        } finally {
            thread = 0;
        }
    }

    /** Cancels it from any thread, whether it shows yet or not. Returns at once. */
    public void close() {
        closed = true;
        if (thread == 0 || answer(false)) return;
        // Its window appears a moment after show() begins. Never waited for here: a dialog waits on its owner's thread
        // while it opens, and this may be that thread
        Thread after = new Thread(() -> {
            while (thread != 0 && !answer(false)) {
                try {
                    Thread.sleep(10);
                } catch (InterruptedException e) {
                    return;
                }
            }
        }, "crystal-dialog-close");
        after.setDaemon(true);
        after.start();
    }

    /** For tests: presses its button, false while there is no window to press. */
    boolean answer(boolean accept) {
        long showing = thread;
        return showing != 0 && NativeDesktop.answerDialog(showing, accept);
    }
}
