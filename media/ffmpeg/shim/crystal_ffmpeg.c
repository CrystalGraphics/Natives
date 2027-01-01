/* The narrow JNI surface over FFmpeg: open on a read callback, packets, decode, seek. Handles only; FFmpeg opens
 * nothing itself. Times cross as microseconds, AV_NOPTS_VALUE as Long.MIN_VALUE, which it already is. */
#include <jni.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#ifdef _WIN32
#define COBJMACROS
#include <libavutil/hwcontext_d3d11va.h>
#include "d3d_share.h"
#elif defined(__linux__)
#include <dlfcn.h>
#include <libavutil/hwcontext_vaapi.h>
#endif
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define JNI(type, cls, name) JNIEXPORT type JNICALL Java_com_crystalgraphics_media_ffmpeg_##cls##_##name
#define IO_BUFFER (32 * 1024)
#define PTR(type, handle) ((type *) (intptr_t) (handle))
#define HANDLE(pointer) ((jlong) (intptr_t) (pointer))

typedef struct {
    AVFormatContext *format;
    AVIOContext *io;
    jobject owner;       /* global ref: the FfDemuxer whose pull() fills window */
    jmethodID pull;
    uint8_t *window;
    JNIEnv *env;         /* of the call in progress: the read callback runs on its thread */
    int64_t position, length;
    int failed;          /* a Java exception is pending, so FFmpeg's own error is not the one to report */
} Demuxer;

typedef struct {
    AVCodecContext *context;
    SwrContext *resampler;
    AVChannelLayout from;
    AVRational time_base;
    int from_rate, from_format, rate, channels;
    AVFrame *surface;    /* where a hardware decoder's frames arrive; null for software */
    int hardware;        /* the last frame came from the GPU */
    int shares;          /* its device is the one surfaces are split on */
    int keep;            /* leave GPU frames in surface, for FfSurface to split */
} Decoder;

static void throw_io(JNIEnv *env, const char *what, int error) {
    char text[AV_ERROR_MAX_STRING_SIZE] = "", message[256];
    if ((*env)->ExceptionCheck(env)) return;
    av_strerror(error, text, sizeof text);
    snprintf(message, sizeof message, "%s: %s", what, text);
    (*env)->ThrowNew(env, (*env)->FindClass(env, "java/io/IOException"), message);
}

static int64_t micros(int64_t time, AVRational base) {
    return time == AV_NOPTS_VALUE ? time : av_rescale_q(time, base, AV_TIME_BASE_Q);
}

/* A file's flaws are not the game's log's business: they come back as exceptions */
JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *reserved) {
    av_log_set_level(AV_LOG_FATAL);
    return JNI_VERSION_1_6;
}

/* -- demuxer ------------------------------------------------------------------------------------------------------- */

static int io_read(void *opaque, uint8_t *into, int size) {
    Demuxer *d = opaque;
    JNIEnv *env = d->env;
    if (d->failed) return AVERROR_EXIT;
    int got = (*env)->CallIntMethod(env, d->owner, d->pull, (jlong) d->position, size < IO_BUFFER ? size : IO_BUFFER);
    if ((*env)->ExceptionCheck(env)) {
        d->failed = 1;
        return AVERROR(EIO);
    }
    if (got <= 0) return AVERROR_EOF;
    memcpy(into, d->window, got);
    d->position += got;
    return got;
}

static int64_t io_seek(void *opaque, int64_t offset, int whence) {
    Demuxer *d = opaque;
    if (whence & AVSEEK_SIZE) return d->length < 0 ? AVERROR(ENOSYS) : d->length;
    switch (whence & ~AVSEEK_FORCE) {
        case SEEK_SET: break;
        case SEEK_CUR: offset += d->position; break;
        case SEEK_END:
            if (d->length < 0) return AVERROR(ENOSYS);
            offset += d->length;
            break;
        default: return AVERROR(EINVAL);
    }
    if (offset < 0) return AVERROR(EINVAL);
    return d->position = offset;
}

static void demuxer_free(JNIEnv *env, Demuxer *d) {
    if (d->format) avformat_close_input(&d->format);
    if (d->io) {
        av_freep(&d->io->buffer);
        avio_context_free(&d->io);
    }
    if (d->owner) (*env)->DeleteGlobalRef(env, d->owner);
    free(d);
}

JNI(jlong, FfDemuxer, nOpen)(JNIEnv *env, jclass type, jobject owner, jobject window, jlong length, jboolean seekable,
                             jint maxStreams, jlong maxPixels) {
    Demuxer *d = calloc(1, sizeof *d);
    if (!d) return 0;
    d->env = env;
    d->owner = (*env)->NewGlobalRef(env, owner);
    d->pull = (*env)->GetMethodID(env, (*env)->GetObjectClass(env, owner), "pull", "(JI)I");
    d->window = (*env)->GetDirectBufferAddress(env, window);
    d->length = length;
    uint8_t *buffer = av_malloc(IO_BUFFER);
    d->io = buffer ? avio_alloc_context(buffer, IO_BUFFER, 0, d, io_read, NULL, seekable ? io_seek : NULL) : NULL;
    d->format = avformat_alloc_context();
    if (!d->io || !d->format) {
        if (!d->io) av_free(buffer);
        demuxer_free(env, d);
        throw_io(env, "Out of memory", AVERROR(ENOMEM));
        return 0;
    }
    d->format->pb = d->io;
    d->format->flags |= AVFMT_FLAG_CUSTOM_IO;
    d->format->max_streams = maxStreams < 1 ? 1 : maxStreams > 64 ? 64 : maxStreams;
    /* A stream read once, as segments are: TS would otherwise probe 5 MB of it before giving a packet */
    if (!seekable) {
        d->format->max_analyze_duration = AV_TIME_BASE;
        d->format->probesize = 1 << 20;
    }
    int error = avformat_open_input(&d->format, NULL, NULL, NULL);
    if (error >= 0) {
        /* Probing decodes pictures, so each track's decoder takes the limit too */
        AVDictionary *limits[64] = {0};
        unsigned tracks = d->format->nb_streams;
        for (unsigned i = 0; i < tracks; i++) av_dict_set_int(&limits[i], "max_pixels", maxPixels, 0);
        error = avformat_find_stream_info(d->format, limits);
        for (unsigned i = 0; i < tracks; i++) av_dict_free(&limits[i]);
    }
    if (error < 0 || d->failed) {
        demuxer_free(env, d);
        throw_io(env, "Not a media file that can be read", error);
        return 0;
    }
    return HANDLE(d);
}

/* out: duration, start, bit rate, stream count */
JNI(void, FfDemuxer, nInfo)(JNIEnv *env, jclass type, jlong handle, jlongArray out) {
    AVFormatContext *f = PTR(Demuxer, handle)->format;
    jlong info[4] = {f->duration, f->start_time, f->bit_rate, f->nb_streams};
    (*env)->SetLongArrayRegion(env, out, 0, 4, info);
}

JNI(jstring, FfDemuxer, nFormat)(JNIEnv *env, jclass type, jlong handle) {
    return (*env)->NewStringUTF(env, PTR(Demuxer, handle)->format->iformat->name);
}

/* The order FfStream reads */
JNI(void, FfDemuxer, nStream)(JNIEnv *env, jclass type, jlong handle, jint index, jlongArray out) {
    AVStream *s = PTR(Demuxer, handle)->format->streams[index];
    AVCodecParameters *p = s->codecpar;
    int rotation = 0;
    const AVPacketSideData *matrix = av_packet_side_data_get(p->coded_side_data, p->nb_coded_side_data,
                                                             AV_PKT_DATA_DISPLAYMATRIX);
    if (matrix && matrix->size >= 9 * sizeof(int32_t)) {
        double turn = -av_display_rotation_get((const int32_t *) matrix->data);
        if (!isnan(turn)) rotation = (((int) lround(turn / 90)) % 4 + 4) % 4 * 90;
    }
    jlong info[16] = {
        p->codec_type == AVMEDIA_TYPE_VIDEO ? 0 : p->codec_type == AVMEDIA_TYPE_AUDIO ? 1
            : p->codec_type == AVMEDIA_TYPE_SUBTITLE ? 2 : p->codec_type == AVMEDIA_TYPE_ATTACHMENT ? 4 : 3,
        p->width, p->height, s->avg_frame_rate.num, s->avg_frame_rate.den, p->sample_rate, p->ch_layout.nb_channels,
        micros(s->duration, s->time_base), micros(s->start_time, s->time_base), s->nb_frames,
        (s->disposition & AV_DISPOSITION_DEFAULT) != 0, (s->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0,
        rotation, p->sample_aspect_ratio.num, p->sample_aspect_ratio.den,
        avcodec_find_decoder(p->codec_id) != NULL};
    (*env)->SetLongArrayRegion(env, out, 0, 16, info);
}

JNI(jstring, FfDemuxer, nCodec)(JNIEnv *env, jclass type, jlong handle, jint index) {
    return (*env)->NewStringUTF(env, avcodec_get_name(PTR(Demuxer, handle)->format->streams[index]->codecpar->codec_id));
}

/* A stream's codec private data: an ASS track's header, an attachment's file */
JNI(jbyteArray, FfDemuxer, nExtra)(JNIEnv *env, jclass type, jlong handle, jint index) {
    AVCodecParameters *p = PTR(Demuxer, handle)->format->streams[index]->codecpar;
    jbyteArray out = (*env)->NewByteArray(env, p->extradata_size);
    if (out && p->extradata_size) (*env)->SetByteArrayRegion(env, out, 0, p->extradata_size, (const jbyte *) p->extradata);
    return out;
}

/* A tag as bytes: what a file holds need not be valid UTF-8, which NewStringUTF requires */
JNI(jbyteArray, FfDemuxer, nTag)(JNIEnv *env, jclass type, jlong handle, jint index, jstring key) {
    AVFormatContext *f = PTR(Demuxer, handle)->format;
    const char *name = (*env)->GetStringUTFChars(env, key, NULL);
    if (!name) return NULL;
    AVDictionaryEntry *tag = av_dict_get(index < 0 ? f->metadata : f->streams[index]->metadata, name, NULL, 0);
    (*env)->ReleaseStringUTFChars(env, key, name);
    if (!tag) return NULL;
    jsize size = (jsize) strlen(tag->value);
    jbyteArray out = (*env)->NewByteArray(env, size);
    if (out) (*env)->SetByteArrayRegion(env, out, 0, size, (const jbyte *) tag->value);
    return out;
}

/* Start and end of each chapter, in microseconds */
JNI(jlongArray, FfDemuxer, nChapters)(JNIEnv *env, jclass type, jlong handle) {
    AVFormatContext *f = PTR(Demuxer, handle)->format;
    unsigned count = f->nb_chapters > 1000 ? 1000 : f->nb_chapters;
    jlongArray out = (*env)->NewLongArray(env, count * 2);
    for (unsigned i = 0; out && i < count; i++) {
        AVChapter *c = f->chapters[i];
        jlong times[2] = {micros(c->start, c->time_base), micros(c->end, c->time_base)};
        (*env)->SetLongArrayRegion(env, out, i * 2, 2, times);
    }
    return out;
}

JNI(jbyteArray, FfDemuxer, nChapterTitle)(JNIEnv *env, jclass type, jlong handle, jint index) {
    AVFormatContext *f = PTR(Demuxer, handle)->format;
    if (index < 0 || (unsigned) index >= f->nb_chapters) return NULL;
    AVDictionaryEntry *tag = av_dict_get(f->chapters[index]->metadata, "title", NULL, 0);
    if (!tag) return NULL;
    jsize size = (jsize) strlen(tag->value);
    jbyteArray out = (*env)->NewByteArray(env, size);
    if (out) (*env)->SetByteArrayRegion(env, out, 0, size, (const jbyte *) tag->value);
    return out;
}

/* A cover: the one packet a stream of disposition "attached picture" holds */
JNI(jbyteArray, FfDemuxer, nPicture)(JNIEnv *env, jclass type, jlong handle, jint index) {
    AVFormatContext *f = PTR(Demuxer, handle)->format;
    if (index < 0 || (unsigned) index >= f->nb_streams) return NULL;
    AVPacket *p = &f->streams[index]->attached_pic;
    if (!p->data || p->size <= 0 || p->size > 16 << 20) return NULL;
    jbyteArray out = (*env)->NewByteArray(env, p->size);
    if (out) (*env)->SetByteArrayRegion(env, out, 0, p->size, (const jbyte *) p->data);
    return out;
}

JNI(jboolean, FfDemuxer, nRead)(JNIEnv *env, jclass type, jlong handle, jlong packet) {
    Demuxer *d = PTR(Demuxer, handle);
    AVPacket *into = PTR(AVPacket, packet);
    d->env = env;
    av_packet_unref(into);
    int error = av_read_frame(d->format, into);
    if ((*env)->ExceptionCheck(env)) return 0;
    if (error == AVERROR_EOF) return 0;
    if (error < 0) {
        throw_io(env, "Reading failed", error);
        return 0;
    }
    into->time_base = d->format->streams[into->stream_index]->time_base;
    return 1;
}

JNI(void, FfDemuxer, nSeek)(JNIEnv *env, jclass type, jlong handle, jlong time) {
    Demuxer *d = PTR(Demuxer, handle);
    d->env = env;
    /* A source that ran out, or failed once, is tried again */
    d->failed = 0;
    d->io->error = 0;
    int error = av_seek_frame(d->format, -1, time, AVSEEK_FLAG_BACKWARD);
    if (error < 0) throw_io(env, "Seeking failed", error);
}

JNI(void, FfDemuxer, nClose)(JNIEnv *env, jclass type, jlong handle) {
    Demuxer *d = PTR(Demuxer, handle);
    d->env = env;
    demuxer_free(env, d);
}

/* -- packet -------------------------------------------------------------------------------------------------------- */

JNI(jlong, FfPacket, nNew)(JNIEnv *env, jclass type) {
    return HANDLE(av_packet_alloc());
}

/* out: stream, pts, dts, duration, size, key */
JNI(void, FfPacket, nInfo)(JNIEnv *env, jclass type, jlong handle, jlongArray out) {
    AVPacket *p = PTR(AVPacket, handle);
    jlong info[6] = {p->stream_index, micros(p->pts, p->time_base), micros(p->dts, p->time_base),
                     micros(p->duration, p->time_base), p->size, (p->flags & AV_PKT_FLAG_KEY) != 0};
    (*env)->SetLongArrayRegion(env, out, 0, 6, info);
}

JNI(void, FfPacket, nData)(JNIEnv *env, jclass type, jlong handle, jbyteArray out) {
    AVPacket *p = PTR(AVPacket, handle);
    (*env)->SetByteArrayRegion(env, out, 0, p->size, (const jbyte *) p->data);
}

/* The codec setup that applies from this packet on: how one decoder carries on into another variant of a stream */
JNI(void, FfPacket, nSetup)(JNIEnv *env, jclass type, jlong handle, jbyteArray setup) {
    jsize size = (*env)->GetArrayLength(env, setup);
    uint8_t *into = av_packet_new_side_data(PTR(AVPacket, handle), AV_PKT_DATA_NEW_EXTRADATA, size);
    if (into) (*env)->GetByteArrayRegion(env, setup, 0, size, (jbyte *) into);
}

JNI(void, FfPacket, nFree)(JNIEnv *env, jclass type, jlong handle) {
    AVPacket *p = PTR(AVPacket, handle);
    av_packet_free(&p);
}

/* -- decoder ------------------------------------------------------------------------------------------------------- */

#ifdef __linux__
static void *libva(void) {
    static void *handle;
    if (!handle) handle = dlopen("libva-drm.so.2", RTLD_NOW);
    return handle;
}
#endif

#ifdef _WIN32
static volatile int sharing;   /* set where the engine draws with a context that can take surfaces */

static AVBufferRef *shared_device(void) {
    ID3D11Device *shared = sharing ? cg_device() : NULL;
    AVBufferRef *ref = shared ? av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA) : NULL;
    if (!ref) return NULL;
    AVD3D11VADeviceContext *context = ((AVHWDeviceContext *) ref->data)->hwctx;
    ID3D11Device_AddRef(shared);
    context->device = shared;
    context->lock = cg_lock;
    context->unlock = cg_unlock;
    if (av_hwdevice_ctx_init(ref) < 0) av_buffer_unref(&ref);
    return ref;
}
#endif

/* A device for the first way this build can decode the codec on the GPU. Where there is none, or it cannot be made,
 * the decoder stays a software one; so does a stream the device refuses, which FFmpeg sees to itself. */
static void accelerate(Decoder *d, const AVCodec *codec) {
    const AVCodecHWConfig *config;
    for (int i = 0; (config = avcodec_get_hw_config(codec, i)) != NULL; i++) {
        if (!(config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) continue;
#ifdef __linux__
        /* va_load.c's calls go nowhere without it */
        if (config->device_type == AV_HWDEVICE_TYPE_VAAPI && !libva()) continue;
#endif
        AVBufferRef *device = NULL;
#ifdef _WIN32
        if (config->device_type == AV_HWDEVICE_TYPE_D3D11VA) device = shared_device();
        d->shares = device != NULL;
#endif
        if (!device && av_hwdevice_ctx_create(&device, config->device_type, NULL, NULL, 0) < 0) continue;
        d->surface = av_frame_alloc();
        if (d->surface) d->context->hw_device_ctx = device;
        else av_buffer_unref(&device);
        return;
    }
}

/* H.265 takes a GPU surface or nothing: FFmpeg would otherwise decode it in software where the device refuses. */
static enum AVPixelFormat on_the_gpu(AVCodecContext *context, const enum AVPixelFormat *formats) {
    for (int i = 0; formats[i] != AV_PIX_FMT_NONE; i++)
        if (formats[i] == AV_PIX_FMT_D3D11 || formats[i] == AV_PIX_FMT_VAAPI || formats[i] == AV_PIX_FMT_VIDEOTOOLBOX) {
            return formats[i];
        }
    return AV_PIX_FMT_NONE;
}

#ifdef _WIN32
static int d3d11_takes(const Decoder *d, const GUID *profile, const AVCodecParameters *p, int deep) {
    AVD3D11VADeviceContext *device = ((AVHWDeviceContext *) d->context->hw_device_ctx->data)->hwctx;
    D3D11_VIDEO_DECODER_DESC desc = {*profile, p->width, p->height, deep ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12};
    UINT configs = 0;
    return SUCCEEDED(ID3D11VideoDevice_GetVideoDecoderConfigCount(device->video_device, &desc, &configs)) && configs > 0;
}

/* FFmpeg's av1 decoder has no software half, so it is opened only where the card takes the stream: 8 and 10 bit 4:2:0. */
static int takes_av1(const Decoder *d, const AVCodecParameters *p) {
    static const GUID profile0 = {0xb8be4ccb, 0xcf53, 0x46ba, {0x8d, 0x59, 0xd6, 0xb8, 0xa6, 0xda, 0x5d, 0x2a}};
    const AVPixFmtDescriptor *format = av_pix_fmt_desc_get(p->format);
    if (p->profile > AV_PROFILE_AV1_MAIN || (format && format->comp[0].depth > 10)) return 0;
    return p->width <= 0 || p->height <= 0 || d3d11_takes(d, &profile0, p, format && format->comp[0].depth > 8);
}
#endif

/* Whether the card takes this H.265 stream. A device is made for cards that decode no H.265 too, which otherwise shows
 * at the first frame and fails the whole play. Profiles past Main and Main 10 are left to FFmpeg to try, as is macOS,
 * whose VideoToolbox decodes in software where no hardware does. */
static int takes_h265(const Decoder *d, const AVCodecParameters *p) {
    if (p->width <= 0 || p->height <= 0
            || (p->profile != AV_PROFILE_HEVC_MAIN && p->profile != AV_PROFILE_HEVC_MAIN_10)) return 1;
    int deep = p->profile == AV_PROFILE_HEVC_MAIN_10;
#ifdef _WIN32
    static const GUID main8 = {0x5b11d51b, 0x2f4c, 0x4452, {0xbc, 0xc3, 0x09, 0xf2, 0xa1, 0x16, 0x0c, 0xc0}};
    static const GUID main10 = {0x107af0e0, 0xef1a, 0x4d19, {0xab, 0xa8, 0x67, 0xa1, 0x63, 0x07, 0x3d, 0x13}};
    return d3d11_takes(d, deep ? &main10 : &main8, p, deep);
#elif defined(__linux__)
    VADisplay display = ((AVVAAPIDeviceContext *) ((AVHWDeviceContext *) d->context->hw_device_ctx->data)->hwctx)->display;
    int (*most)(VADisplay) = (int (*)(VADisplay)) dlsym(libva(), "vaMaxNumEntrypoints");
    VAStatus (*query)(VADisplay, VAProfile, VAEntrypoint *, int *) =
            (VAStatus (*)(VADisplay, VAProfile, VAEntrypoint *, int *)) dlsym(libva(), "vaQueryConfigEntrypoints");
    if (!most || !query) return 1;
    VAEntrypoint points[most(display)];
    int count = 0;
    if (query(display, deep ? VAProfileHEVCMain10 : VAProfileHEVCMain, points, &count) != VA_STATUS_SUCCESS) return 0;
    for (int i = 0; i < count; i++) if (points[i] == VAEntrypointVLD) return 1;
    return 0;
#else
    return 1;
#endif
}

static void decoder_free(Decoder *d) {
    avcodec_free_context(&d->context);
    swr_free(&d->resampler);
    av_channel_layout_uninit(&d->from);
    av_frame_free(&d->surface);
    free(d);
}

/* A decoder of one kind into d, in place of any tried before. H.265, and FFmpeg's own AV1, decode on the GPU or fail. */
static int open_decoder(Decoder *d, const AVCodec *codec, const AVStream *s, int threads, int64_t maxPixels, int hardware) {
    avcodec_free_context(&d->context);
    av_frame_free(&d->surface);
    d->shares = 0;
    d->context = avcodec_alloc_context3(codec);
    int error = d->context ? avcodec_parameters_to_context(d->context, s->codecpar) : AVERROR(ENOMEM);
    if (error < 0) return error;
    d->time_base = s->time_base;
    d->context->pkt_timebase = s->time_base;
    d->context->thread_count = threads;
    d->context->max_pixels = maxPixels;
    int gpu_only = codec->id == AV_CODEC_ID_HEVC || !strcmp(codec->name, "av1");
    if (hardware || gpu_only) accelerate(d, codec);
    if (gpu_only) {
        d->context->get_format = on_the_gpu;
        int takes = d->context->hw_device_ctx != NULL;
        if (takes && codec->id == AV_CODEC_ID_HEVC) takes = takes_h265(d, s->codecpar);
#ifdef _WIN32
        if (takes && codec->id == AV_CODEC_ID_AV1) takes = takes_av1(d, s->codecpar);
#endif
        if (!takes) return AVERROR(ENOSYS);
    }
    return avcodec_open2(d->context, codec, NULL);
}

JNI(jlong, FfDecoder, nOpen)(JNIEnv *env, jclass type, jlong demuxer, jint index, jint threads, jlong maxPixels,
                             jint rate, jint channels, jboolean hardware) {
    AVStream *s = PTR(Demuxer, demuxer)->format->streams[index];
    const AVCodec *codec = avcodec_find_decoder(s->codecpar->codec_id);
    if (!codec) {
        throw_io(env, avcodec_get_name(s->codecpar->codec_id), AVERROR_DECODER_NOT_FOUND);
        return 0;
    }
    Decoder *d = calloc(1, sizeof *d);
    if (!d) return 0;
    d->rate = rate;
    d->channels = channels;
    int error = AVERROR(ENOSYS);
#ifdef _WIN32
    const AVCodec *av1 = hardware && codec->id == AV_CODEC_ID_AV1 ? avcodec_find_decoder_by_name("av1") : NULL;
    if (av1) error = open_decoder(d, av1, s, threads, maxPixels, 1);
#endif
    if (error < 0) error = open_decoder(d, codec, s, threads, maxPixels, hardware);
    if (error < 0) {
        decoder_free(d);
        throw_io(env, codec->name, error);
        return 0;
    }
    return HANDLE(d);
}

/* 1 taken, 0 receive first. A null packet starts the drain. */
JNI(jint, FfDecoder, nSend)(JNIEnv *env, jclass type, jlong handle, jlong packet) {
    Decoder *d = PTR(Decoder, handle);
    AVPacket *p = PTR(AVPacket, packet);
    /* Another variant of a stream may count in another timescale */
    if (p && p->time_base.num && av_cmp_q(p->time_base, d->time_base)) {
        av_packet_rescale_ts(p, p->time_base, d->time_base);
        p->time_base = d->time_base;
    }
    int error = avcodec_send_packet(d->context, p);
    if (error == AVERROR(EAGAIN)) return 0;
    /* A damaged packet costs its own frames, not the stream */
    if (error < 0 && error != AVERROR_INVALIDDATA && error != AVERROR_EOF) throw_io(env, "Decoding failed", error);
    return 1;
}

/* 1 a frame, 0 more packets, -1 drained */
JNI(jint, FfDecoder, nReceive)(JNIEnv *env, jclass type, jlong handle, jlong frame) {
    Decoder *d = PTR(Decoder, handle);
    AVFrame *into = PTR(AVFrame, frame), *got = d->surface ? d->surface : into;
    int error = avcodec_receive_frame(d->context, got);
    if (error >= 0 && got != into) {
        const AVPixFmtDescriptor *held = av_pix_fmt_desc_get(got->format);
        d->hardware = held && held->flags & AV_PIX_FMT_FLAG_HWACCEL;
        if (!d->hardware) {
            av_frame_move_ref(into, got);
        } else if (d->keep && d->shares && got->format == AV_PIX_FMT_D3D11) {
            /* Its facts only: got keeps the picture until it is shared */
            error = av_frame_copy_props(into, got);
            into->format = ((AVHWFramesContext *) got->hw_frames_ctx->data)->sw_format;
            into->width = got->width;
            into->height = got->height;
        } else {
            /* Out of GPU memory, as NV12 or P010 */
            error = av_hwframe_transfer_data(into, got, 0);
            if (error >= 0) error = av_frame_copy_props(into, got);
            av_frame_unref(got);
        }
    }
    if (error >= 0) return 1;
    if (error == AVERROR(EAGAIN) || error == AVERROR_INVALIDDATA) return 0;
    if (error == AVERROR_EOF) return -1;
    throw_io(env, "Decoding failed", error);
    return 0;
}

JNI(void, FfDecoder, nKeepOnGpu)(JNIEnv *env, jclass type, jlong handle, jboolean keep) {
    PTR(Decoder, handle)->keep = keep;
}

/* -- surface: Windows only, and 0 or false elsewhere ---------------------------------------------------------------- */

JNI(void, FfSurface, nSharing)(JNIEnv *env, jclass type, jboolean on, jlong adapter) {
#ifdef _WIN32
    if (adapter) cg_share_by_handle((uint64_t) adapter);
    sharing = on;
#endif
}

JNI(void, FfSurface, nPrepare)(JNIEnv *env, jclass type) {
#ifdef _WIN32
    if (sharing) cg_device();
#endif
}

/* The held frame split into the surface given, or a new one for 0. 0 where there is no GPU frame held or it cannot be. */
JNI(jlong, FfSurface, nShare)(JNIEnv *env, jclass type, jlong decoder, jlong surface) {
#ifdef _WIN32
    Decoder *d = PTR(Decoder, decoder);
    AVFrame *f = d->surface;
    if (!d->shares || !f || f->format != AV_PIX_FMT_D3D11) return 0;
    enum AVPixelFormat format = ((AVHWFramesContext *) f->hw_frames_ctx->data)->sw_format;
    CgSurface *s = PTR(CgSurface, surface);
    int done = (format == AV_PIX_FMT_NV12 || format == AV_PIX_FMT_P010)
            && cg_surface_split(&s, (ID3D11Texture2D *) f->data[0], (UINT) (intptr_t) f->data[1], f->width, f->height,
                                format == AV_PIX_FMT_P010);
    av_frame_unref(f);
    return done ? HANDLE(s) : 0;
#else
    return 0;
#endif
}

JNI(jlong, FfSurface, nHandle)(JNIEnv *env, jclass type, jlong surface, jint plane) {
#ifdef _WIN32
    return (jlong) (intptr_t) cg_surface_handle(PTR(CgSurface, surface), plane);
#else
    return 0;
#endif
}

JNI(jboolean, FfSurface, nRead)(JNIEnv *env, jclass type, jlong surface, jobject into, jint capacity) {
#ifdef _WIN32
    return cg_surface_read(PTR(CgSurface, surface), (*env)->GetDirectBufferAddress(env, into), capacity);
#else
    return 0;
#endif
}

JNI(jboolean, FfSurface, nCopy)(JNIEnv *env, jclass type, jlong surface, jint luma, jint chroma) {
#ifdef _WIN32
    return cg_surface_copy(PTR(CgSurface, surface), luma, chroma);
#else
    return 0;
#endif
}

JNI(void, FfSurface, nFree)(JNIEnv *env, jclass type, jlong surface) {
#ifdef _WIN32
    cg_surface_free(PTR(CgSurface, surface));
#endif
}

/* After a seek */
JNI(void, FfDecoder, nFlush)(JNIEnv *env, jclass type, jlong handle) {
    Decoder *d = PTR(Decoder, handle);
    avcodec_flush_buffers(d->context);
    if (d->surface) av_frame_unref(d->surface);
    swr_free(&d->resampler);
}

JNI(jboolean, FfDecoder, nHardware)(JNIEnv *env, jclass type, jlong handle) {
    return PTR(Decoder, handle)->hardware;
}

/* Skips frames nothing references, for a decoder that has fallen behind */
JNI(void, FfDecoder, nHurry)(JNIEnv *env, jclass type, jlong handle, jboolean hurry) {
    PTR(Decoder, handle)->context->skip_frame = hurry ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
}

/* A frame as interleaved float at the decoder's rate and channels, into out, at most capacity samples a channel; what
 * does not fit is kept for the next call. A null frame takes what is kept. */
JNI(jint, FfDecoder, nSamples)(JNIEnv *env, jclass type, jlong handle, jlong frame, jobject out, jint capacity) {
    Decoder *d = PTR(Decoder, handle);
    AVFrame *f = PTR(AVFrame, frame);
    if (f && (!d->resampler || f->sample_rate != d->from_rate || f->format != d->from_format
              || av_channel_layout_compare(&f->ch_layout, &d->from))) {
        AVChannelLayout in = {0}, to = {0};
        int error = 0;
        if (f->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&in, f->ch_layout.nb_channels);
        else error = av_channel_layout_copy(&in, &f->ch_layout);
        av_channel_layout_default(&to, d->channels);
        swr_free(&d->resampler);
        if (error >= 0) error = swr_alloc_set_opts2(&d->resampler, &to, AV_SAMPLE_FMT_FLT, d->rate, &in, f->format,
                                                    f->sample_rate, 0, NULL);
        if (error >= 0) error = swr_init(d->resampler);
        av_channel_layout_uninit(&in);
        if (error >= 0) error = av_channel_layout_copy(&d->from, &f->ch_layout);
        if (error < 0) {
            swr_free(&d->resampler);
            throw_io(env, "Unsupported sound", error);
            return 0;
        }
        d->from_rate = f->sample_rate;
        d->from_format = f->format;
    }
    if (!d->resampler) return 0;
    uint8_t *to = (*env)->GetDirectBufferAddress(env, out);
    int got = swr_convert(d->resampler, &to, capacity, f ? (const uint8_t **) f->extended_data : NULL,
                          f ? f->nb_samples : 0);
    if (got < 0) {
        throw_io(env, "Resampling failed", got);
        return 0;
    }
    return got;
}

JNI(void, FfDecoder, nClose)(JNIEnv *env, jclass type, jlong handle) {
    decoder_free(PTR(Decoder, handle));
}

/* -- frame --------------------------------------------------------------------------------------------------------- */

typedef struct {
    int planes, width[4], height[4], bytes;
} Layout;

/* 0 for a picture the engine cannot upload: packed, paletted, big-endian or RGB. Nothing converts: no swscale. */
static int layout(const AVFrame *f, Layout *l, int *bits, int *semi) {
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(f->format);
    if (!d || d->flags & (AV_PIX_FMT_FLAG_BE | AV_PIX_FMT_FLAG_PAL | AV_PIX_FMT_FLAG_BITSTREAM
                          | AV_PIX_FMT_FLAG_HWACCEL | AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_FLOAT)) return 0;
    if (d->nb_components > 1 && !(d->flags & AV_PIX_FMT_FLAG_PLANAR)) return 0;
    l->planes = av_pix_fmt_count_planes(f->format);
    *semi = d->nb_components >= 3 && l->planes == 2;
    *bits = d->comp[0].depth;
    int sample = (*bits + 7) / 8;
    l->bytes = 0;
    for (int i = 0; i < l->planes; i++) {
        int chroma = (i == 1 || i == 2) && d->nb_components >= 3;
        int w = chroma ? AV_CEIL_RSHIFT(f->width, d->log2_chroma_w) : f->width;
        l->width[i] = w * sample * (chroma && *semi ? 2 : 1);
        l->height[i] = chroma ? AV_CEIL_RSHIFT(f->height, d->log2_chroma_h) : f->height;
        l->bytes += l->width[i] * l->height[i];
    }
    return 1;
}

JNI(jlong, FfFrame, nNew)(JNIEnv *env, jclass type) {
    return HANDLE(av_frame_alloc());
}

/* The order FfFrame reads. A picture that cannot be uploaded has 0 planes. */
JNI(void, FfFrame, nInfo)(JNIEnv *env, jclass type, jlong handle, jlong decoder, jlongArray out) {
    AVFrame *f = PTR(AVFrame, handle);
    Decoder *d = PTR(Decoder, decoder);
    Layout l = {0};
    int bits = 0, semi = 0, log2w = 0, log2h = 0, alpha = 0;
    const AVPixFmtDescriptor *desc = f->width > 0 ? av_pix_fmt_desc_get(f->format) : NULL;
    if (desc && layout(f, &l, &bits, &semi)) {
        log2w = desc->log2_chroma_w;
        log2h = desc->log2_chroma_h;
        alpha = (desc->flags & AV_PIX_FMT_FLAG_ALPHA) != 0;
    }
    jlong info[19] = {
        micros(f->best_effort_timestamp, d->time_base), micros(f->duration, d->time_base), f->width, f->height,
        l.planes, l.bytes, bits, semi, log2w, log2h, alpha, f->colorspace, f->color_range == AVCOL_RANGE_JPEG
            || (desc && !strncmp(desc->name, "yuvj", 4)), f->color_primaries, f->color_trc, f->chroma_location,
        f->nb_samples, (f->flags & AV_FRAME_FLAG_INTERLACED) != 0, f->width > 0 && !f->data[0]};
    (*env)->SetLongArrayRegion(env, out, 0, 19, info);
}

JNI(jstring, FfFrame, nPixelFormat)(JNIEnv *env, jclass type, jlong handle) {
    const char *name = av_get_pix_fmt_name(PTR(AVFrame, handle)->format);
    return (*env)->NewStringUTF(env, name ? name : "unknown");
}

/* The planes one after another, rows tight and top first; Java has checked the room */
JNI(void, FfFrame, nCopy)(JNIEnv *env, jclass type, jlong handle, jobject out, jint capacity) {
    AVFrame *f = PTR(AVFrame, handle);
    Layout l;
    int bits, semi;
    if (!layout(f, &l, &bits, &semi) || l.bytes > capacity) return;
    uint8_t *to = (*env)->GetDirectBufferAddress(env, out);
    for (int i = 0; i < l.planes; i++) {
        av_image_copy_plane(to, l.width[i], f->data[i], f->linesize[i], l.width[i], l.height[i]);
        to += (size_t) l.width[i] * l.height[i];
    }
}

JNI(void, FfFrame, nUnref)(JNIEnv *env, jclass type, jlong handle) {
    av_frame_unref(PTR(AVFrame, handle));
}

JNI(void, FfFrame, nFree)(JNIEnv *env, jclass type, jlong handle) {
    AVFrame *f = PTR(AVFrame, handle);
    av_frame_free(&f);
}
