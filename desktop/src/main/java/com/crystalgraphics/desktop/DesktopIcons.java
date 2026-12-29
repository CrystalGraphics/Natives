package com.crystalgraphics.desktop;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

/**
 * The picture the operating system shows for a file, as its file manager would.
 *
 * <p>By extension, for a file that may be anywhere, such as on another computer. Nothing is read:</p>
 *
 * <pre>{@code
 * DesktopIcons.Picture psd = DesktopIcons.forExtension("psd", 32);
 * }</pre>
 *
 * <p>By path, for a file that has a picture of its own, such as a program or a shortcut:</p>
 *
 * <pre>{@code
 * DesktopIcons.Picture game = DesktopIcons.forFile("C:\\Games\\game.exe", 32);
 * }</pre>
 *
 * <ul>
 *   <li>{@code size} is the pixels wanted. The system has its own few sizes, so scale what comes back.</li>
 *   <li>A type the system knows nothing of answers its blank page, not null.</li>
 *   <li>It can take milliseconds, and longer on a network drive: call it off the frame thread.</li>
 *   <li>Null where {@link #isAvailable()} is false, or the system has no answer. Windows only so far.</li>
 * </ul>
 */
public final class DesktopIcons {

    /** A picture: RGBA rows from the top, alpha not premultiplied. */
    public static final class Picture {
        public final int width;
        public final int height;
        public final byte[] rgba;

        public Picture(int width, int height, byte[] rgba) {
            this.width = width;
            this.height = height;
            this.rgba = rgba;
        }
    }

    private DesktopIcons() {
    }

    public static boolean isAvailable() {
        return NativeDesktop.available();
    }

    /** @param extension without its dot, {@code ""} for a file with none */
    public static Picture forExtension(String extension, int size) {
        return picture(extension.isEmpty() ? "file" : "file." + extension, false, size);
    }

    public static Picture forFile(String path, int size) {
        return picture(path, true, size);
    }

    private static Picture picture(String path, boolean real, int size) {
        if (!isAvailable()) return null;
        byte[] bytes = NativeDesktop.icon(path.getBytes(StandardCharsets.UTF_8), real, size);
        if (bytes == null) return null;
        ByteBuffer header = ByteBuffer.wrap(bytes, 0, 8).order(ByteOrder.LITTLE_ENDIAN);
        return new Picture(header.getInt(), header.getInt(), Arrays.copyOfRange(bytes, 8, bytes.length));
    }
}
