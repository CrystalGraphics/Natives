package com.crystalgraphics.media.ffmpeg;

/**
 * One compressed piece of one track. Keep a few and reuse them: {@link FfDemuxer#read} fills one again.
 *
 * <pre>{@code
 * FfPacket packet = new FfPacket();
 * while (file.read(packet)) queue(packet.stream(), packet);
 * packet.close();
 * }</pre>
 *
 * <p>Times are microseconds, {@link FfDemuxer#NO_TIME} where the file gives none. Not thread safe, though it may be
 * handed from the reading thread to a decoding one.</p>
 */
public final class FfPacket implements AutoCloseable {

    private final long[] info = new long[6];
    private long handle;

    public FfPacket() {
        Ffmpeg.load();
        handle = nNew();
        if (handle == 0) throw new OutOfMemoryError("A media packet");
    }

    void refresh() {
        nInfo(handle, info);
    }

    public int stream() {
        return (int) info[0];
    }

    /** When what it holds is shown. */
    public long pts() {
        return info[1];
    }

    /** When it is decoded, which orders packets of a video with frames that reference later ones. */
    public long dts() {
        return info[2];
    }

    public long duration() {
        return info[3];
    }

    public int size() {
        return (int) info[4];
    }

    public boolean isKey() {
        return info[5] != 0;
    }

    /** Copies its bytes, {@link #size()} of them: a subtitle's text, say. */
    public void data(byte[] into) {
        if (into.length < size()) throw new IllegalArgumentException("The array holds " + into.length + " of " + size());
        nData(handle(), into);
    }

    long handle() {
        if (handle == 0) throw new IllegalStateException("The packet is closed");
        return handle;
    }

    /**
     * Gives the decoder this packet is sent to new codec setup, as {@link FfDemuxer#codecData} gives it, from this
     * packet on. For a stream that changes size part way, where the setup is beside the packets and not in them.
     *
     * <pre>{@code
     * if (FfPacket.canSetUp() && packet.isKey()) packet.setup(other.codecData(video));
     * }</pre>
     */
    public void setup(byte[] codecData) {
        nSetup(handle, codecData);
    }

    /** Whether the loaded library has {@link #setup}: one built before it has not. */
    public static boolean canSetUp() {
        try (FfPacket packet = new FfPacket()) {
            packet.setup(new byte[1]);
            return true;
        } catch (UnsatisfiedLinkError e) {
            return false;
        }
    }

    @Override
    public void close() {
        if (handle == 0) return;
        nFree(handle);
        handle = 0;
    }

    private static native long nNew();

    private static native void nInfo(long handle, long[] out);

    private static native void nData(long handle, byte[] out);

    private static native void nSetup(long handle, byte[] codecData);

    private static native void nFree(long handle);
}
