package com.crystalgraphics;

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
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Unified native library loader for the FreeType + MSDFgen + HarfBuzz JNI binary.
 *
 * <h3>Loading Strategy (waterfall):</h3>
 * <ol>
 *   <li><strong>System property</strong>: {@code -Dfreetype.harfbuzz.native.path=/path/to/dir}</li>
 *   <li><strong>Classpath natives</strong>: the JAR resource under {@code /natives/{platform}/}, unpacked once into the temp
 *       folder and shared by every later run</li>
 *   <li><strong>System library path</strong>: {@code java.library.path} / OS default locations</li>
 * </ol>
 *
 * <h3>Platform Detection:</h3>
 * <p>Automatically detects OS and architecture to load the correct native binary.
 * Supports: Windows x64, Linux x64/aarch64, macOS x64/aarch64 (Apple Silicon).</p>
 *
 * <h3>Thread Safety:</h3>
 * <p>Loading is synchronized and idempotent. Multiple calls to {@link #ensureLoaded()}
 * are safe from any thread.</p>
 */
public final class NativeLoader {

    private static final String LIBRARY_NAME = "freetype_msdfgen_harfbuzz_jni";

    /** Whether the native library has been successfully loaded */
    private static final AtomicBoolean loaded = new AtomicBoolean(false);

    /** Lock object for synchronized loading */
    private static final Object loadLock = new Object();

    /** Stores the first load error for diagnostic purposes */
    private static Throwable loadError = null;

    private NativeLoader() {
    }

    /**
     * Ensures the native library is loaded. Idempotent and thread-safe.
     *
     * @throws UnsatisfiedLinkError if the native library cannot be found or loaded
     *         on any search path
     */
    public static void ensureLoaded() {
        if (loaded.get()) {
            return;
        }
        synchronized (loadLock) {
            if (loaded.get()) {
                return;
            }
            loadNativeLibrary();
        }
    }

    /**
     * Returns whether the native library has been successfully loaded.
     *
     * @return {@code true} if natives are available
     */
    public static boolean isLoaded() {
        return loaded.get();
    }

    /**
     * Returns the platform identifier string used for native library resolution.
     * Format: {@code {os}-{arch}} (e.g., "windows-x64", "linux-aarch64", "macos-aarch64")
     *
     * @return the platform identifier
     */
    public static String getPlatformIdentifier() {
        String os = detectOS();
        String arch = detectArch();
        return os + "-" + arch;
    }

    /**
     * Returns the platform-specific library filename.
     *
     * @return the library filename for the current platform
     */
    public static String getLibraryFileName() {
        String os = detectOS();
        switch (os) {
            case "windows":
                return LIBRARY_NAME + ".dll";
            case "linux":
                return "lib" + LIBRARY_NAME + ".so";
            case "macos":
                return "lib" + LIBRARY_NAME + ".dylib";
            default:
                throw new UnsupportedOperationException("Unsupported OS: " + os);
        }
    }

    private static final String LOG_PREFIX = "[CrystalGraphics NativeLoader] ";

    private static void loadNativeLibrary() {
        String platform = getPlatformIdentifier();
        System.err.println(LOG_PREFIX + "Platform: " + platform);
        System.err.println(LOG_PREFIX + "Library: " + getLibraryFileName());
        System.err.println(LOG_PREFIX + "os.name=" + System.getProperty("os.name")
                + " os.arch=" + System.getProperty("os.arch"));

        // Strategy 1: System property override
        String customPath = System.getProperty("freetype.harfbuzz.native.path");
        if (customPath != null && !customPath.isEmpty()) {
            File libFile = new File(customPath, getLibraryFileName());
            System.err.println(LOG_PREFIX + "Strategy 1: custom path " + libFile.getAbsolutePath()
                    + " exists=" + libFile.exists());
            if (libFile.exists()) {
                try {
                    System.load(libFile.getAbsolutePath());
                    loaded.set(true);
                    System.err.println(LOG_PREFIX + "Loaded via custom path");
                    return;
                } catch (UnsatisfiedLinkError e) {
                    loadError = e;
                    System.err.println(LOG_PREFIX + "Strategy 1 FAILED: " + e.getMessage());
                }
            }
        } else {
            System.err.println(LOG_PREFIX + "Strategy 1: skipped (property not set)");
        }

        // Strategy 2: Extract from classpath (JAR resources)
        try {
            loadFromClasspath();
            loaded.set(true);
            return;
        } catch (UnsatisfiedLinkError e) {
            loadError = e;
            System.err.println(LOG_PREFIX + "Strategy 2 FAILED: " + e.getMessage());
        } catch (IOException e) {
            loadError = e;
            System.err.println(LOG_PREFIX + "Strategy 2 FAILED (IO): " + e.getMessage());
        }

        // Strategy 3: System library path
        try {
            System.err.println(LOG_PREFIX + "Strategy 3: System.loadLibrary('" + LIBRARY_NAME + "')");
            System.loadLibrary(LIBRARY_NAME);
            loaded.set(true);
            System.err.println(LOG_PREFIX + "Loaded via system library path");
            return;
        } catch (UnsatisfiedLinkError e) {
            loadError = e;
            System.err.println(LOG_PREFIX + "Strategy 3 FAILED: " + e.getMessage());
        }

        // All strategies failed
        StringBuilder msg = new StringBuilder();
        msg.append("Failed to load native library '").append(LIBRARY_NAME)
           .append("' for platform '").append(platform).append("'.\n\n");
        msg.append("Attempted loading strategies:\n");
        msg.append("  1. System property 'freetype.harfbuzz.native.path': ");
        msg.append(customPath != null ? customPath : "(not set)").append("\n");
        msg.append("  2. Classpath resource: /natives/").append(platform)
           .append("/").append(getLibraryFileName()).append("\n");
        msg.append("  3. System library path (java.library.path): ")
           .append(System.getProperty("java.library.path")).append("\n\n");
        msg.append("To resolve this, either:\n");
        msg.append("  - Ensure the native binaries are included in your JAR\n");
        msg.append("  - Set -Dfreetype.harfbuzz.native.path=/path/to/natives/").append(platform).append("\n");
        msg.append("  - Install FreeType, MSDFgen, and HarfBuzz development libraries and rebuild\n");

        if (loadError != null) {
            msg.append("\nLast error: ").append(loadError.getMessage());
        }

        throw new UnsatisfiedLinkError(msg.toString());
    }

    private static void loadFromClasspath() throws IOException {
        String platform = getPlatformIdentifier();
        String resourcePath = "/natives/" + platform + "/" + getLibraryFileName();
        System.err.println(LOG_PREFIX + "Strategy 2: classpath resource " + resourcePath);

        InputStream in = NativeLoader.class.getResourceAsStream(resourcePath);
        if (in == null) {
            System.err.println(LOG_PREFIX + "Resource NOT FOUND: " + resourcePath);
            throw new UnsatisfiedLinkError(
                    "Native library not found in classpath: " + resourcePath);
        }
        byte[] library = read(in);
        File file = extracted(library);
        System.err.println(LOG_PREFIX + "Library file: " + file.getAbsolutePath() + " (" + library.length + " bytes)");
        try {
            System.load(file.getAbsolutePath());
            System.err.println(LOG_PREFIX + "System.load() SUCCEEDED");
        } catch (UnsatisfiedLinkError e) {
            System.err.println(LOG_PREFIX + "System.load() FAILED: " + e.getMessage());
            throw e;
        }
    }

    /**
     * The library as a file, in a temp folder named for its contents, so every run shares one copy. Windows can't delete
     * a library while it's loaded, so a copy for each run would stay behind.
     */
    private static File extracted(byte[] library) throws IOException {
        Path folder = Files.createDirectories(Paths.get(System.getProperty("java.io.tmpdir"), LIBRARY_NAME, digest(library)));
        Path file = folder.resolve(getLibraryFileName());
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
    public static String detectOS() {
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
    public static String detectArch() {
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
