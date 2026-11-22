/*
 * WJZOS — GBM 缓冲区管理
 */
#include "compositor.h"
#include <gbm.h>
#include <drm_fourcc.h>
#include <xf86drm.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int wjz_gbm_init(struct wjz_compositor *comp) {
    comp->gbm_device = gbm_create_device(comp->drm_fd);
    if (!comp->gbm_device) {
        fprintf(stderr, "wjzos: failed to create GBM device\n");
        return -1;
    }

    struct wjz_output *output;
    wl_list_for_each(output, &comp->outputs, link) {
        output->gbm_surface = gbm_surface_create(
            comp->gbm_device,
            output->width, output->height,
            DRM_FORMAT_XRGB8888,
            GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);

        if (!output->gbm_surface) {
            fprintf(stderr, "wjzos: failed to create GBM surface for %dx%d\n",
                    output->width, output->height);
            return -1;
        }
    }

    printf("wjzos: GBM initialized\n");
    return 0;
}

struct wjz_gbm_bo *wjz_gbm_get_fb(struct wjz_output *output) {
    /* 释放前一帧的 FB 和 BO，避免每帧泄漏 */
    if (output->prev_fb_id) {
        drmModeRmFB(output->comp->drm_fd, output->prev_fb_id);
        output->prev_fb_id = 0;
    }
    if (output->prev_bo) {
        gbm_surface_release_buffer(output->gbm_surface, output->prev_bo);
        output->prev_bo = NULL;
    }

    struct gbm_bo *bo = gbm_surface_lock_front_buffer(output->gbm_surface);
    if (!bo) return NULL;

    struct wjz_gbm_bo *fb = calloc(1, sizeof(*fb));
    if (!fb) {
        gbm_surface_release_buffer(output->gbm_surface, bo);
        return NULL;
    }

    fb->bo = bo;
    fb->stride = gbm_bo_get_stride(bo);
    fb->handle = gbm_bo_get_handle(bo).u32;

    /* 创建 DRM framebuffer */
    uint32_t handles[4] = { fb->handle, 0, 0, 0 };
    uint32_t strides[4] = { fb->stride, 0, 0, 0 };
    uint32_t offsets[4] = { 0, 0, 0, 0 };

    if (drmModeAddFB2(output->comp->drm_fd, output->width, output->height,
                       DRM_FORMAT_XRGB8888, handles, strides, offsets,
                       &fb->fb_id, 0) < 0) {
        /* 回退到 drmModeAddFB */
        uint32_t depth = 24, bpp = 32;
        drmModeAddFB(output->comp->drm_fd, output->width, output->height,
                      depth, bpp, fb->stride, fb->handle, &fb->fb_id);
    }

    /* 记录当前帧为"前一帧"，下次调用时释放 */
    output->prev_bo = bo;
    output->prev_fb_id = fb->fb_id;

    return fb;
}

void wjz_gbm_finish(struct wjz_compositor *comp) {
    struct wjz_output *output;
    wl_list_for_each(output, &comp->outputs, link) {
        /* [FIX] 清理残留的前一帧 BO/FB */
        if (output->prev_fb_id) {
            drmModeRmFB(comp->drm_fd, output->prev_fb_id);
            output->prev_fb_id = 0;
        }
        if (output->prev_bo) {
            gbm_surface_release_buffer(output->gbm_surface, output->prev_bo);
            output->prev_bo = NULL;
        }
        if (output->gbm_surface) {
            gbm_surface_destroy(output->gbm_surface);
        }
        if (output->egl_surface != EGL_NO_SURFACE) {
            eglDestroySurface(comp->egl_display, output->egl_surface);
        }
    }
    if (comp->gbm_device) gbm_device_destroy(comp->gbm_device);
}
