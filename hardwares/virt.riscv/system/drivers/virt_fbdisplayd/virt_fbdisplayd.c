#include <stdint.h>
#include <string.h>
#include <displayd/displayd.h>
#include <graph/graph.h>
#include <bsp/bsp_fb.h>
#include <bsp/virtio_gpu.h>

static uint32_t flush(const disp_info_t* fbinfo, const graph_t* g) {
    if(fbinfo->depth != 32)
        return 0;
    if((uintptr_t)fbinfo->pointer != (uintptr_t)g->buffer) {
        const uint8_t* src = (const uint8_t*)g->buffer;
        uint8_t* dst = (uint8_t*)(uintptr_t)fbinfo->pointer;
        for(int32_t y = 0; y < g->h; y++)
            memcpy(dst + y * fbinfo->pitch, src + (size_t)y * g->w * 4, (size_t)g->w * 4);
    }
    return virtio_gpu_flush() == 0 ? (uint32_t)g->w * g->h * 4 : 0;
}

static disp_info_t* get_info(void) {
    return bsp_get_fbinfo();
}

static int32_t init(uint32_t w, uint32_t h, uint32_t dep) {
    return bsp_fb_init(w, h, dep);
}

int main(int argc, char** argv) {
    displayd_t displayd;
    const char* mount = argc > 1 ? argv[1] : "/dev/disp0";
    memset(&displayd, 0, sizeof(displayd));
    displayd.flush = flush;
    displayd.init = init;
    displayd.get_info = get_info;
    return fbdisplayd_run(&displayd, mount, 1024, 768, "", 0);
}
