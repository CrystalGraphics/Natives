#include <jni.h>
#include "desktop.h"

// Strings cross as UTF-8 bytes of ours, not JNI's modified UTF-8. MIME names are ASCII, where the two agree.

static jstring text(JNIEnv* env, const std::string& s) {
    return s.empty() ? nullptr : env->NewStringUTF(s.c_str());
}

static std::string name(JNIEnv* env, jstring s) {
    const char* chars = env->GetStringUTFChars(s, nullptr);
    std::string out(chars ? chars : "");
    if (chars) env->ReleaseStringUTFChars(s, chars);
    return out;
}

#define NATIVE(type, method) extern "C" JNIEXPORT type JNICALL Java_com_crystalgraphics_desktop_NativeDesktop_##method

static jobjectArray strings(JNIEnv* env, const std::vector<std::string>& all) {
    jobjectArray out = env->NewObjectArray((jsize) all.size(), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; out && i < all.size(); i++) {
        jstring each = env->NewStringUTF(all[i].c_str());
        env->SetObjectArrayElement(out, (jsize) i, each);
        env->DeleteLocalRef(each);
    }
    return out;
}

static jbyteArray array(JNIEnv* env, const desktop::Bytes& bytes) {
    jbyteArray out = env->NewByteArray((jsize) bytes.size());
    if (out && !bytes.empty()) env->SetByteArrayRegion(out, 0, (jsize) bytes.size(), (const jbyte*) bytes.data());
    return out;
}

static std::vector<desktop::Form> forms(JNIEnv* env, jobjectArray formats, jobjectArray data) {
    std::vector<desktop::Form> out(env->GetArrayLength(formats));
    for (size_t i = 0; i < out.size(); i++) {
        jstring format = (jstring) env->GetObjectArrayElement(formats, (jsize) i);
        jbyteArray bytes = (jbyteArray) env->GetObjectArrayElement(data, (jsize) i);
        out[i].format = name(env, format);
        out[i].data.resize(env->GetArrayLength(bytes));
        if (!out[i].data.empty()) {
            env->GetByteArrayRegion(bytes, 0, (jsize) out[i].data.size(), (jbyte*) out[i].data.data());
        }
        env->DeleteLocalRef(format);
        env->DeleteLocalRef(bytes);
    }
    return out;
}

namespace {

/** Calls made by the system arrive on the thread that pumps the window, which is one of Java's. */
struct JavaTarget : desktop::Target {
    JavaVM* vm;
    jobject bridge;
    desktop::Incoming* current;

    JavaTarget(JNIEnv* env, jobject target) : vm(nullptr), bridge(env->NewGlobalRef(target)), current(nullptr) {
        env->GetJavaVM(&vm);
    }

    ~JavaTarget() {
        JNIEnv* env = here();
        if (env) env->DeleteGlobalRef(bridge);
    }

    JNIEnv* here() {
        void* env = nullptr;
        return vm->GetEnv(&env, JNI_VERSION_1_6) == JNI_OK ? (JNIEnv*) env : nullptr;
    }

    int call(const char* method, desktop::Incoming& drag) {
        JNIEnv* env = here();
        if (!env) return 0;
        current = &drag;
        jmethodID id = env->GetMethodID(env->GetObjectClass(bridge), method, "(J[Ljava/lang/String;IIII)I");
        jobjectArray formats = strings(env, drag.formats());
        jint effect = id ? env->CallIntMethod(bridge, id, (jlong) (intptr_t) this, formats, (jint) drag.x,
                (jint) drag.y, (jint) drag.allowed, (jint) drag.keys) : 0;
        current = nullptr;
        env->DeleteLocalRef(formats);
        // Nothing may throw back into the system's drag loop
        if (env->ExceptionCheck()) {
            env->ExceptionDescribe();
            env->ExceptionClear();
            return 0;
        }
        return effect;
    }

    int over(desktop::Incoming& drag) {
        return call("over", drag);
    }

    int drop(desktop::Incoming& drag) {
        return call("drop", drag);
    }

    void leave() {
        JNIEnv* env = here();
        if (!env) return;
        jmethodID id = env->GetMethodID(env->GetObjectClass(bridge), "leave", "()V");
        if (id) env->CallVoidMethod(bridge, id);
        if (env->ExceptionCheck()) {
            env->ExceptionDescribe();
            env->ExceptionClear();
        }
    }
};

struct Tick {
    JNIEnv* env;
    jobject runnable;
};

void tick(void* context) {
    Tick* each = (Tick*) context;
    jmethodID run = each->env->GetMethodID(each->env->GetObjectClass(each->runnable), "run", "()V");
    if (run) each->env->CallVoidMethod(each->runnable, run);
    if (each->env->ExceptionCheck()) {
        each->env->ExceptionDescribe();
        each->env->ExceptionClear();
    }
}

}

NATIVE(jboolean, supported)(JNIEnv*, jclass) {
    return desktop::supported();
}

NATIVE(jlong, sequence)(JNIEnv*, jclass) {
    return desktop::sequence();
}

NATIVE(jobjectArray, formats)(JNIEnv* env, jclass) {
    return strings(env, desktop::formats());
}

NATIVE(jbyteArray, read)(JNIEnv* env, jclass, jstring format) {
    desktop::Bytes bytes;
    return format && desktop::read(name(env, format), bytes) ? array(env, bytes) : nullptr;
}

NATIVE(jboolean, write)(JNIEnv* env, jclass, jobjectArray formats, jobjectArray data) {
    return desktop::write(forms(env, formats, data));
}

NATIVE(jboolean, watch)(JNIEnv* env, jclass, jlong window, jlong display, jobject bridge) {
#if !defined(_WIN32) && !defined(__APPLE__)
    return desktop::watch((intptr_t) window, (intptr_t) display, new JavaTarget(env, bridge));
#else
    return desktop::watch((intptr_t) window, new JavaTarget(env, bridge));
#endif
}

NATIVE(jlong, testDisplay)(JNIEnv*, jclass) {
#if !defined(_WIN32) && !defined(__APPLE__)
    return (jlong) desktop::testDisplay();
#else
    return 0;
#endif
}

NATIVE(void, testEvents)(JNIEnv*, jclass) {
#if !defined(_WIN32) && !defined(__APPLE__)
    desktop::testEvents();
#endif
}

NATIVE(void, unwatch)(JNIEnv*, jclass, jlong window) {
    desktop::unwatch((intptr_t) window);
}

/** Only while the call that gave {@code target} is running. */
NATIVE(jbyteArray, dragged)(JNIEnv* env, jclass, jlong target, jstring format) {
    JavaTarget* from = (JavaTarget*) (intptr_t) target;
    desktop::Bytes bytes;
    return from->current && from->current->read(name(env, format), bytes) ? array(env, bytes) : nullptr;
}

NATIVE(jint, drag)(JNIEnv* env, jclass, jobjectArray formats, jobjectArray data, jint allowed, jobject during) {
    Tick each = {env, during};
    return desktop::drag(forms(env, formats, data), allowed, during ? tick : nullptr, &each);
}

NATIVE(void, pump)(JNIEnv*, jclass) {
#if !defined(_WIN32) && !defined(__APPLE__)
    desktop::pump();
#endif
}

NATIVE(void, persist)(JNIEnv*, jclass) {
#if !defined(_WIN32) && !defined(__APPLE__)
    desktop::persist();
#endif
}

#if !defined(_WIN32) && !defined(__APPLE__)
NATIVE(jlong, testPeer)(JNIEnv*, jclass) {
    return (jlong) desktop::testPeer();
}

NATIVE(jobjectArray, testPeerTargets)(JNIEnv* env, jclass, jlong peer) {
    return strings(env, desktop::testPeerTargets((intptr_t) peer));
}

NATIVE(jbyteArray, testPeerRead)(JNIEnv* env, jclass, jlong peer, jstring target) {
    desktop::Bytes bytes;
    return desktop::testPeerRead((intptr_t) peer, name(env, target), bytes) ? array(env, bytes) : nullptr;
}

NATIVE(jboolean, testPeerWrite)(JNIEnv* env, jclass, jlong peer, jobjectArray formats, jobjectArray data) {
    return desktop::testPeerWrite((intptr_t) peer, forms(env, formats, data));
}

NATIVE(void, testPeerHang)(JNIEnv*, jclass, jlong peer, jint ms) {
    desktop::testPeerHang((intptr_t) peer, ms);
}

NATIVE(jboolean, testPointer)(JNIEnv*, jclass, jlong window, jint x, jint y, jint button) {
    return desktop::testPointer((intptr_t) window, x, y, button);
}
#endif

NATIVE(jbyteArray, icon)(JNIEnv* env, jclass, jbyteArray path, jboolean real, jint size) {
    std::string utf8(env->GetArrayLength(path), 0);
    if (!utf8.empty()) env->GetByteArrayRegion(path, 0, (jsize) utf8.size(), (jbyte*) &utf8[0]);
    desktop::Bytes picture;
    return desktop::icon(utf8, real, size, picture) ? array(env, picture) : nullptr;
}

static std::string bytes(JNIEnv* env, jbyteArray from) {
    std::string out(env->GetArrayLength(from), 0);
    if (!out.empty()) env->GetByteArrayRegion(from, 0, (jsize) out.size(), (jbyte*) &out[0]);
    return out;
}

NATIVE(jboolean, mediaShow)(JNIEnv* env, jclass, jlong window, jbyteArray title, jbyteArray artist, jboolean playing,
        jdouble position, jdouble duration) {
    desktop::MediaShowing showing = {bytes(env, title), bytes(env, artist), playing != 0, position, duration};
    return desktop::mediaShow((intptr_t) window, showing);
}

NATIVE(jboolean, mediaArtwork)(JNIEnv* env, jclass, jlong window, jbyteArray image) {
    return desktop::mediaArtwork((intptr_t) window, bytes(env, image));
}

NATIVE(void, mediaClear)(JNIEnv*, jclass) {
    desktop::mediaClear();
}

NATIVE(jboolean, keepAwake)(JNIEnv*, jclass, jint level) {
    return desktop::keepAwake(level);
}

NATIVE(jdoubleArray, mediaPoll)(JNIEnv* env, jclass) {
    desktop::MediaPress press;
    if (!desktop::mediaPoll(press)) return nullptr;
    jdouble values[2] = {(jdouble) press.button, press.position};
    jdoubleArray out = env->NewDoubleArray(2);
    if (out) env->SetDoubleArrayRegion(out, 0, 2, values);
    return out;
}

NATIVE(void, alert)(JNIEnv*, jclass) {
    desktop::alert();
}

NATIVE(void, pinSound)(JNIEnv*, jclass, jboolean pinned) {
    desktop::pinSound(pinned);
}

NATIVE(jboolean, dialogSupported)(JNIEnv*, jclass) {
    return desktop::dialogSupported();
}

NATIVE(jlong, dialogThread)(JNIEnv*, jclass) {
    return (jlong) desktop::dialogThread();
}

// text is the title, the folder, then each filter's name and patterns
NATIVE(jobjectArray, dialog)(JNIEnv* env, jclass, jlong window, jobjectArray text, jboolean folders, jboolean many) {
    jsize count = env->GetArrayLength(text);
    std::vector<std::string> parts;
    for (jsize i = 0; i < count; i++) {
        jbyteArray bytes = (jbyteArray) env->GetObjectArrayElement(text, i);
        std::string part(env->GetArrayLength(bytes), 0);
        if (!part.empty()) env->GetByteArrayRegion(bytes, 0, (jsize) part.size(), (jbyte*) &part[0]);
        parts.push_back(part);
        env->DeleteLocalRef(bytes);
    }
    desktop::DialogRequest request;
    request.title = parts[0];
    request.folder = parts[1];
    request.folders = folders;
    request.many = many;
    for (size_t i = 2; i + 1 < parts.size(); i += 2) request.filters.push_back(std::make_pair(parts[i], parts[i + 1]));

    std::vector<std::string> picked = desktop::dialog((intptr_t) window, request);
    jobjectArray out = env->NewObjectArray((jsize) picked.size(), env->FindClass("[B"), nullptr);
    for (size_t i = 0; out && i < picked.size(); i++) {
        desktop::Bytes bytes(picked[i].begin(), picked[i].end());
        jbyteArray each = array(env, bytes);
        env->SetObjectArrayElement(out, (jsize) i, each);
        env->DeleteLocalRef(each);
    }
    return out;
}

NATIVE(jboolean, answerDialog)(JNIEnv*, jclass, jlong thread, jboolean accept) {
    return desktop::answerDialog((unsigned long) thread, accept);
}

NATIVE(jlong, testWindow)(JNIEnv*, jclass) {
    return (jlong) desktop::testWindow();
}

NATIVE(jint, testDrop)(JNIEnv* env, jclass, jlong window, jobjectArray formats, jobjectArray data, jint x, jint y,
        jint allowed) {
    return desktop::testDrop((intptr_t) window, forms(env, formats, data), x, y, allowed);
}

NATIVE(jstring, isolate)(JNIEnv* env, jclass) {
    return text(env, desktop::isolate());
}

NATIVE(jstring, station)(JNIEnv* env, jclass) {
    return text(env, desktop::station());
}
