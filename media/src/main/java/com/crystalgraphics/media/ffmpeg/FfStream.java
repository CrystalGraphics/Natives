package com.crystalgraphics.media.ffmpeg;

/**
 * One track of an open file, from {@link FfDemuxer#streams()}. Times are microseconds, {@link FfDemuxer#NO_TIME}
 * where the file does not say.
 */
public final class FfStream {

    /** An attachment is a file carried whole, such as a subtitle font: see {@link FfDemuxer#codecData}. */
    public enum Type { VIDEO, AUDIO, SUBTITLE, OTHER, ATTACHMENT }

    private final int index;
    private final long[] info;
    private final String codec, language, title;

    FfStream(int index, long[] info, String codec, String language, String title) {
        this.index = index;
        this.info = info;
        this.codec = codec;
        this.language = language;
        this.title = title;
    }

    public int index() {
        return index;
    }

    public Type type() {
        return Type.values()[(int) info[0]];
    }

    /** FFmpeg's name: {@code h264}, {@code opus}, {@code subrip}. */
    public String codec() {
        return codec;
    }

    /** False for a codec this build has no decoder for. */
    public boolean decodable() {
        return info[15] != 0;
    }

    public int width() {
        return (int) info[1];
    }

    public int height() {
        return (int) info[2];
    }

    /** Frames a second on average, 0 where unknown. A variable-rate video is timed by each frame's own time. */
    public double frameRate() {
        return info[4] == 0 ? 0 : (double) info[3] / info[4];
    }

    public int sampleRate() {
        return (int) info[5];
    }

    public int channels() {
        return (int) info[6];
    }

    public long duration() {
        return info[7];
    }

    public long startTime() {
        return info[8];
    }

    /** The frames the file says it holds, 0 where it does not. */
    public long frames() {
        return info[9];
    }

    public boolean isDefault() {
        return info[10] != 0;
    }

    /** A picture attached to a sound file, such as a cover: one packet, not a video to play. */
    public boolean isAttachedPicture() {
        return info[11] != 0;
    }

    /** How far to turn the picture clockwise to show it: 0, 90, 180 or 270. */
    public int rotation() {
        return (int) info[12];
    }

    /** How much wider a pixel is than it is tall, 1 for square. */
    public double pixelAspect() {
        return info[13] <= 0 || info[14] <= 0 ? 1 : (double) info[13] / info[14];
    }

    /** As tagged, such as {@code eng}; empty where it is not. */
    public String language() {
        return language;
    }

    public String title() {
        return title;
    }

    @Override
    public String toString() {
        return index + " " + type() + " " + codec;
    }
}
