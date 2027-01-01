package com.crystalgraphics.media.dav1d;

import com.crystalgraphics.natives.NativeLibrary;

/**
 * The AV1 decoder's native library, which every codec that reads AV1 links against, so load it before them.
 *
 * <pre>{@code
 * Dav1d.LIBRARY.useFile(downloaded);   // only where the jar doesn't carry it
 * Dav1d.LIBRARY.ensureLoaded();
 * }</pre>
 */
public final class Dav1d {

    public static final NativeLibrary LIBRARY = new NativeLibrary("crystal_dav1d", Dav1d.class);

    private Dav1d() {
    }
}
