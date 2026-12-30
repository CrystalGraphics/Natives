package com.crystalgraphics.media.ffmpeg;

import java.io.IOException;
import java.nio.ByteBuffer;

/**
 * The bytes a {@link FfDemuxer} reads. FFmpeg opens no file or address of its own: everything comes through this.
 *
 * <pre>{@code
 * FfInput input = new FfInput() {
 *     public int read(long position, ByteBuffer into) throws IOException { return channel.read(into, position); }
 *     public long length() { return size; }
 *     public boolean seekable() { return true; }
 * };
 * }</pre>
 */
public interface FfInput {

    /** Fills some of {@code into} from {@code position}; -1 at the end. May block: it is called on the reader's thread. */
    int read(long position, ByteBuffer into) throws IOException;

    /** The size in bytes, or -1 where nobody knows. */
    long length();

    /** False for a stream that can only be read forward. */
    boolean seekable();
}
