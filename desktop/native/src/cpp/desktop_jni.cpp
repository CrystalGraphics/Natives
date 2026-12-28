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

NATIVE(jboolean, supported)(JNIEnv*, jclass) {
    return desktop::supported();
}

NATIVE(jlong, sequence)(JNIEnv*, jclass) {
    return desktop::sequence();
}

NATIVE(jobjectArray, formats)(JNIEnv* env, jclass) {
    std::vector<std::string> formats = desktop::formats();
    jobjectArray out = env->NewObjectArray((jsize) formats.size(), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; out && i < formats.size(); i++) {
        jstring each = env->NewStringUTF(formats[i].c_str());
        env->SetObjectArrayElement(out, (jsize) i, each);
        env->DeleteLocalRef(each);
    }
    return out;
}

NATIVE(jbyteArray, read)(JNIEnv* env, jclass, jstring format) {
    desktop::Bytes bytes;
    if (!format || !desktop::read(name(env, format), bytes)) return nullptr;
    jbyteArray out = env->NewByteArray((jsize) bytes.size());
    if (out && !bytes.empty()) env->SetByteArrayRegion(out, 0, (jsize) bytes.size(), (const jbyte*) bytes.data());
    return out;
}

NATIVE(jboolean, write)(JNIEnv* env, jclass, jobjectArray formats, jobjectArray data) {
    std::vector<desktop::Form> forms(env->GetArrayLength(formats));
    for (size_t i = 0; i < forms.size(); i++) {
        jstring format = (jstring) env->GetObjectArrayElement(formats, (jsize) i);
        jbyteArray bytes = (jbyteArray) env->GetObjectArrayElement(data, (jsize) i);
        if (!format || !bytes) return false;
        forms[i].format = name(env, format);
        forms[i].data.resize(env->GetArrayLength(bytes));
        if (!forms[i].data.empty()) {
            env->GetByteArrayRegion(bytes, 0, (jsize) forms[i].data.size(), (jbyte*) forms[i].data.data());
        }
        env->DeleteLocalRef(format);
        env->DeleteLocalRef(bytes);
    }
    return desktop::write(forms);
}

NATIVE(jstring, isolate)(JNIEnv* env, jclass) {
    return text(env, desktop::isolate());
}

NATIVE(jstring, station)(JNIEnv* env, jclass) {
    return text(env, desktop::station());
}
