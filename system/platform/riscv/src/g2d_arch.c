#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <g2d_arch.h>

static uint32_t blend_pixel(uint32_t dst, uint32_t src, uint32_t alpha) {
    uint32_t sa = (src >> 24) & 0xff;
    uint32_t a, inv, oa, r, g, b;

    if(sa == 0)
        return dst;
    if(alpha == 0xff && sa == 0xff)
        return src;
    a = (sa * alpha) >> 8;
    if(a == 0)
        return dst;
    oa = (dst >> 24) & 0xff;
    if(oa == 0)
        return (a << 24) | (src & 0x00ffffffu);
    inv = 255 - a;
    oa += (255 - oa) * a / 255;
    r = (((src >> 16) & 0xff) * a + ((dst >> 16) & 0xff) * inv) / 255;
    g = (((src >> 8) & 0xff) * a + ((dst >> 8) & 0xff) * inv) / 255;
    b = ((src & 0xff) * a + (dst & 0xff) * inv) / 255;
    return (oa << 24) | (r << 16) | (g << 8) | b;
}

static int clip_blit(int32_t src_w, int32_t src_h, int32_t* sx, int32_t* sy,
        int32_t* sw, int32_t* sh, int32_t dst_w, int32_t dst_h,
        int32_t* dx, int32_t* dy, int32_t* dw, int32_t* dh) {
    if(*sx < 0) {
        int32_t cut = (int32_t)((int64_t)-*sx * *dw / *sw);
        *dx += cut; *dw -= cut; *sw += *sx; *sx = 0;
    }
    if(*sy < 0) {
        int32_t cut = (int32_t)((int64_t)-*sy * *dh / *sh);
        *dy += cut; *dh -= cut; *sh += *sy; *sy = 0;
    }
    if(*sx + *sw > src_w) {
        int32_t over = *sx + *sw - src_w;
        int32_t cut = (int32_t)((int64_t)over * *dw / *sw);
        *dw -= cut; *sw -= over;
    }
    if(*sy + *sh > src_h) {
        int32_t over = *sy + *sh - src_h;
        int32_t cut = (int32_t)((int64_t)over * *dh / *sh);
        *dh -= cut; *sh -= over;
    }
    if(*sw <= 0 || *sh <= 0 || *dw <= 0 || *dh <= 0)
        return 0;
    if(*dx < 0) {
        int32_t cut = (int32_t)((int64_t)-*dx * *sw / *dw);
        *sx += cut; *sw -= cut; *dx += cut; *dw -= cut;
    }
    if(*dy < 0) {
        int32_t cut = (int32_t)((int64_t)-*dy * *sh / *dh);
        *sy += cut; *sh -= cut; *dy += cut; *dh -= cut;
    }
    if(*dx + *dw > dst_w) {
        int32_t over = *dx + *dw - dst_w;
        int32_t cut = (int32_t)((int64_t)over * *sw / *dw);
        *dw -= over; *sw -= cut;
    }
    if(*dy + *dh > dst_h) {
        int32_t over = *dy + *dh - dst_h;
        int32_t cut = (int32_t)((int64_t)over * *sh / *dh);
        *dh -= over; *sh -= cut;
    }
    return *sw > 0 && *sh > 0 && *dw > 0 && *dh > 0;
}

int32_t arch_g2d_init(void) {
    return 0;
}

int32_t arch_g2d_fill(uint32_t* argb, ewokos_addr_t argb_phy, int32_t argb_w, int32_t argb_h,
        int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    (void)argb_phy;
    if(argb == NULL || argb_w <= 0 || argb_h <= 0 || w <= 0 || h <= 0)
        return 0;
    if(x < 0) { w += x; x = 0; }
    if(y < 0) { h += y; y = 0; }
    if(x + w > argb_w) w = argb_w - x;
    if(y + h > argb_h) h = argb_h - y;
    if(w <= 0 || h <= 0)
        return 0;
    for(int32_t row = 0; row < h; row++) {
        uint32_t* p = argb + (y + row) * argb_w + x;
        for(int32_t col = 0; col < w; col++)
            p[col] = color;
    }
    return 0;
}

int32_t arch_g2d_fill_alpha(uint32_t* argb, int32_t argb_w, int32_t argb_h,
        int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    if(argb == NULL || ((color >> 24) & 0xff) == 0)
        return 0;
    if(x < 0) { w += x; x = 0; }
    if(y < 0) { h += y; y = 0; }
    if(w <= 0 || h <= 0 || x >= argb_w || y >= argb_h)
        return 0;
    if(x + w > argb_w) w = argb_w - x;
    if(y + h > argb_h) h = argb_h - y;
    for(int32_t row = 0; row < h; row++) {
        uint32_t* p = argb + (y + row) * argb_w + x;
        for(int32_t col = 0; col < w; col++)
            p[col] = blend_pixel(p[col], color, 0xff);
    }
    return 0;
}

int32_t arch_g2d_blt(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        uint32_t* dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h,
        int32_t dx, int32_t dy, int32_t dw, int32_t dh) {
    (void)src_phy; (void)dst_phy;
    if(src == NULL || dst == NULL || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0 ||
            sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
        return 0;
    if(!clip_blit(src_w, src_h, &sx, &sy, &sw, &sh, dst_w, dst_h, &dx, &dy, &dw, &dh))
        return 0;
    if(sw == dw && sh == dh) {
        if(src == dst && (dy > sy || (dy == sy && dx > sx))) {
            for(int32_t row = sh - 1; row >= 0; row--)
                memmove(dst + (dy + row) * dst_w + dx, src + (sy + row) * src_w + sx,
                        (size_t)sw * sizeof(uint32_t));
        }
        else {
            for(int32_t row = 0; row < sh; row++)
                memmove(dst + (dy + row) * dst_w + dx, src + (sy + row) * src_w + sx,
                        (size_t)sw * sizeof(uint32_t));
        }
        return 0;
    }
    for(int32_t row = 0; row < dh; row++) {
        int32_t ry = sy + (int32_t)((int64_t)row * sh / dh);
        if(ry >= sy + sh) ry = sy + sh - 1;
        for(int32_t col = 0; col < dw; col++) {
            int32_t rx = sx + (int32_t)((int64_t)col * sw / dw);
            if(rx >= sx + sw) rx = sx + sw - 1;
            dst[(dy + row) * dst_w + dx + col] = src[ry * src_w + rx];
        }
    }
    return 0;
}

int32_t arch_g2d_blt_alpha(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        uint32_t* dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h,
        int32_t dx, int32_t dy, int32_t dw, int32_t dh, uint8_t alpha) {
    (void)src_phy; (void)dst_phy;
    if(src == NULL || dst == NULL || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0 ||
            sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 || alpha == 0)
        return 0;
    if(!clip_blit(src_w, src_h, &sx, &sy, &sw, &sh, dst_w, dst_h, &dx, &dy, &dw, &dh))
        return 0;
    for(int32_t row = 0; row < dh; row++) {
        int32_t ry = sy + (int32_t)((int64_t)row * sh / dh);
        if(ry >= sy + sh) ry = sy + sh - 1;
        for(int32_t col = 0; col < dw; col++) {
            int32_t rx = sx + (int32_t)((int64_t)col * sw / dw);
            if(rx >= sx + sw) rx = sx + sw - 1;
            uint32_t* dp = &dst[(dy + row) * dst_w + dx + col];
            *dp = blend_pixel(*dp, src[ry * src_w + rx], alpha);
        }
    }
    return 0;
}

enum { FIXED_SHIFT = 16, FIXED_ONE = 1 << FIXED_SHIFT, FIXED_MASK = FIXED_ONE - 1 };

static uint32_t scale_lerp(uint32_t a, uint32_t b, uint32_t w1) {
    uint32_t w0 = 256 - w1;
    uint32_t rb = (((a & 0x00ff00ffu) * w0 + (b & 0x00ff00ffu) * w1) >> 8) & 0x00ff00ffu;
    uint32_t ga = (((((a >> 8) & 0x00ff00ffu) * w0 + ((b >> 8) & 0x00ff00ffu) * w1) >> 8)
            & 0x00ff00ffu) << 8;
    return rb | ga;
}

static int scale_scalar(const uint32_t* src, int32_t src_w, int32_t src_h,
        uint32_t* dst, int32_t dst_w, int32_t dst_h, uint32_t inv_x, uint32_t inv_y) {
    int32_t wmax = src_w - 1, hmax = src_h - 1;
    int32_t* x0 = malloc((size_t)dst_w * sizeof(int32_t));
    int32_t* x1 = malloc((size_t)dst_w * sizeof(int32_t));
    uint16_t* fx = malloc((size_t)dst_w * sizeof(uint16_t));
    if(x0 == NULL || x1 == NULL || fx == NULL) {
        free(x0); free(x1); free(fx);
        return -1;
    }
    uint32_t pos = 0;
    for(int32_t j = 0; j < dst_w; j++) {
        int32_t base = (int32_t)(pos >> FIXED_SHIFT);
        uint32_t f = pos & FIXED_MASK;
        if(base >= wmax) { base = wmax; f = 0; }
        x0[j] = base;
        x1[j] = base < wmax ? base + 1 : wmax;
        fx[j] = (uint16_t)((f + 128) >> 8);
        pos += inv_x;
    }
    pos = 0;
    for(int32_t y = 0; y < dst_h; y++) {
        int32_t y0 = (int32_t)(pos >> FIXED_SHIFT);
        uint32_t fy = pos & FIXED_MASK;
        if(y0 >= hmax) { y0 = hmax; fy = 0; }
        int32_t y1 = y0 < hmax ? y0 + 1 : hmax;
        const uint32_t* row0 = src + y0 * src_w;
        const uint32_t* row1 = src + y1 * src_w;
        uint32_t* out = dst + y * dst_w;
        uint32_t fy8 = (fy + 128) >> 8;
        for(int32_t x = 0; x < dst_w; x++) {
            uint32_t top = scale_lerp(row0[x0[x]], row0[x1[x]], fx[x]);
            uint32_t bot = scale_lerp(row1[x0[x]], row1[x1[x]], fx[x]);
            out[x] = scale_lerp(top, bot, fy8);
        }
        pos += inv_y;
    }
    free(x0); free(x1); free(fx);
    return 0;
}

int32_t arch_g2d_scale_inv(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        uint32_t* dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h,
        uint32_t inv_x, uint32_t inv_y) {
    (void)src_phy; (void)dst_phy;
    if(src == NULL || dst == NULL || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0)
        return 0;
    if(src_w == dst_w && src_h == dst_h) {
        memmove(dst, src, (size_t)src_w * src_h * sizeof(uint32_t));
        return 0;
    }
    return scale_scalar(src, src_w, src_h, dst, dst_w, dst_h, inv_x, inv_y);
}

int32_t arch_g2d_scale_to(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        uint32_t* dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h) {
    if(src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0)
        return 0;
    uint32_t inv_x = (uint32_t)(((uint64_t)src_w << FIXED_SHIFT) / (uint32_t)dst_w);
    uint32_t inv_y = (uint32_t)(((uint64_t)src_h << FIXED_SHIFT) / (uint32_t)dst_h);
    return arch_g2d_scale_inv(src, src_phy, src_w, src_h, dst, dst_phy, dst_w, dst_h, inv_x, inv_y);
}

int32_t arch_g2d_gaussian(uint32_t* argb, ewokos_addr_t argb_phy, int32_t width, int32_t height,
        int32_t x, int32_t y, int32_t w, int32_t h, int32_t r) {
    (void)argb_phy;
    if(argb == NULL || width <= 0 || height <= 0 || r <= 0)
        return 0;
    if(x < 0) { w += x; x = 0; }
    if(y < 0) { h += y; y = 0; }
    if(x + w > width) w = width - x;
    if(y + h > height) h = height - y;
    if(w <= 0 || h <= 0)
        return 0;
    if(r > w) r = w;
    if(r > h) r = h;
    uint32_t* line = malloc((size_t)w * sizeof(uint32_t));
    if(line == NULL)
        return -1;
    for(int32_t iy = 0; iy < h; iy++) {
        for(int32_t ix = 0; ix < w; ix++) {
            uint32_t sr = 0, sg = 0, sb = 0, a = 0, count = 0;
            for(int32_t dx = -r; dx <= r; dx++) {
                int32_t nx = ix + dx;
                if(nx < 0 || nx >= w) continue;
                uint32_t p = argb[(y + iy) * width + x + nx];
                a = p >> 24; sr += (p >> 16) & 0xff; sg += (p >> 8) & 0xff; sb += p & 0xff;
                count++;
            }
            line[ix] = (a << 24) | ((sr / count) << 16) | ((sg / count) << 8) | (sb / count);
        }
        for(int32_t ix = 0; ix < w; ix++) {
            uint32_t sr = 0, sg = 0, sb = 0, a = 0, count = 0;
            for(int32_t dy = -r; dy <= r; dy++) {
                int32_t ny = iy + dy;
                if(ny < 0 || ny >= h) continue;
                uint32_t p = dy == 0 ? line[ix] : argb[(y + ny) * width + x + ix];
                a = p >> 24; sr += (p >> 16) & 0xff; sg += (p >> 8) & 0xff; sb += p & 0xff;
                count++;
            }
            argb[(y + iy) * width + x + ix] =
                    (a << 24) | ((sr / count) << 16) | ((sg / count) << 8) | (sb / count);
        }
    }
    free(line);
    return 0;
}

#define FP_BITS 14
#define FP_ONE (1 << FP_BITS)
#define FP_HALF (1 << (FP_BITS - 1))
static const int16_t sin_table[91] = {
    0,286,572,857,1143,1428,1713,1997,2280,2563,2845,3126,3406,3686,3964,4240,
    4516,4790,5063,5334,5604,5872,6138,6402,6664,6924,7182,7438,7692,7943,8192,8438,
    8682,8923,9162,9397,9630,9860,10087,10311,10531,10749,10963,11174,11381,11585,11786,11982,
    12176,12365,12551,12733,12911,13085,13255,13421,13583,13741,13894,14044,14189,14330,14466,14598,
    14726,14849,14968,15082,15191,15296,15396,15491,15582,15668,15749,15826,15897,15964,16026,16083,
    16135,16182,16225,16262,16294,16322,16344,16362,16374,16382,16384
};

static int32_t norm_degree(int32_t degree) {
    return ((degree % 360) + 360) % 360;
}

static int32_t sin_fp(int32_t degree) {
    degree = norm_degree(degree);
    if(degree <= 90) return sin_table[degree];
    if(degree <= 180) return sin_table[180 - degree];
    if(degree <= 270) return -sin_table[degree - 180];
    return -sin_table[360 - degree];
}

static int32_t cos_fp(int32_t degree) {
    return sin_fp(degree + 90);
}

int32_t arch_g2d_rotated_size(int32_t src_w, int32_t src_h, int32_t degree,
        int32_t* dst_w, int32_t* dst_h) {
    if(dst_w == NULL || dst_h == NULL)
        return 0;
    *dst_w = 0; *dst_h = 0;
    if(src_w <= 0 || src_h <= 0)
        return 0;
    degree = norm_degree(degree);
    if(degree % 90 == 0) {
        if(degree == 90 || degree == 270) { *dst_w = src_h; *dst_h = src_w; }
        else { *dst_w = src_w; *dst_h = src_h; }
        return 0;
    }
    int32_t c = cos_fp(degree), s = sin_fp(degree);
    if(c < 0) c = -c;
    if(s < 0) s = -s;
    *dst_w = (int32_t)(((int64_t)src_w * c + (int64_t)src_h * s + FP_ONE - 1) >> FP_BITS);
    *dst_h = (int32_t)(((int64_t)src_w * s + (int64_t)src_h * c + FP_ONE - 1) >> FP_BITS);
    if(*dst_w < 1) *dst_w = 1;
    if(*dst_h < 1) *dst_h = 1;
    return 0;
}

int32_t arch_g2d_rotate(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        uint32_t* dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h, int32_t degree) {
    (void)src_phy; (void)dst_phy;
    if(src == NULL || dst == NULL || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0)
        return 0;
    degree = norm_degree(degree);
    if(degree == 0) {
        if(dst_w < src_w || dst_h < src_h) return 0;
        memmove(dst, src, (size_t)src_w * src_h * sizeof(uint32_t));
        return 0;
    }
    if(degree == 180 && src == dst) {
        uint32_t* lo = src;
        uint32_t* hi = src + (size_t)src_w * src_h - 1;
        while(lo < hi) { uint32_t t = *lo; *lo++ = *hi; *hi-- = t; }
        return 0;
    }
    if(src == dst)
        return 0;
    int32_t bw, bh;
    arch_g2d_rotated_size(src_w, src_h, degree, &bw, &bh);
    if(bw <= 0 || bh <= 0 || dst_w < bw || dst_h < bh)
        return 0;
    memset(dst, 0, (size_t)dst_w * dst_h * sizeof(uint32_t));
    int32_t c = cos_fp(degree), s = sin_fp(degree);
    int32_t scx = (src_w - 1) << (FP_BITS - 1), scy = (src_h - 1) << (FP_BITS - 1);
    int32_t dcx = (bw - 1) << (FP_BITS - 1), dcy = (bh - 1) << (FP_BITS - 1);
    for(int32_t y = 0; y < bh; y++) {
        int64_t dy = (int64_t)y * FP_ONE - dcy;
        for(int32_t x = 0; x < bw; x++) {
            int64_t dx = (int64_t)x * FP_ONE - dcx;
            int64_t sxf = ((dx * c + dy * s) >> FP_BITS) + scx;
            int64_t syf = ((dy * c - dx * s) >> FP_BITS) + scy;
            int32_t sx = (int32_t)((sxf + FP_HALF) >> FP_BITS);
            int32_t sy = (int32_t)((syf + FP_HALF) >> FP_BITS);
            if(sx >= 0 && sx < src_w && sy >= 0 && sy < src_h)
                dst[y * dst_w + x] = src[sy * src_w + sx];
        }
    }
    return 0;
}

int32_t arch_g2d_fill_triangle(uint32_t* argb, ewokos_addr_t argb_phy, int32_t argb_w, int32_t argb_h,
        int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3,
        int32_t clip_x, int32_t clip_y, int32_t clip_w, int32_t clip_h, uint32_t color) {
    int32_t x0 = x1, y0 = y1, xa = x2, ya = y2, xb = x3, yb = y3, t;
    if(argb == NULL || ((color >> 24) & 0xff) == 0)
        return 0;
    if(y0 > ya) { t = x0; x0 = xa; xa = t; t = y0; y0 = ya; ya = t; }
    if(y0 > yb) { t = x0; x0 = xb; xb = t; t = y0; y0 = yb; yb = t; }
    if(ya > yb) { t = xa; xa = xb; xb = t; t = ya; ya = yb; yb = t; }
    if(yb == y0)
        return 0;
    int32_t xmin = 0, ymin = 0, xmax = argb_w - 1, ymax = argb_h - 1;
    if(clip_w > 0 && clip_h > 0) {
        xmin = clip_x; ymin = clip_y; xmax = clip_x + clip_w - 1; ymax = clip_y + clip_h - 1;
        if(xmin < 0) xmin = 0;
        if(ymin < 0) ymin = 0;
        if(xmax >= argb_w) xmax = argb_w - 1;
        if(ymax >= argb_h) ymax = argb_h - 1;
    }
    float s01 = ya > y0 ? (float)(xa - x0) / (float)(ya - y0) : 0.0f;
    float s02 = (float)(xb - x0) / (float)(yb - y0);
    float s12 = yb > ya ? (float)(xb - xa) / (float)(yb - ya) : 0.0f;
    int32_t first = y0 > ymin ? y0 : ymin, last = yb < ymax ? yb : ymax;
    for(int32_t y = first; y <= last; y++) {
        float xl = y == y0 && ya == y0 ? (float)xa :
                (y <= ya ? (float)x0 + s01 * (y - y0) : (float)xa + s12 * (y - ya));
        float xr = (float)x0 + s02 * (y - y0), tmp;
        if(xl > xr) { tmp = xl; xl = xr; xr = tmp; }
        int32_t xs = xl >= 0 ? (int32_t)(xl + 0.5f) : (int32_t)(xl - 0.5f);
        int32_t xe = xr >= 0 ? (int32_t)(xr + 0.5f) : (int32_t)(xr - 0.5f);
        if(xs < xmin) xs = xmin;
        if(xe > xmax) xe = xmax;
        if(xe < xs) continue;
        if(((color >> 24) & 0xff) == 0xff)
            arch_g2d_fill(argb, argb_phy, argb_w, argb_h, xs, y, xe - xs + 1, 1, color);
        else
            arch_g2d_fill_alpha(argb, argb_w, argb_h, xs, y, xe - xs + 1, 1, color);
    }
    return 0;
}
