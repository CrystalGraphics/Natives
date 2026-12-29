package com.crystalgraphics;

import com.crystalgraphics.natives.NativeLibrary;

import java.io.File;

/**
 * Loads the FreeType + MSDFgen + HarfBuzz library. Every binding calls it before its first native call.
 *
 * <pre>
 * NativeLoader.ensureLoaded();
 * </pre>
 *
 * <p>A jar that doesn't carry the library hands it a file first, with {@link #useFile}. See {@link NativeLibrary}
 * for the search.</p>
 */
public final class NativeLoader {

    private static final NativeLibrary LIBRARY =
            new NativeLibrary("freetype_msdfgen_harfbuzz_jni", NativeLoader.class);

    private NativeLoader() {
    }

    /** Loads from {@code file} before looking anywhere else; call before the first binding is used. */
    public static void useFile(File file) {
        LIBRARY.useFile(file);
    }

    /** @throws UnsatisfiedLinkError if the library is nowhere it looks */
    public static void ensureLoaded() {
        LIBRARY.ensureLoaded();
    }

    public static boolean isLoaded() {
        return LIBRARY.isLoaded();
    }

    /** {@code <os>-<arch>}, such as {@code windows-x64}. */
    public static String getPlatformIdentifier() {
        return NativeLibrary.platform();
    }

    public static String getLibraryFileName() {
        return LIBRARY.fileName();
    }

    /** {@code windows}, {@code linux} or {@code macos}. */
    public static String detectOS() {
        return NativeLibrary.os();
    }

    /** {@code x64} or {@code aarch64}. */
    public static String detectArch() {
        return NativeLibrary.arch();
    }
}
