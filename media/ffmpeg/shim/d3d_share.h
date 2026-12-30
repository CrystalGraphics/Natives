/* Decoded D3D11 frames as two plain textures OpenGL takes (WGL_NV_DX_interop2): the zero copy path on Windows. */
#ifndef CG_D3D_SHARE_H
#define CG_D3D_SHARE_H
#include <d3d11.h>
#include <stdint.h>

typedef struct CgSurface CgSurface;

/* The one device every sharing decoder uses, made on first use; null where it cannot be. Its immediate context is
 * guarded by cg_lock, which FFmpeg is given as its own. */
ID3D11Device *cg_device(void);
void cg_lock(void *unused);
void cg_unlock(void *unused);

/* Splits slice of a decoder's NV12 or P010 array into *surface, made or remade to fit. 0 where it cannot. */
int cg_surface_split(CgSurface **surface, ID3D11Texture2D *decoded, UINT slice, int width, int height, int deep);

/* The planes as tight rows, luma then interleaved chroma, at most capacity bytes. Any thread. */
int cg_surface_read(CgSurface *surface, uint8_t *to, size_t capacity);

/* Copies both planes into the GL textures named. The GL thread's; 0 where the driver will not share. */
int cg_surface_copy(CgSurface *surface, unsigned luma, unsigned chroma);

/* The GL thread's, where it has ever been copied; any thread's otherwise. */
void cg_surface_free(CgSurface *surface);
#endif
