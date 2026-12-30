/* libva, loaded at run time: a library linked to it would not load where it is missing. Each va* FFmpeg calls is a jump
 * through a pointer filled at load. Nothing calls one without libva, since the JNI shim makes no VA-API device then.
 * A new FFmpeg that calls another fails to link: add it here. */
#include <dlfcn.h>

#define CALLS(X) \
    X(vaAcquireBufferHandle) X(vaBeginPicture) X(vaCreateBuffer) X(vaCreateConfig) X(vaCreateContext) \
    X(vaCreateImage) X(vaCreateSurfaces) X(vaDeriveImage) X(vaDestroyBuffer) X(vaDestroyConfig) X(vaDestroyContext) \
    X(vaDestroyImage) X(vaDestroySurfaces) X(vaEndPicture) X(vaErrorStr) X(vaExportSurfaceHandle) X(vaGetDisplayDRM) \
    X(vaGetImage) X(vaInitialize) X(vaMapBuffer) X(vaMaxNumImageFormats) X(vaMaxNumProfiles) X(vaPutImage) \
    X(vaQueryConfigProfiles) X(vaQueryImageFormats) X(vaQuerySurfaceAttributes) X(vaQueryVendorString) \
    X(vaReleaseBufferHandle) X(vaRenderPicture) X(vaSetDriverName) X(vaSetErrorCallback) X(vaSetInfoCallback) \
    X(vaSyncSurface) X(vaTerminate) X(vaUnmapBuffer)

#define POINTER(name) void *crystal_##name __attribute__((visibility("hidden")));
CALLS(POINTER)

#if defined(__x86_64__)
#define BODY(name) "jmp *crystal_" #name "(%rip)\n"
#elif defined(__aarch64__)
#define BODY(name) "adrp x16, crystal_" #name "\nldr x16, [x16, #:lo12:crystal_" #name "]\nbr x16\n"
#endif
#define JUMP(name) __asm__(".text\n.globl " #name "\n.hidden " #name "\n.type " #name ", %function\n" #name ":\n" BODY(name));
CALLS(JUMP)

__attribute__((constructor)) static void crystal_load_va(void) {
    /* libva-drm brings libva with it */
    void *va = dlopen("libva-drm.so.2", RTLD_NOW);
    if (!va) return;
#define FILL(name) crystal_##name = dlsym(va, #name);
    CALLS(FILL)
}
