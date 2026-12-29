package com.crystalgraphics.natives;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Arrays;

/**
 * One native library a jar carries, found, unpacked and loaded once.
 *
 * <pre>
 * private static final NativeLibrary LIBRARY =
 *         new NativeLibrary("crystal_desktop", Desktop.class);
 *
 * LIBRARY.ensureLoaded();   // before the first native call
 * </pre>
 *
 * <p>It is looked for in the jar of the class given, under {@code /natives/<platform>/}, then on
 * {@code java.library.path}. From a jar it is unpacked into the temp folder, one copy for each content, shared by every
 * run. A library the jar doesn't carry, such as one an application downloads, is handed over first:</p>
 *
 * <pre>
 * LIBRARY.useFile(downloaded);
 * LIBRARY.ensureLoaded();
 * </pre>
 *
 * <ul>
 *   <li>{@link #ensureLoaded()} throws {@link UnsatisfiedLinkError} naming every place it looked, each time it's
 *       called until one of them has the library.</li>
 *   <li>Safe from any thread.</li>
 * </ul>
 */
public final class NativeLibrary {

    private static final String LOG_PREFIX = "[CrystalGraphics Natives] ";

    private final String name;
    private final Class<?> anchor;
    private volatile boolean loaded;
    private File given;

    public NativeLibrary(String name, Class<?> anchor) {
        this.name = name;
        this.anchor = anchor;
    }

    /** Loads from {@code file} before looking anywhere else. Does nothing once the library is loaded. */
    public synchronized void useFile(File file) {
        given = file;
    }

    public synchronized void ensureLoaded() {
        if (loaded) return;
        Throwable error = null;
        if (given != null && given.exists()) {
            try {
                System.load(given.getAbsolutePath());
                loaded = true;
                System.err.println(LOG_PREFIX + "Loaded " + given.getAbsolutePath());
                return;
            } catch (UnsatisfiedLinkError e) {
                error = e;
            }
        }
        try {
            loadFromClasspath();
            loaded = true;
            return;
        } catch (UnsatisfiedLinkError | IOException e) {
            // Why a file that was handed over failed says more than the jar not having one
            if (error == null) error = e;
        }
        try {
            System.loadLibrary(name);
            loaded = true;
            System.err.println(LOG_PREFIX + "Loaded " + name + " from java.library.path");
            return;
        } catch (UnsatisfiedLinkError e) {
            // The jar's failure says more than this one
            if (error == null) error = e;
        }
        throw new UnsatisfiedLinkError("Failed to load the native library '" + name + "' for " + platform()
                + ". Looked in: the file given, " + (given != null ? given : "(none)")
                + "; the jar, " + resource() + "; java.library.path=" + System.getProperty("java.library.path")
                + ". Last error: " + error.getMessage());
    }

    public boolean isLoaded() {
        return loaded;
    }

    /** Where the library sits in the jar. */
    public String resource() {
        return "/natives/" + platform() + "/" + fileName();
    }

    /** The library's file name on this system. */
    public String fileName() {
        String os = os();
        if (os.equals("windows")) return name + ".dll";
        return "lib" + name + (os.equals("linux") ? ".so" : ".dylib");
    }

    /** {@code <os>-<arch>}, such as {@code windows-x64} or {@code macos-aarch64}. */
    public static String platform() {
        return os() + "-" + arch();
    }

    private void loadFromClasspath() throws IOException {
        InputStream in = anchor.getResourceAsStream(resource());
        if (in == null) throw new UnsatisfiedLinkError("Not in the jar: " + resource());
        byte[] library = read(in);
        File file = extracted(library);
        System.load(file.getAbsolutePath());
        System.err.println(LOG_PREFIX + "Loaded " + file.getAbsolutePath() + " (" + library.length + " bytes)");
    }

    /**
     * The library as a file, in a temp folder named for its contents, so every run shares one copy. Windows can't delete
     * a library while it's loaded, so a copy for each run would stay behind.
     */
    private File extracted(byte[] library) throws IOException {
        Path folder = Files.createDirectories(Paths.get(System.getProperty("java.io.tmpdir"), name, digest(library)));
        Path file = folder.resolve(fileName());
        if (holds(file, library)) return file.toFile();
        // Whole or not there: another run may be looking for it
        Path part = Files.createTempFile(folder, "part", ".tmp");
        try {
            Files.write(part, library);
            Files.move(part, file, StandardCopyOption.REPLACE_EXISTING);
        } catch (IOException e) {
            // Another run put it there first, and has it loaded
            if (!holds(file, library)) throw e;
        } finally {
            Files.deleteIfExists(part);
        }
        return file.toFile();
    }

    private static boolean holds(Path file, byte[] library) throws IOException {
        return Files.isRegularFile(file) && Files.size(file) == library.length && Arrays.equals(Files.readAllBytes(file), library);
    }

    private static String digest(byte[] bytes) throws IOException {
        try {
            StringBuilder out = new StringBuilder();
            for (byte each : MessageDigest.getInstance("SHA-256").digest(bytes)) out.append(String.format("%02x", each));
            return out.substring(0, 16);
        } catch (NoSuchAlgorithmException e) {
            throw new IOException(e);
        }
    }

    private static byte[] read(InputStream in) throws IOException {
        try (InputStream from = in) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[65536];
            for (int count = from.read(buffer); count != -1; count = from.read(buffer)) out.write(buffer, 0, count);
            return out.toByteArray();
        }
    }

    /**
     * Detects the operating system.
     *
     * @return "windows", "linux", or "macos"
     */
    public static String os() {
        String os = System.getProperty("os.name", "").toLowerCase();
        if (os.contains("win")) {
            return "windows";
        }
        if (os.contains("mac") || os.contains("darwin")) {
            return "macos";
        }
        if (os.contains("linux") || os.contains("nux")) {
            return "linux";
        }
        throw new UnsupportedOperationException(
                "Unsupported operating system: " + System.getProperty("os.name"));
    }

    /**
     * Detects the CPU architecture.
     *
     * @return "x64" or "aarch64"
     */
    public static String arch() {
        String arch = System.getProperty("os.arch", "").toLowerCase();
        if (arch.equals("amd64") || arch.equals("x86_64")) {
            return "x64";
        }
        if (arch.equals("aarch64") || arch.equals("arm64")) {
            return "aarch64";
        }
        throw new UnsupportedOperationException(
                "Unsupported architecture: " + System.getProperty("os.arch")
                + ". Supported: x64 (amd64/x86_64), aarch64 (arm64)");
    }
}
