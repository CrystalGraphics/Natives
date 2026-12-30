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
 *   <li>{@code size} is the pixels wanted, and what comes back may be bigger or smaller, so scale it. Windows answers
 *       the icon's own picture of that size, or its next bigger one; macOS and Linux keep fewer sizes.</li>
 *   <li>A type the system knows nothing of answers its blank page, or null on Linux.</li>
 *   <li>It can take milliseconds, and longer on a network drive: call it off the frame thread.</li>
 *   <li>Null where {@link #isAvailable()} is false, or the system has no answer. Windows, macOS and Linux.</li>
 *   <li>Linux draws from the desktop's icon theme, needs no native library, and has no per-file pictures.</li>
 * </ul>
 */
public final class DesktopIcons {

    /**
     * A picture: RGBA rows from the top, alpha not premultiplied; or, from a Linux theme drawn in SVG, the file's
     * bytes in {@link #svg} and no pixels.
     */
    public static final class Picture {
        public final int width;
        public final int height;
        public final byte[] rgba;
        public final byte[] svg;

        public Picture(int width, int height, byte[] rgba) {
            this(width, height, rgba, null);
        }

        private Picture(int width, int height, byte[] rgba, byte[] svg) {
            this.width = width;
            this.height = height;
            this.rgba = rgba;
            this.svg = svg;
        }

        static Picture svg(int size, byte[] svg) {
            return new Picture(size, size, null, svg);
        }
    }

    private static final boolean LINUX = System.getProperty("os.name").startsWith("Linux");
    private static LinuxIcons linux;

    private DesktopIcons() {
    }

    public static boolean isAvailable() {
        return LINUX || NativeDesktop.available();
    }

    private static synchronized LinuxIcons linux() {
        if (linux == null) linux = LinuxIcons.ofThisDesktop();
        return linux;
    }

    /** @param extension without its dot, {@code ""} for a file with none */
    public static Picture forExtension(String extension, int size) {
        if (LINUX) return linux().picture(extension, size);
        return picture(extension.isEmpty() ? "file" : "file." + extension, false, size);
    }

    public static Picture forFile(String path, int size) {
        if (LINUX) return forExtension(path.substring(path.lastIndexOf('.') + 1), size);
        return picture(path, true, size);
    }

    /** One at a time: the Windows shell fails most of several first asks made at once. */
    private static synchronized Picture picture(String path, boolean real, int size) {
        if (!isAvailable()) return null;
        byte[] bytes = NativeDesktop.icon(path.getBytes(StandardCharsets.UTF_8), real, size);
        if (bytes == null) return null;
        ByteBuffer header = ByteBuffer.wrap(bytes, 0, 8).order(ByteOrder.LITTLE_ENDIAN);
        return new Picture(header.getInt(), header.getInt(), Arrays.copyOfRange(bytes, 8, bytes.length));
    }
}
