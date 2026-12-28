package com.crystalgraphics;

import com.crystalgraphics.natives.NativeLibrary;

/**
 * Loads the FreeType + MSDFgen + HarfBuzz library. Every binding calls it before its first native call.
 *
 * <pre>
 * NativeLoader.ensureLoaded();
 * </pre>
 *
 * <p>{@code -Dfreetype.harfbuzz.native.path=<folder>} takes the library from a folder instead of the jar. See
 * {@link NativeLibrary} for the search.</p>
 */
public final class NativeLoader {

    private static final NativeLibrary LIBRARY =
            new NativeLibrary("freetype_msdfgen_harfbuzz_jni", "freetype.harfbuzz.native.path", NativeLoader.class);

    private NativeLoader() {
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
