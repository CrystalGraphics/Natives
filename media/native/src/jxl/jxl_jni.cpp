// JxlDecoder's native half: libjxl's decoder, coalesced frames as RGBA8 with straight alpha, in sRGB where the
// file's colour space lets libjxl convert to it.

#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <vector>

#include "jxl/color_encoding.h"
#include "jxl/decode.h"
#include "jxl/thread_parallel_runner.h"

namespace {

// libjxl has no limit of its own; a hostile header asks for as much as it likes
struct Budget {
    std::atomic<size_t> used{0};
    size_t most;
};

constexpr size_t HEADER = 16;

void *take(void *opaque, size_t size) {
    Budget *budget = static_cast<Budget *>(opaque);
    if (size > budget->most || budget->used.fetch_add(size) > budget->most - size) {
        if (size <= budget->most) budget->used.fetch_sub(size);
        return nullptr;
    }
    char *memory = static_cast<char *>(malloc(size + HEADER));
    if (!memory) {
        budget->used.fetch_sub(size);
        return nullptr;
    }
    memcpy(memory, &size, sizeof size);
    return memory + HEADER;
}

void give(void *opaque, void *address) {
    if (!address) return;
    char *memory = static_cast<char *>(address) - HEADER;
    size_t size;
    memcpy(&size, memory, sizeof size);
    static_cast<Budget *>(opaque)->used.fetch_sub(size);
    free(memory);
}

// The decoder and the file it reads, which has to outlive it
struct Handle {
    Budget budget;
    ::JxlDecoder *decoder = nullptr;
    void *runner = nullptr;
    std::vector<uint8_t> file;
    std::vector<jint> durations;
    uint32_t width = 0, height = 0, loops = 1;
    bool alpha = false;
};

Handle *handleOf(jlong handle) { return reinterpret_cast<Handle *>(handle); }

void destroy(Handle *handle) {
    if (handle->decoder) JxlDecoderDestroy(handle->decoder);
    if (handle->runner) JxlThreadParallelRunnerDestroy(handle->runner);
    delete handle;
}

void fail(JNIEnv *env, const char *message) {
    jclass type = env->FindClass("java/io/IOException");
    if (type) env->ThrowNew(type, message);
}

const char *why(JxlDecoderStatus status) {
    return status == JXL_DEC_NEED_MORE_INPUT ? "the file is cut short" : "a broken file";
}

// From the start of the file again, for the events given
bool restart(Handle *handle, int events) {
    ::JxlDecoder *decoder = handle->decoder;
    JxlDecoderRewind(decoder);
    return JxlDecoderSubscribeEvents(decoder, events) == JXL_DEC_SUCCESS
            && JxlDecoderSetParallelRunner(decoder, JxlThreadParallelRunner, handle->runner) == JXL_DEC_SUCCESS
            && JxlDecoderSetUnpremultiplyAlpha(decoder, JXL_TRUE) == JXL_DEC_SUCCESS
            && JxlDecoderSetInput(decoder, handle->file.data(), handle->file.size()) == JXL_DEC_SUCCESS
            && (JxlDecoderCloseInput(decoder), true);
}

void askForSrgb(::JxlDecoder *decoder) {
    JxlColorEncoding srgb = {};
    srgb.color_space = JXL_COLOR_SPACE_RGB;
    srgb.white_point = JXL_WHITE_POINT_D65;
    srgb.primaries = JXL_PRIMARIES_SRGB;
    srgb.transfer_function = JXL_TRANSFER_FUNCTION_SRGB;
    srgb.rendering_intent = JXL_RENDERING_INTENT_RELATIVE;
    // Refused for a lossless file in another space, which then keeps its own values
    JxlDecoderSetPreferredColorProfile(decoder, &srgb);
}

// The header and every frame's header, no pixel. Returns what is wrong, or null
const char *scan(Handle *handle, uint64_t maxPixels, size_t maxFrames) {
    ::JxlDecoder *decoder = handle->decoder;
    if (!restart(handle, JXL_DEC_BASIC_INFO | JXL_DEC_FRAME)) return "cannot read the file";
    JxlBasicInfo info = {};
    for (;;) {
        const JxlDecoderStatus status = JxlDecoderProcessInput(decoder);
        if (status == JXL_DEC_BASIC_INFO) {
            if (JxlDecoderGetBasicInfo(decoder, &info) != JXL_DEC_SUCCESS) return "a broken header";
            if (info.xsize == 0 || info.ysize == 0 || static_cast<uint64_t>(info.xsize) * info.ysize > maxPixels) {
                return "too large";
            }
            if (info.num_extra_channels > 16) return "too many channels";
            handle->width = info.xsize;
            handle->height = info.ysize;
            handle->alpha = info.alpha_bits > 0;
            handle->loops = info.have_animation ? info.animation.num_loops : 1;
        } else if (status == JXL_DEC_FRAME) {
            JxlFrameHeader frame;
            if (JxlDecoderGetFrameHeader(decoder, &frame) != JXL_DEC_SUCCESS) return "a broken frame header";
            if (handle->durations.size() >= maxFrames) return "too many frames";
            jint millis = 0;
            if (info.have_animation && info.animation.tps_numerator > 0) {
                const double ms = frame.duration * 1000.0 * info.animation.tps_denominator
                        / info.animation.tps_numerator;
                millis = static_cast<jint>(std::min(ms + 0.5, 2147483647.0));
            }
            handle->durations.push_back(millis);
        } else if (status == JXL_DEC_SUCCESS) {
            return handle->durations.empty() ? "no frame" : nullptr;
        } else {
            // Frames read before a cut still play
            return handle->durations.empty() ? why(status) : nullptr;
        }
    }
}

}  // namespace

#define JXL_JNI(type, name) extern "C" JNIEXPORT type JNICALL Java_com_crystalgraphics_media_jxl_JxlDecoder_##name

JXL_JNI(jlong, nOpen)(JNIEnv *env, jclass, jbyteArray file, jint threads, jint maxPixels, jint maxFrames,
                      jlong maxMemory) {
    Handle *handle = new Handle();
    handle->budget.most = static_cast<size_t>(std::min<uint64_t>(static_cast<uint64_t>(maxMemory), SIZE_MAX));
    handle->file.resize(env->GetArrayLength(file));
    env->GetByteArrayRegion(file, 0, static_cast<jsize>(handle->file.size()),
                            reinterpret_cast<jbyte *>(handle->file.data()));
    const JxlMemoryManager memory = {&handle->budget, take, give};
    handle->decoder = JxlDecoderCreate(&memory);
    // Its workers; the caller's thread waits
    handle->runner = JxlThreadParallelRunnerCreate(nullptr, threads > 1 ? threads : 0);
    const char *problem = !handle->decoder || !handle->runner
            ? "out of memory"
            : scan(handle, static_cast<uint64_t>(maxPixels), static_cast<size_t>(maxFrames));
    if (problem == nullptr && !restart(handle, JXL_DEC_COLOR_ENCODING | JXL_DEC_FULL_IMAGE)) {
        problem = "cannot read the file";
    }
    if (problem != nullptr) {
        fail(env, problem);
        destroy(handle);
        return 0;
    }
    return reinterpret_cast<jlong>(handle);
}

// width, height, frames, loops, hasAlpha
JXL_JNI(void, nInfo)(JNIEnv *env, jclass, jlong handle, jintArray out) {
    const Handle *jxl = handleOf(handle);
    const jint values[] = {static_cast<jint>(jxl->width), static_cast<jint>(jxl->height),
                           static_cast<jint>(jxl->durations.size()), static_cast<jint>(jxl->loops),
                           jxl->alpha ? 1 : 0};
    env->SetIntArrayRegion(out, 0, 5, values);
}

JXL_JNI(jint, nDurationMs)(JNIEnv *, jclass, jlong handle, jint frame) { return handleOf(handle)->durations[frame]; }

// Frames before `skip` are not decoded, and the next call gives the one after them
JXL_JNI(void, nSkip)(JNIEnv *env, jclass, jlong handle, jint skip, jboolean rewind) {
    Handle *jxl = handleOf(handle);
    if (rewind && !restart(jxl, JXL_DEC_COLOR_ENCODING | JXL_DEC_FULL_IMAGE)) {
        fail(env, "cannot read the file");
        return;
    }
    if (skip > 0) JxlDecoderSkipFrames(jxl->decoder, static_cast<size_t>(skip));
}

JXL_JNI(void, nNext)(JNIEnv *env, jclass, jlong handle, jobject rgba) {
    Handle *jxl = handleOf(handle);
    ::JxlDecoder *decoder = jxl->decoder;
    const JxlPixelFormat format = {4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
    const size_t bytes = static_cast<size_t>(jxl->width) * jxl->height * 4;
    void *pixels = env->GetDirectBufferAddress(rgba);
    if (!pixels || env->GetDirectBufferCapacity(rgba) < static_cast<jlong>(bytes)) {
        fail(env, "the buffer is too small");
        return;
    }
    for (;;) {
        const JxlDecoderStatus status = JxlDecoderProcessInput(decoder);
        if (status == JXL_DEC_COLOR_ENCODING) {
            askForSrgb(decoder);
        } else if (status == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            size_t needed = 0;
            if (JxlDecoderImageOutBufferSize(decoder, &format, &needed) != JXL_DEC_SUCCESS || needed != bytes
                    || JxlDecoderSetImageOutBuffer(decoder, &format, pixels, bytes) != JXL_DEC_SUCCESS) {
                fail(env, "a frame that does not fit the picture");
                return;
            }
        } else if (status == JXL_DEC_FULL_IMAGE) {
            return;
        } else {
            fail(env, why(status));
            return;
        }
    }
}

JXL_JNI(void, nClose)(JNIEnv *, jclass, jlong handle) { destroy(handleOf(handle)); }
