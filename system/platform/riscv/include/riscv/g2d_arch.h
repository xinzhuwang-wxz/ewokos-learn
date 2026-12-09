#ifndef ARCH_G2D_H
#define ARCH_G2D_H

#include <stdint.h>
#include <ewoksys/ewokdef.h>

int32_t arch_g2d_init(void);
int32_t arch_g2d_fill(uint32_t* argb, ewokos_addr_t argb_phy, int32_t argb_w, int32_t argb_h,
        int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
int32_t arch_g2d_fill_alpha(uint32_t* argb, int32_t argb_w, int32_t argb_h,
        int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
int32_t arch_g2d_blt(uint32_t* argb_src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        uint32_t* argb_dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h,
        int32_t dx, int32_t dy, int32_t dw, int32_t dh);
int32_t arch_g2d_blt_alpha(uint32_t* argb_src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        int32_t sx, int32_t sy, int32_t sw, int32_t sh,
        uint32_t* argb_dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h,
        int32_t dx, int32_t dy, int32_t dw, int32_t dh, uint8_t alpha);
int32_t arch_g2d_gaussian(uint32_t* argb, ewokos_addr_t argb_phy, int32_t argb_w, int32_t argb_h,
        int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius);
int32_t arch_g2d_scale_to(uint32_t* argb_src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        uint32_t* argb_dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h);
int32_t arch_g2d_scale_inv(uint32_t* argb_src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        uint32_t* argb_dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h,
        uint32_t inv_x, uint32_t inv_y);
int32_t arch_g2d_rotated_size(int32_t src_w, int32_t src_h, int32_t degree,
        int32_t* dst_w, int32_t* dst_h);
int32_t arch_g2d_rotate(uint32_t* argb_src, ewokos_addr_t src_phy, int32_t src_w, int32_t src_h,
        uint32_t* argb_dst, ewokos_addr_t dst_phy, int32_t dst_w, int32_t dst_h, int32_t degree);
int32_t arch_g2d_fill_triangle(uint32_t* argb, ewokos_addr_t argb_phy, int32_t argb_w, int32_t argb_h,
        int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3,
        int32_t clip_x, int32_t clip_y, int32_t clip_w, int32_t clip_h, uint32_t color);

#endif
