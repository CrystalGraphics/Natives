/* JNI over libass: a track's events in, a few premultiplied RGBA rectangles out. One thread at a time per handle. */
#include <jni.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ass.h"

#define JNI(ret, cls, name) JNIEXPORT ret JNICALL Java_com_crystalgraphics_media_ass_##cls##_##name

typedef struct {
    ASS_Library *library;
    ASS_Renderer *renderer;
    ASS_Track *track;
    int width, height, video_width, video_height, fonts_set;
    double line_position;
    char *family;
} Ass;

#define PTR(handle) ((Ass *) (intptr_t) (handle))

static void quiet(int level, const char *format, va_list arguments, void *data) {
}

/* A Java array as a C one, NUL after it: libass reads some of these as text. Freed with free(). */
static char *bytes_of(JNIEnv *env, jbyteArray array, int *length) {
    *length = (*env)->GetArrayLength(env, array);
    char *out = malloc((size_t) *length + 1);
    if (!out) return NULL;
    (*env)->GetByteArrayRegion(env, array, 0, *length, (jbyte *) out);
    out[*length] = 0;
    return out;
}

static void destroy(Ass *a) {
    if (a->track) ass_free_track(a->track);
    if (a->renderer) ass_renderer_done(a->renderer);
    if (a->library) ass_library_done(a->library);
    free(a->family);
    free(a);
}

JNI(jlong, AssRenderer, nNew)(JNIEnv *env, jclass type, jstring family) {
    Ass *a = calloc(1, sizeof *a);
    if (!a) return 0;
    const char *name = (*env)->GetStringUTFChars(env, family, NULL);
    a->family = name ? strdup(name) : NULL;
    if (name) (*env)->ReleaseStringUTFChars(env, family, name);
    a->library = ass_library_init();
    if (a->library) {
        ass_set_message_cb(a->library, quiet, NULL);
        ass_set_extract_fonts(a->library, 1);
        a->renderer = ass_renderer_init(a->library);
        a->track = ass_new_track(a->library);
    }
    if (!a->family || !a->renderer || !a->track) {
        destroy(a);
        return 0;
    }
    ass_set_cache_limits(a->renderer, 1000, 32);
    return (jlong) (intptr_t) a;
}

/* Before the first render: libass reads its fonts when they are set. */
JNI(void, AssRenderer, nAddFont)(JNIEnv *env, jclass type, jlong handle, jstring name, jbyteArray data) {
    int length;
    char *bytes = bytes_of(env, data, &length);
    const char *called = (*env)->GetStringUTFChars(env, name, NULL);
    if (bytes && called) ass_add_font(PTR(handle)->library, called, bytes, length);
    if (called) (*env)->ReleaseStringUTFChars(env, name, called);
    free(bytes);
    PTR(handle)->fonts_set = 0;
}

/* A container's codec private data: the script's header and styles. */
JNI(void, AssRenderer, nHeader)(JNIEnv *env, jclass type, jlong handle, jbyteArray data) {
    int length;
    char *bytes = bytes_of(env, data, &length);
    if (bytes) ass_process_codec_private(PTR(handle)->track, bytes, length);
    free(bytes);
}

/* One packet of a container's track; libass drops one it has already had, so a seek may replay them. */
JNI(void, AssRenderer, nEvent)(JNIEnv *env, jclass type, jlong handle, jbyteArray data, jlong start, jlong duration) {
    int length;
    char *bytes = bytes_of(env, data, &length);
    if (bytes) ass_process_chunk(PTR(handle)->track, bytes, length, start, duration);
    free(bytes);
}

/* A whole .ass or .ssa file, replacing what the track had. */
JNI(jboolean, AssRenderer, nScript)(JNIEnv *env, jclass type, jlong handle, jbyteArray data) {
    int length;
    char *bytes = bytes_of(env, data, &length);
    if (!bytes) return JNI_FALSE;
    ASS_Track *track = ass_read_memory(PTR(handle)->library, bytes, (size_t) length, NULL);
    free(bytes);
    if (!track) return JNI_FALSE;
    ass_free_track(PTR(handle)->track);
    PTR(handle)->track = track;
    return JNI_TRUE;
}

/* The video's own size, which blur, borders and rotations are scaled by. */
JNI(void, AssRenderer, nVideoSize)(JNIEnv *env, jclass type, jlong handle, jint width, jint height) {
    Ass *a = PTR(handle);
    if (width == a->video_width && height == a->video_height) return;
    a->video_width = width;
    a->video_height = height;
    a->width = 0;
}

/* libass moves only the lines a script leaves at the bottom; the same value again costs nothing there. */
JNI(void, AssRenderer, nLinePosition)(JNIEnv *env, jclass type, jlong handle, jdouble percent) {
    Ass *a = PTR(handle);
    if (percent == a->line_position) return;
    a->line_position = percent;
    ass_set_line_position(a->renderer, percent);
    a->width = 0;
}

/* Rectangles a frame is split into, so lines at the top and the bottom do not upload everything between them */
#define MOST 4
/* Images this close share a rectangle */
#define NEAR 16

typedef struct {
    int left, top, right, bottom;
} Box;

static int overlap(Box a, Box b, int by) {
    return a.left < b.right + by && b.left < a.right + by && a.top < b.bottom + by && b.top < a.bottom + by;
}

static Box join(Box a, Box b) {
    Box out = {a.left < b.left ? a.left : b.left, a.top < b.top ? a.top : b.top,
               a.right > b.right ? a.right : b.right, a.bottom > b.bottom ? a.bottom : b.bottom};
    return out;
}

static long long area(Box b) {
    return (long long) (b.right - b.left) * (b.bottom - b.top);
}

/* Adds one, keeping the rectangles apart: each image ends up wholly inside exactly one. Returns the new count. */
static int add(Box *boxes, int count, Box box) {
    for (;;) {
        int with = -1;
        for (int i = 0; i < count && with < 0; i++) {
            if (overlap(boxes[i], box, NEAR)) with = i;
        }
        if (with < 0 && count == MOST) {
            long long least = -1;
            for (int i = 0; i < count; i++) {
                long long grown = area(join(boxes[i], box)) - area(boxes[i]);
                if (least < 0 || grown < least) {
                    least = grown;
                    with = i;
                }
            }
        }
        if (with < 0) break;
        box = join(boxes[with], box);
        boxes[with] = boxes[--count];
    }
    boxes[count] = box;
    return count + 1;
}

/* Composes the frame at `time` ms into `out`, each rectangle's rows after the one before. `rect` gets the count, then
 * x, y, width and height of each. Returns 0 where nothing changed since the last call, 1 for a frame with nothing on
 * it, the bytes written, or minus the bytes needed. */
JNI(jlong, AssRenderer, nRender)(JNIEnv *env, jclass type, jlong handle, jlong time, jint width, jint height,
                                 jintArray rect, jobject out) {
    Ass *a = PTR(handle);
    int fresh = width != a->width || height != a->height;
    if (fresh) {
        ass_set_frame_size(a->renderer, width, height);
        ass_set_storage_size(a->renderer, a->video_width ? a->video_width : width,
                             a->video_height ? a->video_height : height);
        a->width = width;
        a->height = height;
    }
    if (!a->fonts_set) {
        ass_set_fonts(a->renderer, NULL, a->family, ASS_FONTPROVIDER_AUTODETECT, NULL, 0);
        a->fonts_set = 1;
        fresh = 1;
    }
    int changed = 0;
    ASS_Image *images = ass_render_frame(a->renderer, a->track, time, &changed);
    if (!changed && !fresh) return 0;

    Box boxes[MOST];
    int count = 0;
    for (ASS_Image *i = images; i; i = i->next) {
        if (i->w <= 0 || i->h <= 0) continue;
        Box box = {i->dst_x, i->dst_y, i->dst_x + i->w, i->dst_y + i->h};
        count = add(boxes, count, box);
    }
    jint told[1 + 4 * MOST] = {0};
    jlong at[MOST], bytes = 0;
    told[0] = count;
    for (int b = 0; b < count; b++) {
        told[1 + 4 * b] = boxes[b].left;
        told[2 + 4 * b] = boxes[b].top;
        told[3 + 4 * b] = boxes[b].right - boxes[b].left;
        told[4 + 4 * b] = boxes[b].bottom - boxes[b].top;
        at[b] = bytes;
        bytes += (jlong) area(boxes[b]) * 4;
    }
    if (count == 0) {
        (*env)->SetIntArrayRegion(env, rect, 0, 1 + 4 * MOST, told);
        return 1;
    }
    if (bytes > (*env)->GetDirectBufferCapacity(env, out)) {
        /* The caller asks again with a bigger buffer, and libass would then call it unchanged */
        a->width = 0;
        return -bytes;
    }
    uint8_t *pixels = (*env)->GetDirectBufferAddress(env, out);
    memset(pixels, 0, (size_t) bytes);
    for (ASS_Image *i = images; i; i = i->next) {
        if (i->w <= 0 || i->h <= 0) continue;
        int b = 0;
        while (b < count - 1 && !(i->dst_x >= boxes[b].left && i->dst_y >= boxes[b].top
                                  && i->dst_x + i->w <= boxes[b].right && i->dst_y + i->h <= boxes[b].bottom)) b++;
        int across = boxes[b].right - boxes[b].left;
        unsigned r = i->color >> 24, g = (i->color >> 16) & 255, bl = (i->color >> 8) & 255;
        unsigned opacity = 255 - (i->color & 255);
        for (int y = 0; y < i->h; y++) {
            const uint8_t *from = i->bitmap + (size_t) y * i->stride;
            uint8_t *to = pixels + at[b]
                          + ((size_t) (i->dst_y - boxes[b].top + y) * across + (i->dst_x - boxes[b].left)) * 4;
            for (int x = 0; x < i->w; x++, to += 4) {
                unsigned alpha = (from[x] * opacity + 127) / 255;
                if (!alpha) continue;
                unsigned rest = 255 - alpha;
                to[0] = (uint8_t) ((r * alpha + to[0] * rest + 127) / 255);
                to[1] = (uint8_t) ((g * alpha + to[1] * rest + 127) / 255);
                to[2] = (uint8_t) ((bl * alpha + to[2] * rest + 127) / 255);
                to[3] = (uint8_t) (alpha + (to[3] * rest + 127) / 255);
            }
        }
    }
    (*env)->SetIntArrayRegion(env, rect, 0, 1 + 4 * MOST, told);
    return bytes;
}

JNI(void, AssRenderer, nClear)(JNIEnv *env, jclass type, jlong handle) {
    ass_flush_events(PTR(handle)->track);
}

JNI(void, AssRenderer, nFree)(JNIEnv *env, jclass type, jlong handle) {
    destroy(PTR(handle));
}
