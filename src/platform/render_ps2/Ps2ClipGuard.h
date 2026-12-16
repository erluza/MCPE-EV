#pragma once
// Shared homogeneous clipping + VU0 transform helpers for the PS2 GL layer
// and the fast-draw paths. Header-only with `static inline`, same idiom as
// McIoPS2.h, so no CMake change is needed.
//
// The GS rasterizer has no clipping and its XYZ2 coordinate field is 12.4
// fixed-point: with the standard gsKit offset, only roughly +/-1700 px around
// the framebuffer are representable. Coordinates outside that window WRAP
// AROUND and produce giant garbage triangles that cover half the screen.
// Clamping projected coords (the first attempt) keeps coords in range but
// shifts vertices without re-deriving UVs -> textures visibly stretch when
// close to walls. The correct fix is to clip triangles in homogeneous clip
// space against FIVE planes before the perspective divide:
//
//   plane 0:  w >= PS2_NEAR_CLIP_W          (near; keeps 1/w finite)
//   plane 1:  x >= -gx*w   plane 2: x <= gx*w   (horizontal guard band)
//   plane 3:  y >= -gy*w   plane 4: y <= gy*w   (vertical guard band)
//
// where gx/gy = 1 + 2*PS2_GUARD_BAND_PX/screenDim map the guard band into
// NDC. After clipping, |x/w| <= gx, so every projected coordinate is inside
// the representable window by construction — no clamping, no UV distortion.
// Interpolating attributes in clip space (before the divide) is the
// perspective-correct way to clip.
//
// Cost control: outcodes give trivial accept (no clipping work for the vast
// majority of triangles) and trivial reject (whole triangle outside one
// plane). Only triangles that actually straddle a plane pay for the
// Sutherland-Hodgman pass.
#if defined(PS2_PLATFORM) || defined(PLATFORM_PS2) || defined(__PS2__)

#include <libvux.h>

// Small so the in-hand block/item (drawn with zNear 0.05, but with geometry
// that can sit closer than that) is not visibly cut. The lateral guard
// planes bound the projected coords regardless of how small w gets, so this
// no longer needs to be large to prevent coordinate wrap-around. 0.005 still
// nicked the hand mesh on hardware; 0.001 matches the old pre-clipping look.
#define PS2_NEAR_CLIP_W   0.001f
#define PS2_GUARD_BAND_PX 1024.0f
#define PS2_CLIP_MAX_POLY 9

// Vertex RGB -> GS modulate value for TEXTURED draws. GS MODULATE computes
// texel*color/128 (0x80 = 1.0), so raw 0-255 colors render ~2x too bright.
//
// PS2_TEXCOL — 3D world draws. (c*3)>>2 maps 255 -> 191 = ~1.5x: boosts the
// world (which otherwise looks too dark with the GL-exact 1.0). 1.75x was
// tried and saturates bright textures: sand texels (~220) * 1.75 clamp to
// white and the per-face shading flattens out. 1.5x is the usable maximum.
//
// PS2_TEXCOL_GUI — ortho/2D GUI draws (HUD, menus, hotbar/inventory icons,
// fonts). GUI has no lightmap darkening to compensate, so the world boost
// would oversaturate bright icons (sand). c>>1 maps 255 -> 127 ~= 0x80 = 1.0:
// textures draw at their exact asset colors.
//
// Tune here only; alpha stays a separate >>1 (0x80 = opaque).
#define PS2_TEXCOL(c)     ((unsigned char)(((unsigned)(c) * 3) >> 2))
#define PS2_TEXCOL_GUI(c) ((unsigned char)((unsigned)(c) >> 1))

// Last-resort clamp into the guard band. After the homogeneous clipping
// below, projected coords are in range by construction; this only protects
// paths that project without clipping (ortho-ish helpers in gles_ps2.cpp).
static inline float ps2_clamp_guard(float v, float screenDim) {
    if (v < -PS2_GUARD_BAND_PX) return -PS2_GUARD_BAND_PX;
    if (v > screenDim + PS2_GUARD_BAND_PX) return screenDim + PS2_GUARD_BAND_PX;
    return v;
}

// Conservative screen-space reject: all 3 projected verts on same side of
// the viewport. Saves GS queue space and DMA bandwidth for triangles the GS
// scissor would discard anyway.
static inline bool ps2_tri_offscreen(float x0, float y0,
                                     float x1, float y1,
                                     float x2, float y2,
                                     float w, float h) {
    return (x0 < 0.0f && x1 < 0.0f && x2 < 0.0f) ||
           (y0 < 0.0f && y1 < 0.0f && y2 < 0.0f) ||
           (x0 > w    && x1 > w    && x2 > w   ) ||
           (y0 > h    && y1 > h    && y2 > h   );
}

// Clip-space vertex with the attributes near clipping must interpolate.
struct ClipVert {
    float cx, cy, cz, cw;
    float u, v;   // raw (not premultiplied by q)
    unsigned char r, g, bl, a;
};

static inline ClipVert lerp_cv(const ClipVert& p, const ClipVert& q, float t) {
    ClipVert c;
    c.cx = p.cx + t*(q.cx-p.cx); c.cy = p.cy + t*(q.cy-p.cy);
    c.cz = p.cz + t*(q.cz-p.cz); c.cw = p.cw + t*(q.cw-p.cw);
    c.u  = p.u  + t*(q.u -p.u ); c.v  = p.v  + t*(q.v -p.v );
    c.r  = (unsigned char)((float)p.r  + t*((float)q.r -(float)p.r ));
    c.g  = (unsigned char)((float)p.g  + t*((float)q.g -(float)p.g ));
    c.bl = (unsigned char)((float)p.bl + t*((float)q.bl-(float)p.bl));
    c.a  = (unsigned char)((float)p.a  + t*((float)q.a -(float)p.a ));
    return c;
}

// Outcode bit i set == vertex outside plane i (signed distance < 0). The
// distances are linear in homogeneous coords, so AND of all 3 outcodes != 0
// (all verts outside the SAME plane) is a correct whole-triangle reject and
// OR == 0 is a correct whole-triangle accept.
static inline int ps2_clip_outcode(float cx, float cy, float cw, float gx, float gy) {
    int c = 0;
    if (cw - PS2_NEAR_CLIP_W < 0.0f) c |= 1;
    if (cx + gx * cw < 0.0f) c |= 2;
    if (gx * cw - cx < 0.0f) c |= 4;
    if (cy + gy * cw < 0.0f) c |= 8;
    if (gy * cw - cy < 0.0f) c |= 16;
    return c;
}

static inline float ps2_plane_dist(const ClipVert& v, int plane, float gx, float gy) {
    switch (plane) {
        case 0:  return v.cw - PS2_NEAR_CLIP_W;
        case 1:  return v.cx + gx * v.cw;
        case 2:  return gx * v.cw - v.cx;
        case 3:  return v.cy + gy * v.cw;
        default: return gy * v.cw - v.cy;
    }
}

// Sutherland-Hodgman: clip the polygon in `poly` (n verts, triangle input)
// against every plane whose bit is set in `mask`. Returns the new vertex
// count (0 == fully clipped). Each plane adds at most one vertex, so a
// triangle grows to at most 8 verts; PS2_CLIP_MAX_POLY leaves slack.
static inline int ps2_clip_poly_guard(ClipVert* poly, int n, int mask, float gx, float gy) {
    ClipVert tmp[PS2_CLIP_MAX_POLY];
    for (int plane = 0; plane < 5; plane++) {
        if (n < 3) break;
        if (!(mask & (1 << plane))) continue;
        int m = 0;
        for (int i = 0; i < n; i++) {
            const ClipVert& a = poly[i];
            const ClipVert& b = poly[(i + 1) % n];
            float da = ps2_plane_dist(a, plane, gx, gy);
            float db = ps2_plane_dist(b, plane, gx, gy);
            if (da >= 0.0f) {
                tmp[m++] = a;
                if (db < 0.0f)
                    tmp[m++] = lerp_cv(a, b, da / (da - db));
            } else if (db >= 0.0f) {
                tmp[m++] = lerp_cv(a, b, da / (da - db));
            }
        }
        n = m;
        for (int i = 0; i < n; i++) poly[i] = tmp[i];
    }
    return n >= 3 ? n : 0;
}

// Transform 3 vertices with the matrix loaded into VU0 registers ONCE.
// Vu0ApplyMatrix reloads all 4 matrix rows for every vertex (12 lqc2 per
// triangle); this does 4 matrix loads + 3 vector loads/stores per triangle.
// Same math as Vu0ApplyMatrix: out = m0*x + m1*y + m2*z + m3*w.
// All pointers must be 16-byte aligned (VU_VECTOR/VU_MATRIX already are).
static inline void ps2_vu0_xform3(const VU_MATRIX* m,
                                  const VU_VECTOR* v0, const VU_VECTOR* v1, const VU_VECTOR* v2,
                                  VU_VECTOR* o0, VU_VECTOR* o1, VU_VECTOR* o2)
{
    asm volatile(
        "lqc2         $vf4, 0x00(%3)      \n"
        "lqc2         $vf5, 0x10(%3)      \n"
        "lqc2         $vf6, 0x20(%3)      \n"
        "lqc2         $vf7, 0x30(%3)      \n"
        "lqc2         $vf8, 0x00(%4)      \n"
        "lqc2         $vf9, 0x00(%5)      \n"
        "lqc2         $vf10, 0x00(%6)     \n"
        "vmulax.xyzw  $ACC, $vf4, $vf8x   \n"
        "vmadday.xyzw $ACC, $vf5, $vf8y   \n"
        "vmaddaz.xyzw $ACC, $vf6, $vf8z   \n"
        "vmaddw.xyzw  $vf11, $vf7, $vf8w  \n"
        "vmulax.xyzw  $ACC, $vf4, $vf9x   \n"
        "vmadday.xyzw $ACC, $vf5, $vf9y   \n"
        "vmaddaz.xyzw $ACC, $vf6, $vf9z   \n"
        "vmaddw.xyzw  $vf12, $vf7, $vf9w  \n"
        "vmulax.xyzw  $ACC, $vf4, $vf10x  \n"
        "vmadday.xyzw $ACC, $vf5, $vf10y  \n"
        "vmaddaz.xyzw $ACC, $vf6, $vf10z  \n"
        "vmaddw.xyzw  $vf13, $vf7, $vf10w \n"
        "sqc2         $vf11, 0x00(%0)     \n"
        "sqc2         $vf12, 0x00(%1)     \n"
        "sqc2         $vf13, 0x00(%2)     \n"
        :
        : "r"(o0), "r"(o1), "r"(o2), "r"(m), "r"(v0), "r"(v1), "r"(v2)
        : "memory"
    );
}

// 4-vertex variant for the Tesselator quad pattern [v0,v1,v2,v0,v2,v3]:
// transforming the 4 unique vertices once saves a third of the transform
// work versus processing the 6 expanded triangle vertices.
static inline void ps2_vu0_xform4(const VU_MATRIX* m,
                                  const VU_VECTOR* v0, const VU_VECTOR* v1,
                                  const VU_VECTOR* v2, const VU_VECTOR* v3,
                                  VU_VECTOR* o0, VU_VECTOR* o1,
                                  VU_VECTOR* o2, VU_VECTOR* o3)
{
    asm volatile(
        "lqc2         $vf4, 0x00(%4)      \n"
        "lqc2         $vf5, 0x10(%4)      \n"
        "lqc2         $vf6, 0x20(%4)      \n"
        "lqc2         $vf7, 0x30(%4)      \n"
        "lqc2         $vf8, 0x00(%5)      \n"
        "lqc2         $vf9, 0x00(%6)      \n"
        "lqc2         $vf10, 0x00(%7)     \n"
        "lqc2         $vf11, 0x00(%8)     \n"
        "vmulax.xyzw  $ACC, $vf4, $vf8x   \n"
        "vmadday.xyzw $ACC, $vf5, $vf8y   \n"
        "vmaddaz.xyzw $ACC, $vf6, $vf8z   \n"
        "vmaddw.xyzw  $vf12, $vf7, $vf8w  \n"
        "vmulax.xyzw  $ACC, $vf4, $vf9x   \n"
        "vmadday.xyzw $ACC, $vf5, $vf9y   \n"
        "vmaddaz.xyzw $ACC, $vf6, $vf9z   \n"
        "vmaddw.xyzw  $vf13, $vf7, $vf9w  \n"
        "vmulax.xyzw  $ACC, $vf4, $vf10x  \n"
        "vmadday.xyzw $ACC, $vf5, $vf10y  \n"
        "vmaddaz.xyzw $ACC, $vf6, $vf10z  \n"
        "vmaddw.xyzw  $vf14, $vf7, $vf10w \n"
        "vmulax.xyzw  $ACC, $vf4, $vf11x  \n"
        "vmadday.xyzw $ACC, $vf5, $vf11y  \n"
        "vmaddaz.xyzw $ACC, $vf6, $vf11z  \n"
        "vmaddw.xyzw  $vf15, $vf7, $vf11w \n"
        "sqc2         $vf12, 0x00(%0)     \n"
        "sqc2         $vf13, 0x00(%1)     \n"
        "sqc2         $vf14, 0x00(%2)     \n"
        "sqc2         $vf15, 0x00(%3)     \n"
        :
        : "r"(o0), "r"(o1), "r"(o2), "r"(o3), "r"(m),
          "r"(v0), "r"(v1), "r"(v2), "r"(v3)
        : "memory"
    );
}

#endif // PS2_PLATFORM
