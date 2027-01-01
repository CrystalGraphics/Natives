package com.crystalgraphics.media.ffmpeg;

import com.crystalgraphics.media.dav1d.Dav1d;
import com.crystalgraphics.natives.NativeLibrary;

/**
 * Loads FFmpeg and the shim over it, in the order each needs the one before. Opening a {@link FfDemuxer} does it for
 * you; call it yourself to fail early.
 *
 * <pre>{@code
 * Ffmpeg.load();   // UnsatisfiedLinkError naming where a library was looked for
 * }</pre>
 *
 * <p>FFmpeg is LGPL 2.1 or later, built by {@code media/ffmpeg/build.sh} as libraries of their own, named so they
 * never meet another copy in the process. A library of yours replaces one through {@link NativeLibrary#useFile}.</p>
 */
public final class Ffmpeg {

    public static final NativeLibrary AVUTIL = new NativeLibrary("avutil_crystal-61", Ffmpeg.class);
    public static final NativeLibrary SWRESAMPLE = new NativeLibrary("swresample_crystal-7", Ffmpeg.class);
    public static final NativeLibrary AVCODEC = new NativeLibrary("avcodec_crystal-63", Ffmpeg.class);
    public static final NativeLibrary AVFORMAT = new NativeLibrary("avformat_crystal-63", Ffmpeg.class);
    public static final NativeLibrary SHIM = new NativeLibrary("crystal_ffmpeg", Ffmpeg.class);

    private Ffmpeg() {
    }

    public static void load() {
        Dav1d.LIBRARY.ensureLoaded();
        AVUTIL.ensureLoaded();
        SWRESAMPLE.ensureLoaded();
        AVCODEC.ensureLoaded();
        AVFORMAT.ensureLoaded();
        SHIM.ensureLoaded();
    }
}
