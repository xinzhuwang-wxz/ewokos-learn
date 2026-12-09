#include <graph/graph_arch.h>
#include <g2d_arch.h>
#include <string.h>

static int clip_pair(graph_t* src, grect_t* sr, graph_t* dst, grect_t* dr,
        int32_t dx, int32_t dy) {
    graph_insect(dst, dr);
    if(dst->clip.w > 0 && dst->clip.h > 0)
        grect_insect(&dst->clip, dr);
    sr->x += dr->x - dx;
    sr->y += dr->y - dy;
    sr->w -= dr->x - dx;
    sr->h -= dr->y - dy;
    return graph_insect_with(src, sr, dst, dr);
}

int graph_fill_arch(graph_t* g, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    if(g == NULL || g->buffer == NULL || w <= 0 || h <= 0)
        return -1;
    grect_t r = {x, y, w, h};
    if(!graph_insect(g, &r))
        return 0;
    if(g->clip.w > 0 && g->clip.h > 0)
        grect_insect(&g->clip, &r);
    if(r.w <= 0 || r.h <= 0)
        return 0;
    if((color >> 24) == 0xff)
        return arch_g2d_fill(g->buffer, 0, g->w, g->h, r.x, r.y, r.w, r.h, color);
    return arch_g2d_fill_alpha(g->buffer, g->w, g->h, r.x, r.y, r.w, r.h, color);
}

int graph_fill_triangle_arch(graph_t* g, int32_t x1, int32_t y1, int32_t x2, int32_t y2,
        int32_t x3, int32_t y3, uint32_t color) {
    if(g == NULL || g->buffer == NULL)
        return -1;
    if((color >> 24) == 0)
        return 0;
    return arch_g2d_fill_triangle(g->buffer, 0, g->w, g->h, x1, y1, x2, y2, x3, y3,
            g->clip.x, g->clip.y, g->clip.w, g->clip.h, color);
}

int graph_triangle_arch(graph_t* g, int32_t x1, int32_t y1, int32_t x2, int32_t y2,
        int32_t x3, int32_t y3, uint32_t color) {
    (void)g; (void)x1; (void)y1; (void)x2; (void)y2; (void)x3; (void)y3; (void)color;
    return -1;
}

int graph_blt_arch(graph_t* src, int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        graph_t* dst, int32_t dx, int32_t dy, int32_t dw, int32_t dh) {
    if(src == NULL || dst == NULL || src->buffer == NULL || dst->buffer == NULL ||
            sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
        return -1;
    grect_t sr = {sx, sy, sw, sh}, dr = {dx, dy, dw, dh};
    if(!clip_pair(src, &sr, dst, &dr, dx, dy))
        return 0;
    return arch_g2d_blt(src->buffer, 0, src->w, src->h, sr.x, sr.y, sr.w, sr.h,
            dst->buffer, 0, dst->w, dst->h, dr.x, dr.y, dr.w, dr.h);
}

int graph_blt_alpha_arch(graph_t* src, int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        graph_t* dst, int32_t dx, int32_t dy, int32_t dw, int32_t dh, uint8_t alpha) {
    if(src == NULL || dst == NULL || src->buffer == NULL || dst->buffer == NULL ||
            sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
        return -1;
    if(alpha == 0)
        return 0;
    grect_t sr = {sx, sy, sw, sh}, dr = {dx, dy, dw, dh};
    if(!clip_pair(src, &sr, dst, &dr, dx, dy))
        return 0;
    return arch_g2d_blt_alpha(src->buffer, 0, src->w, src->h, sr.x, sr.y, sr.w, sr.h,
            dst->buffer, 0, dst->w, dst->h, dr.x, dr.y, dr.w, dr.h, alpha);
}

int graph_blt_alpha_mask_arch(graph_t* src, int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        graph_t* dst, int32_t dx, int32_t dy, int32_t dw, int32_t dh) {
    if(src == NULL || dst == NULL || src->buffer == NULL || dst->buffer == NULL ||
            sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
        return -1;
    grect_t sr = {sx, sy, sw, sh}, dr = {dx, dy, dw, dh};
    if(!clip_pair(src, &sr, dst, &dr, dx, dy))
        return 0;
    for(int32_t y = 0; y < sr.h; y++) {
        for(int32_t x = 0; x < sr.w; x++) {
            uint32_t s = src->buffer[(sr.y + y) * src->w + sr.x + x];
            uint32_t* d = &dst->buffer[(dr.y + y) * dst->w + dr.x + x];
            uint32_t sa = s >> 24, da = *d >> 24;
            if(sa == 0)
                *d = 0;
            else if(da > sa)
                *d = (*d & 0x00ffffffu) | (sa << 24);
        }
    }
    return 0;
}

int graph_gaussian_blur_arch(graph_t* g, int x, int y, int w, int h, int r) {
    if(g == NULL || g->buffer == NULL)
        return -1;
    if(r <= 0)
        return 0;
    grect_t ir = {x, y, w, h};
    if(!graph_insect(g, &ir))
        return 0;
    return arch_g2d_gaussian(g->buffer, 0, g->w, g->h, ir.x, ir.y, ir.w, ir.h, r);
}

static int scale_graph(graph_t* g, graph_t* dst, double scale) {
    if(g == NULL || dst == NULL || g->buffer == NULL || dst->buffer == NULL || scale <= 0.0 ||
            dst->w < (int)(g->w * scale) || dst->h < (int)(g->h * scale))
        return -1;
    uint32_t inv = (uint32_t)(65536.0 / scale);
    return arch_g2d_scale_inv(g->buffer, 0, g->w, g->h,
            dst->buffer, 0, dst->w, dst->h, inv, inv);
}

int graph_scale_tof_arch(graph_t* g, graph_t* dst, double scale) {
    return scale_graph(g, dst, scale);
}

int graph_scale_tof_fast_arch(graph_t* g, graph_t* dst, double scale) {
    return scale_graph(g, dst, scale);
}

int graph_rotate_to_arch(graph_t* g, graph_t* ret, int rot) {
    if(g == NULL || ret == NULL || g->buffer == NULL || ret->buffer == NULL)
        return -1;
    if(rot == G_ROTATE_90 || rot == G_ROTATE_270) {
        if(ret->w < g->h || ret->h < g->w)
            return -1;
    }
    else if(rot == G_ROTATE_180) {
        if(ret->w < g->w || ret->h < g->h)
            return -1;
    }
    else
        return -1;
    return arch_g2d_rotate(g->buffer, 0, g->w, g->h,
            ret->buffer, 0, ret->w, ret->h, rot * 90);
}

static uint8_t rgb_y(uint32_t p) {
    return (uint8_t)((306 * ((p >> 16) & 0xff) + 601 * ((p >> 8) & 0xff) + 117 * (p & 0xff)) >> 10);
}

static void rgb_uv(uint32_t p, uint8_t* uv) {
    int32_t r = (p >> 16) & 0xff, g = (p >> 8) & 0xff, b = p & 0xff;
    uv[0] = (uint8_t)(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
    uv[1] = (uint8_t)(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
}

int argb_2_nv12_arch(uint8_t* out, uint32_t* in, int w, int h) {
    if(out == NULL || in == NULL || w <= 0 || h <= 0)
        return -1;
    uint8_t* ys = out;
    uint8_t* uv = out + w * h;
    for(int y = 0; y < h; y++) {
        for(int x = 0; x < w; x++)
            ys[y * w + x] = rgb_y(in[(h - 1 - y) * w + (w - 1 - x)]);
    }
    for(int y = 0; y < h; y += 2) {
        for(int x = 0; x < w; x += 2)
            rgb_uv(in[(h - 1 - y) * w + (w - 1 - x)], uv + (y / 2) * w + x);
    }
    return 0;
}

static uint16_t rgb_555(uint32_t p) {
    return (uint16_t)((((p >> 16) & 0xff) >> 3) << 10 |
            ((((p >> 8) & 0xff) >> 3) << 5) | ((p & 0xff) >> 3));
}

static uint32_t expand_555(uint16_t p) {
    uint32_t r = (p >> 10) & 0x1f, g = (p >> 5) & 0x1f, b = p & 0x1f;
    r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2);
    return 0xff000000u | (r << 16) | (g << 8) | b;
}

int argb_2_rgb15_arch(uint16_t* out, uint32_t* in, int w, int h) {
    if(out == NULL || in == NULL || w <= 0 || h <= 0)
        return -1;
    for(int y = 0; y < h; y++)
        for(int x = 0; x < w; x++)
            out[y * w + x] = rgb_555(in[(h - 1 - y) * w + (w - 1 - x)]);
    return 0;
}

int rgb15_2_argb_arch(uint32_t* out, uint16_t* in, int w, int h) {
    if(out == NULL || in == NULL || w <= 0 || h <= 0)
        return -1;
    for(int i = 0; i < w * h; i++)
        out[i] = expand_555(in[i]);
    return 0;
}

int argb_2_rgb24_arch(uint32_t* out, uint32_t* in, int w, int h) {
    if(out == NULL || in == NULL || w <= 0 || h <= 0)
        return -1;
    for(int i = 0; i < w * h; i++)
        out[i] = in[i] & 0x00ffffffu;
    return 0;
}

int rgb24_2_argb_arch(uint32_t* out, uint32_t* in, int w, int h) {
    if(out == NULL || in == NULL || w <= 0 || h <= 0)
        return -1;
    for(int i = 0; i < w * h; i++)
        out[i] = 0xff000000u | (in[i] & 0x00ffffffu);
    return 0;
}

int rgb24be_2_argb_arch(uint32_t* out, const uint8_t* in, int bpr, int w, int h) {
    if(out == NULL || in == NULL || w <= 0 || h <= 0 || bpr < w * 4)
        return -1;
    for(int y = 0; y < h; y++) {
        const uint8_t* row = in + y * bpr;
        for(int x = 0; x < w; x++) {
            const uint8_t* p = row + x * 4;
            out[y * w + x] = 0xff000000u | ((uint32_t)p[1] << 16) |
                    ((uint32_t)p[2] << 8) | p[3];
        }
    }
    return 0;
}

int rgb15be_2_argb_arch(uint32_t* out, const uint8_t* in, int bpr, int w, int h) {
    if(out == NULL || in == NULL || w <= 0 || h <= 0 || bpr < w * 2)
        return -1;
    for(int y = 0; y < h; y++) {
        const uint8_t* row = in + y * bpr;
        for(int x = 0; x < w; x++) {
            const uint8_t* p = row + x * 2;
            out[y * w + x] = expand_555(((uint16_t)p[0] << 8) | p[1]);
        }
    }
    return 0;
}
