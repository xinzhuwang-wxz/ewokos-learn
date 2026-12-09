#include <bsp/bsp_g2d.h>
#include <g2d_arch.h>
#include <g2dclient/g2dclient.h>

int32_t bsp_g2d_init(void) { return arch_g2d_init(); }
uint32_t bsp_g2d_clock_hz(void) { return 0; }
uint32_t bsp_g2d_version(void) { return 0; }
int32_t bsp_g2d_cmd(int argc, char** argv, char* buf, uint32_t len) {
    (void)argc; (void)argv; (void)buf; (void)len;
    return -1;
}

int32_t bsp_g2d_fill(uint32_t* argb, ewokos_addr_t argb_phy, int32_t argb_w, int32_t argb_h,
        int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    return arch_g2d_fill(argb, argb_phy, argb_w, argb_h, x, y, w, h, color);
}

int32_t bsp_g2d_fill_alpha(uint32_t* argb, ewokos_addr_t argb_phy, int32_t argb_w, int32_t argb_h,
        int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    (void)argb_phy;
    return arch_g2d_fill_alpha(argb, argb_w, argb_h, x, y, w, h, color);
}

int32_t bsp_g2d_fill_triangle(uint32_t* argb, ewokos_addr_t argb_phy, int32_t argb_w, int32_t argb_h,
        int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3, uint32_t color) {
    return arch_g2d_fill_triangle(argb, argb_phy, argb_w, argb_h,
            x1, y1, x2, y2, x3, y3, 0, 0, 0, 0, color);
}

int32_t bsp_g2d_blt(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        uint32_t* dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h,
        int32_t dx, int32_t dy, int32_t dw, int32_t dh) {
    return arch_g2d_blt(src, src_phy, src_w, src_h, sx, sy, sw, sh,
            dst, dst_phy, dst_w, dst_h, dx, dy, dw, dh);
}

int32_t bsp_g2d_blt_phy(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        ewokos_addr_t dst_phy, uint32_t dst_size, int32_t dst_w, int32_t dst_h, uint32_t dst_pitch,
        int32_t dx, int32_t dy, int32_t dw, int32_t dh) {
    (void)src; (void)src_phy; (void)src_w; (void)src_h; (void)sx; (void)sy; (void)sw; (void)sh;
    (void)dst_phy; (void)dst_size; (void)dst_w; (void)dst_h; (void)dst_pitch;
    (void)dx; (void)dy; (void)dw; (void)dh;
    return G2D_ERR_NOT_SUPPORTED;
}

int32_t bsp_g2d_rotate_phy(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        ewokos_addr_t dst_phy, uint32_t dst_size, int32_t dst_w, int32_t dst_h, uint32_t dst_pitch,
        int32_t dx, int32_t dy, int32_t degree) {
    (void)src; (void)src_phy; (void)src_w; (void)src_h; (void)sx; (void)sy; (void)sw; (void)sh;
    (void)dst_phy; (void)dst_size; (void)dst_w; (void)dst_h; (void)dst_pitch;
    (void)dx; (void)dy; (void)degree;
    return G2D_ERR_NOT_SUPPORTED;
}

int32_t bsp_g2d_blt_alpha(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        uint32_t* dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h,
        int32_t dx, int32_t dy, int32_t dw, int32_t dh, uint8_t alpha) {
    return arch_g2d_blt_alpha(src, src_phy, src_w, src_h, sx, sy, sw, sh,
            dst, dst_phy, dst_w, dst_h, dx, dy, dw, dh, alpha);
}

int32_t bsp_g2d_scale_to(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        uint32_t* dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h) {
    return arch_g2d_scale_to(src, src_phy, src_w, src_h, dst, dst_phy, dst_w, dst_h);
}

int32_t bsp_g2d_rotated_size(int32_t src_w, int32_t src_h, int32_t degree,
        int32_t* dst_w, int32_t* dst_h) {
    return arch_g2d_rotated_size(src_w, src_h, degree, dst_w, dst_h);
}

int32_t bsp_g2d_rotate(uint32_t* src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        uint32_t* dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h, int32_t degree) {
    return arch_g2d_rotate(src, src_phy, src_w, src_h, dst, dst_phy, dst_w, dst_h, degree);
}

int32_t bsp_g2d_gaussian_blur(uint32_t* argb, ewokos_addr_t argb_phy, uint32_t* tmp,
        ewokos_addr_t tmp_phy, int32_t argb_w, int32_t argb_h,
        int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius) {
    (void)tmp; (void)tmp_phy;
    return arch_g2d_gaussian(argb, argb_phy, argb_w, argb_h, x, y, w, h, radius);
}
