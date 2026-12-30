/* See d3d_share.h. d3d11, dxgi, d3dcompiler and opengl32 are looked up at run time, so the library links none of them. */
#define COBJMACROS
#define INITGUID
#include "d3d_share.h"
#include <d3d10.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>

typedef HANDLE (WINAPI *DxOpen)(void *);
typedef HANDLE (WINAPI *DxRegister)(HANDLE, void *, GLuint, GLenum, GLenum);
typedef BOOL (WINAPI *DxUnregister)(HANDLE, HANDLE);
typedef BOOL (WINAPI *DxLock)(HANDLE, GLint, HANDLE *);
typedef void (APIENTRY *GlCopy)(GLuint, GLenum, GLint, GLint, GLint, GLint, GLuint, GLenum, GLint, GLint, GLint, GLint,
                                GLsizei, GLsizei, GLsizei);

struct CgSurface {
    int width, height, deep;
    ID3D11Texture2D *source;                /* NV12 or P010 the shaders read; decoder surfaces cannot be bound */
    ID3D11ShaderResourceView *views[2];
    ID3D11Texture2D *planes[2];
    ID3D11RenderTargetView *targets[2];
    ID3D11Texture2D *staging;               /* for reading back, made when first asked */
    GLuint names[2];
    HANDLE objects[2];                      /* registered on the GL thread at the first copy */
    HANDLE handles[2];                      /* shared with Vulkan */
    HANDLE split;                           /* set once the card has split a picture */
};

static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static CRITICAL_SECTION section;
static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11VertexShader *vertex;
static ID3D11PixelShader *pixels[2][2];     /* [deep][plane] */
static uint64_t wanted;                     /* the card Vulkan draws with; 0 for OpenGL */
static IDXGIDevice2 *signals;               /* where Vulkan takes the planes */

static const char *SHADERS =
    "Texture2D<float> luma : register(t0); Texture2D<float2> chroma : register(t1);\n"
    "float4 vs(uint i : SV_VertexID) : SV_Position { return float4(float2(i & 2, (i << 1) & 2) * 2 - 1, 0, 1); }\n"
    "float y8(float4 p : SV_Position) : SV_Target { return luma.Load(int3(p.xy, 0)); }\n"
    "float2 c8(float4 p : SV_Position) : SV_Target { return chroma.Load(int3(p.xy, 0)); }\n"
    /* 16-bit samples as their two bytes, which is what yuv.shader reads */
    "float2 two(float v) { uint s = (uint) round(v * 65535); return float2(s & 255, s >> 8) / 255.0; }\n"
    "float2 y16(float4 p : SV_Position) : SV_Target { return two(luma.Load(int3(p.xy, 0))); }\n"
    "float4 c16(float4 p : SV_Position) : SV_Target { float2 c = chroma.Load(int3(p.xy, 0)); return float4(two(c.x), two(c.y)); }\n";

static ID3DBlob *compile(pD3DCompile with, const char *entry, const char *profile) {
    ID3DBlob *code = NULL, *errors = NULL;
    HRESULT done = with(SHADERS, strlen(SHADERS), NULL, NULL, NULL, entry, profile, 0, 0, &code, &errors);
    if (errors) ID3D10Blob_Release(errors);
    return SUCCEEDED(done) ? code : NULL;
}

static int shaders(void) {
    HMODULE library = LoadLibraryA("d3dcompiler_47.dll");
    pD3DCompile with = library ? (pD3DCompile) (void *) GetProcAddress(library, "D3DCompile") : NULL;
    if (!with) return 0;
    ID3DBlob *code = compile(with, "vs", "vs_4_0");
    if (!code) return 0;
    ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &vertex);
    ID3D10Blob_Release(code);
    const char *entries[2][2] = {{"y8", "c8"}, {"y16", "c16"}};
    for (int deep = 0; deep < 2; deep++) {
        for (int plane = 0; plane < 2; plane++) {
            if (!(code = compile(with, entries[deep][plane], "ps_4_0"))) return 0;
            ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code),
                                           NULL, &pixels[deep][plane]);
            ID3D10Blob_Release(code);
            if (!pixels[deep][plane]) return 0;
        }
    }
    return vertex != NULL;
}

static IDXGIAdapter *adapter_of(uint64_t luid) {
    HMODULE library = LoadLibraryA("dxgi.dll");
    HRESULT (WINAPI *create)(REFIID, void **) = library
            ? (HRESULT (WINAPI *)(REFIID, void **)) (void *) GetProcAddress(library, "CreateDXGIFactory1") : NULL;
    IDXGIFactory1 *factory;
    if (!create || FAILED(create(&IID_IDXGIFactory1, (void **) &factory))) return NULL;
    IDXGIAdapter1 *found = NULL;
    for (UINT i = 0; SUCCEEDED(IDXGIFactory1_EnumAdapters1(factory, i, &found)); i++) {
        DXGI_ADAPTER_DESC1 d;
        if (SUCCEEDED(IDXGIAdapter1_GetDesc1(found, &d)) && !memcmp(&d.AdapterLuid, &luid, sizeof luid)) break;
        IDXGIAdapter1_Release(found);
        found = NULL;
    }
    IDXGIFactory1_Release(factory);
    return (IDXGIAdapter *) found;
}

void cg_share_by_handle(uint64_t adapter) {
    wanted = adapter;
}

static BOOL CALLBACK make(PINIT_ONCE unused, PVOID also, PVOID *result) {
    InitializeCriticalSection(&section);
    HMODULE library = LoadLibraryA("d3d11.dll");
    PFN_D3D11_CREATE_DEVICE create = library
            ? (PFN_D3D11_CREATE_DEVICE) (void *) GetProcAddress(library, "D3D11CreateDevice") : NULL;
    IDXGIAdapter *adapter = wanted ? adapter_of(wanted) : NULL;
    if (!create || (wanted && !adapter)
            || FAILED(create(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, NULL,
                             D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0, D3D11_SDK_VERSION, &device, NULL, &context))) {
        device = NULL;
    }
    if (adapter) IDXGIAdapter_Release(adapter);
    if (!device) return TRUE;
    /* The driver's interop touches it from the GL thread */
    ID3D10Multithread *threads;
    if (SUCCEEDED(ID3D11Device_QueryInterface(device, &IID_ID3D10Multithread, (void **) &threads))) {
        ID3D10Multithread_SetMultithreadProtected(threads, TRUE);
        ID3D10Multithread_Release(threads);
    }
    if (wanted) ID3D11Device_QueryInterface(device, &IID_IDXGIDevice2, (void **) &signals);
    if (!shaders() || (wanted && !signals)) {
        ID3D11DeviceContext_Release(context);
        ID3D11Device_Release(device);
        device = NULL;
    }
    return TRUE;
}

ID3D11Device *cg_device(void) {
    InitOnceExecuteOnce(&once, make, NULL, NULL);
    return device;
}

void cg_lock(void *unused) {
    EnterCriticalSection(&section);
}

void cg_unlock(void *unused) {
    LeaveCriticalSection(&section);
}

#define DROP(type, object) if (object) { type##_Release(object); object = NULL; }

static void drop_textures(CgSurface *s) {
    for (int i = 0; i < 2; i++) {
        /* Vulkan's imports hold the memory themselves */
        if (s->handles[i]) CloseHandle(s->handles[i]);
        s->handles[i] = NULL;
        DROP(ID3D11ShaderResourceView, s->views[i])
        DROP(ID3D11RenderTargetView, s->targets[i])
        DROP(ID3D11Texture2D, s->planes[i])
    }
    DROP(ID3D11Texture2D, s->source)
    DROP(ID3D11Texture2D, s->staging)
}

static int make_textures(CgSurface *s) {
    D3D11_TEXTURE2D_DESC d = {(s->width + 1) & ~1, (s->height + 1) & ~1, 1, 1,
                              s->deep ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DEFAULT,
                              D3D11_BIND_SHADER_RESOURCE, 0, 0};
    if (FAILED(ID3D11Device_CreateTexture2D(device, &d, NULL, &s->source))) return 0;
    for (int i = 0; i < 2; i++) {
        D3D11_SHADER_RESOURCE_VIEW_DESC view = {i == 0 ? (s->deep ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM)
                : (s->deep ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM), D3D11_SRV_DIMENSION_TEXTURE2D};
        view.Texture2D.MipLevels = 1;
        if (FAILED(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *) s->source, &view, &s->views[i]))) return 0;
        D3D11_TEXTURE2D_DESC p = {i ? (s->width + 1) / 2 : s->width, i ? (s->height + 1) / 2 : s->height, 1, 1,
                i == 0 ? (s->deep ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R8_UNORM)
                       : (s->deep ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R8G8_UNORM),
                {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0,
                wanted ? D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE : 0};
        if (FAILED(ID3D11Device_CreateTexture2D(device, &p, NULL, &s->planes[i]))) return 0;
        if (FAILED(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *) s->planes[i], NULL, &s->targets[i]))) return 0;
    }
    return 1;
}

int cg_surface_split(CgSurface **surface, ID3D11Texture2D *decoded, UINT slice, int width, int height, int deep) {
    CgSurface *s = *surface;
    if (s && (s->width != width || s->height != height || s->deep != deep)) return 0;
    if (!s) {
        if (!(s = calloc(1, sizeof *s))) return 0;
        s->width = width;
        s->height = height;
        s->deep = deep;
    }
    if (wanted && !s->split && !(s->split = CreateEventA(NULL, FALSE, FALSE, NULL))) {
        if (!*surface) free(s);
        return 0;
    }
    int waits = 0;
    cg_lock(NULL);
    int made = s->source || make_textures(s);
    if (made) {
        D3D11_BOX box = {0, 0, 0, (width + 1) & ~1, (height + 1) & ~1, 1};
        ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource *) s->source, 0, 0, 0, 0,
                                                  (ID3D11Resource *) decoded, slice, &box);
        ID3D11DeviceContext_IASetInputLayout(context, NULL);
        ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_VSSetShader(context, vertex, NULL, 0);
        ID3D11DeviceContext_PSSetShaderResources(context, 0, 2, s->views);
        for (int i = 0; i < 2; i++) {
            D3D11_VIEWPORT view = {0, 0, i ? (width + 1) / 2 : width, i ? (height + 1) / 2 : height, 0, 1};
            ID3D11DeviceContext_OMSetRenderTargets(context, 1, &s->targets[i], NULL);
            ID3D11DeviceContext_RSSetViewports(context, 1, &view);
            ID3D11DeviceContext_PSSetShader(context, pixels[deep][i], NULL, 0);
            ID3D11DeviceContext_Draw(context, 3, 0);
        }
        ID3D11RenderTargetView *no_target = NULL;
        ID3D11ShaderResourceView *no_views[2] = {NULL, NULL};
        ID3D11DeviceContext_OMSetRenderTargets(context, 1, &no_target, NULL);
        ID3D11DeviceContext_PSSetShaderResources(context, 0, 2, no_views);
        /* Vulkan reads with nothing of D3D11's to wait on, so the split is waited for here, on the decoder's thread */
        if (wanted) made = waits = SUCCEEDED(IDXGIDevice2_EnqueueSetEvent(signals, s->split));
        else ID3D11DeviceContext_Flush(context);
    }
    cg_unlock(NULL);
    if (waits) made = WaitForSingleObject(s->split, 1000) == WAIT_OBJECT_0;
    if (!made) {
        if (!*surface) {
            drop_textures(s);
            if (s->split) CloseHandle(s->split);
            free(s);
        }
        return 0;
    }
    *surface = s;
    return 1;
}

HANDLE cg_surface_handle(CgSurface *s, int plane) {
    if (!wanted || !s->planes[plane]) return NULL;
    cg_lock(NULL);
    IDXGIResource1 *resource;
    if (!s->handles[plane]
            && SUCCEEDED(ID3D11Texture2D_QueryInterface(s->planes[plane], &IID_IDXGIResource1, (void **) &resource))) {
        IDXGIResource1_CreateSharedHandle(resource, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL,
                                          &s->handles[plane]);
        IDXGIResource1_Release(resource);
    }
    cg_unlock(NULL);
    return s->handles[plane];
}

int cg_surface_read(CgSurface *s, uint8_t *to, size_t capacity) {
    size_t sample = s->deep ? 2 : 1, luma = (size_t) s->width * sample,
           chroma = (size_t) ((s->width + 1) / 2) * 2 * sample;
    int half = (s->height + 1) / 2;
    if (capacity < luma * s->height + chroma * half) return 0;
    int read = 0;
    cg_lock(NULL);
    D3D11_TEXTURE2D_DESC d;
    ID3D11Texture2D_GetDesc(s->source, &d);
    if (!s->staging) {
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ID3D11Device_CreateTexture2D(device, &d, NULL, &s->staging);
    }
    if (s->staging) {
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *) s->staging, (ID3D11Resource *) s->source);
        D3D11_MAPPED_SUBRESOURCE map;
        if (SUCCEEDED(ID3D11DeviceContext_Map(context, (ID3D11Resource *) s->staging, 0, D3D11_MAP_READ, 0, &map))) {
            const uint8_t *from = map.pData;
            for (int y = 0; y < s->height; y++) memcpy(to + y * luma, from + (size_t) y * map.RowPitch, luma);
            to += luma * s->height;
            from += (size_t) map.RowPitch * d.Height;
            for (int y = 0; y < half; y++) memcpy(to + y * chroma, from + (size_t) y * map.RowPitch, chroma);
            ID3D11DeviceContext_Unmap(context, (ID3D11Resource *) s->staging, 0);
            read = 1;
        }
    }
    cg_unlock(NULL);
    return read;
}

/* -- OpenGL, all on its thread -------------------------------------------------------------------------------------- */

static struct {
    int asked, there;
    HANDLE device;
    DxRegister add;
    DxUnregister remove;
    DxLock lock, unlock;
    GlCopy copy;
    void (APIENTRY *generate)(GLsizei, GLuint *);
    void (APIENTRY *remove_names)(GLsizei, const GLuint *);
    void (APIENTRY *parameter)(GLuint, GLenum, GLint);
} gl;

static int gl_ready(void) {
    if (gl.asked) return gl.there;
    gl.asked = 1;
    HMODULE library = GetModuleHandleA("opengl32.dll");
    if (!library) return 0;
    PROC (WINAPI *find)(LPCSTR) = (PROC (WINAPI *)(LPCSTR)) (void *) GetProcAddress(library, "wglGetProcAddress");
    if (!find) return 0;
    gl.generate = (void *) GetProcAddress(library, "glGenTextures");
    gl.remove_names = (void *) GetProcAddress(library, "glDeleteTextures");
    DxOpen open = (DxOpen) (void *) find("wglDXOpenDeviceNV");
    gl.add = (DxRegister) (void *) find("wglDXRegisterObjectNV");
    gl.remove = (DxUnregister) (void *) find("wglDXUnregisterObjectNV");
    gl.lock = (DxLock) (void *) find("wglDXLockObjectsNV");
    gl.unlock = (DxLock) (void *) find("wglDXUnlockObjectsNV");
    gl.copy = (GlCopy) (void *) find("glCopyImageSubData");
    gl.parameter = (void *) find("glTextureParameteri");
    if (!gl.generate || !gl.remove_names || !open || !gl.add || !gl.remove || !gl.lock || !gl.unlock || !gl.copy
            || !gl.parameter) return 0;
    /* Null on another card than the GL context's */
    gl.device = open(device);
    return gl.there = gl.device != NULL;
}

int cg_surface_copy(CgSurface *s, unsigned luma, unsigned chroma) {
    if (!gl_ready()) return 0;
    int done = 0;
    cg_lock(NULL);
    if (!s->objects[0]) {
        gl.generate(2, s->names);
        for (int i = 0; i < 2; i++) s->objects[i] = gl.add(gl.device, s->planes[i], s->names[i], GL_TEXTURE_2D, 0);
    }
    if (s->objects[0] && s->objects[1] && gl.lock(gl.device, 2, s->objects)) {
        unsigned into[2] = {luma, chroma};
        for (int i = 0; i < 2; i++) {
            /* One level and no mipmap filter, or the copy refuses it as incomplete */
            gl.parameter(s->names[i], GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            gl.copy(s->names[i], GL_TEXTURE_2D, 0, 0, 0, 0, into[i], GL_TEXTURE_2D, 0, 0, 0, 0,
                    i ? (s->width + 1) / 2 : s->width, i ? (s->height + 1) / 2 : s->height, 1);
        }
        gl.unlock(gl.device, 2, s->objects);
        done = 1;
    }
    cg_unlock(NULL);
    return done;
}

void cg_surface_free(CgSurface *s) {
    if (!s) return;
    cg_lock(NULL);
    for (int i = 0; i < 2; i++) if (s->objects[i]) gl.remove(gl.device, s->objects[i]);
    if (s->names[0]) gl.remove_names(2, s->names);
    drop_textures(s);
    cg_unlock(NULL);
    if (s->split) CloseHandle(s->split);
    free(s);
}
