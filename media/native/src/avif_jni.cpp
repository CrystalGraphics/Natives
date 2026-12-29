// AvifDecoder's native half: libavif over dav1d, converted to RGBA by libyuv. Follows Chromium's
// AVIFImageDecoder in what it asks libavif to tolerate.

#include <jni.h>
#include <stdio.h>
#include <stdlib.h>

#include "avif/avif.h"

namespace {

// The decoder and the file it reads, which has to outlive it
struct Handle {
    avifDecoder *decoder;
    uint8_t *file;
};

Handle *handleOf(jlong handle) { return reinterpret_cast<Handle *>(handle); }

void destroy(Handle *handle) {
    if (handle->decoder) avifDecoderDestroy(handle->decoder);
    free(handle->file);
    free(handle);
}

void fail(JNIEnv *env, const avifDecoder *decoder, avifResult result) {
    char message[AVIF_DIAGNOSTICS_ERROR_BUFFER_SIZE + 64];
    const char *detail = decoder ? decoder->diag.error : "";
    snprintf(message, sizeof message, "%s%s%s", avifResultToString(result), detail[0] ? ": " : "", detail);
    jclass type = env->FindClass("java/io/IOException");
    if (type) env->ThrowNew(type, message);
}

}  // namespace

#define AVIF_JNI(type, name) extern "C" JNIEXPORT type JNICALL Java_com_crystalgraphics_media_avif_AvifDecoder_##name

AVIF_JNI(jlong, nOpen)(JNIEnv *env, jclass, jbyteArray file, jint threads, jint maxPixels, jint maxFrames) {
    Handle *handle = static_cast<Handle *>(calloc(1, sizeof(Handle)));
    const jsize size = env->GetArrayLength(file);
    if (handle) handle->file = static_cast<uint8_t *>(malloc(size > 0 ? size : 1));
    if (handle && handle->file) handle->decoder = avifDecoderCreate();
    if (!handle || !handle->decoder) {
        if (handle) destroy(handle);
        fail(env, nullptr, AVIF_RESULT_OUT_OF_MEMORY);
        return 0;
    }
    env->GetByteArrayRegion(file, 0, size, reinterpret_cast<jbyte *>(handle->file));

    avifDecoder *decoder = handle->decoder;
    decoder->maxThreads = threads;
    decoder->imageSizeLimit = static_cast<uint32_t>(maxPixels);
    decoder->imageCountLimit = static_cast<uint32_t>(maxFrames);
    // Files in the wild break these two, and browsers show them
    decoder->strictFlags &= ~(AVIF_STRICT_PIXI_REQUIRED | AVIF_STRICT_CLAP_VALID);
    decoder->ignoreExif = AVIF_TRUE;
    decoder->ignoreXMP = AVIF_TRUE;

    avifResult result = avifDecoderSetIOMemory(decoder, handle->file, size);
    if (result == AVIF_RESULT_OK) result = avifDecoderParse(decoder);
    if (result != AVIF_RESULT_OK) {
        fail(env, decoder, result);
        destroy(handle);
        return 0;
    }
    return reinterpret_cast<jlong>(handle);
}

// width, height, frames, repetitions, hasAlpha, depth
AVIF_JNI(void, nInfo)(JNIEnv *env, jclass, jlong handle, jintArray out) {
    const avifDecoder *decoder = handleOf(handle)->decoder;
    const jint values[] = {static_cast<jint>(decoder->image->width), static_cast<jint>(decoder->image->height),
                           decoder->imageCount, decoder->repetitionCount,
                           decoder->alphaPresent ? 1 : 0, static_cast<jint>(decoder->image->depth)};
    env->SetIntArrayRegion(out, 0, 6, values);
}

AVIF_JNI(jint, nDurationMs)(JNIEnv *env, jclass, jlong handle, jint frame) {
    avifImageTiming timing;
    const avifResult result = avifDecoderNthImageTiming(handleOf(handle)->decoder, frame, &timing);
    if (result != AVIF_RESULT_OK) {
        fail(env, handleOf(handle)->decoder, result);
        return 0;
    }
    return static_cast<jint>(timing.duration * 1000.0 + 0.5);
}

AVIF_JNI(jint, nKeyframe)(JNIEnv *, jclass, jlong handle, jint frame) {
    return static_cast<jint>(avifDecoderNearestKeyframe(handleOf(handle)->decoder, frame));
}

AVIF_JNI(void, nDecode)(JNIEnv *env, jclass, jlong handle, jint frame, jobject rgba, jint width, jint height,
                        jint threads) {
    avifDecoder *decoder = handleOf(handle)->decoder;
    // Takes the next frame in order, or goes back to the keyframe before
    avifResult result = avifDecoderNthImage(decoder, frame);
    if (result != AVIF_RESULT_OK) {
        fail(env, decoder, result);
        return;
    }
    // Scaled while still YUV, a third of the samples. On a view: the decoder's own planes are the next frame's reference
    avifImage *image = decoder->image;
    avifImage *scaled = nullptr;
    if (static_cast<uint32_t>(width) != image->width || static_cast<uint32_t>(height) != image->height) {
        scaled = avifImageCreateEmpty();
        const avifCropRect whole = {0, 0, image->width, image->height};
        result = scaled ? avifImageSetViewRect(scaled, image, &whole) : AVIF_RESULT_OUT_OF_MEMORY;
        if (result == AVIF_RESULT_OK) result = avifImageScale(scaled, width, height, &decoder->diag);
        if (result != AVIF_RESULT_OK) {
            fail(env, decoder, result);
            if (scaled) avifImageDestroy(scaled);
            return;
        }
        image = scaled;
    }
    avifRGBImage out;
    avifRGBImageSetDefaults(&out, image);
    out.depth = 8;
    out.maxThreads = threads;
    out.rowBytes = out.width * 4;
    out.pixels = static_cast<uint8_t *>(env->GetDirectBufferAddress(rgba));
    // The buffer was sized from the header, which a later frame need not agree with
    const jlong capacity = env->GetDirectBufferCapacity(rgba);
    if (!out.pixels || capacity < static_cast<jlong>(out.rowBytes) * out.height) {
        fail(env, nullptr, AVIF_RESULT_INVALID_ARGUMENT);
    } else {
        result = avifImageYUVToRGB(image, &out);
        if (result != AVIF_RESULT_OK) fail(env, decoder, result);
    }
    if (scaled) avifImageDestroy(scaled);
}

AVIF_JNI(void, nClose)(JNIEnv *, jclass, jlong handle) { destroy(handleOf(handle)); }
