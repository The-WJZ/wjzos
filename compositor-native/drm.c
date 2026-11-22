/*
 * WJZOS — DRM/KMS 显示输出
 * 打开 DRM 设备、设置 CRTC、page flip
 */
#include "compositor.h"
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static drmModeConnector *find_connector(int drm_fd, drmModeRes *res) {
    for (int i = 0; i < res->count_connectors; i++) {
        drmModeConnector *conn = drmModeGetConnector(drm_fd, res->connectors[i]);
        if (conn && conn->connection == DRM_MODE_CONNECTED && conn->count_modes > 0) {
            return conn;
        }
        if (conn) drmModeFreeConnector(conn);
    }
    return NULL;
}

int wjz_drm_init(struct wjz_compositor *comp) {
    /* 打开 DRM 设备 */
    const char *device_paths[] = {
        "/dev/dri/card0",
        "/dev/dri/card1",
        NULL,
    };

    for (int i = 0; device_paths[i]; i++) {
        comp->drm_fd = open(device_paths[i], O_RDWR | O_CLOEXEC);
        if (comp->drm_fd >= 0) break;
    }

    if (comp->drm_fd < 0) {
        fprintf(stderr, "wjzos: failed to open DRM device\n");
        return -1;
    }

    /* 请求 DRM master */
    if (drmSetMaster(comp->drm_fd) < 0) {
        fprintf(stderr, "wjzos: warning: failed to become DRM master\n");
    }

    comp->drm_res = drmModeGetResources(comp->drm_fd);
    if (!comp->drm_res) {
        fprintf(stderr, "wjzos: failed to get DRM resources\n");
        close(comp->drm_fd);
        return -1;
    }

    /* 查找连接器 */
    comp->connector = find_connector(comp->drm_fd, comp->drm_res);
    if (!comp->connector) {
        fprintf(stderr, "wjzos: no connected display found\n");
        drmModeFreeResources(comp->drm_res);
        close(comp->drm_fd);
        return -1;
    }

    /* 选择模式（优先使用首选模式） */
    drmModeModeInfo *mode = NULL;
    for (int i = 0; i < comp->connector->count_modes; i++) {
        if (comp->connector->modes[i].type & DRM_MODE_TYPE_PREFERRED) {
            mode = &comp->connector->modes[i];
            break;
        }
    }
    if (!mode) mode = &comp->connector->modes[0];

    comp->mode = *mode;

    /* 查找 CRTC */
    if (comp->connector->encoder_id) {
        drmModeEncoder *enc = drmModeGetEncoder(comp->drm_fd, comp->connector->encoder_id);
        if (enc) {
            comp->crtc = drmModeGetCrtc(comp->drm_fd, enc->crtc_id);
            drmModeFreeEncoder(enc);
        }
    }

    if (!comp->crtc) {
        /* 查找空闲的 CRTC（通过 connector 的编码器） */
        for (int i = 0; i < comp->connector->count_encoders; i++) {
            drmModeEncoder *enc = drmModeGetEncoder(comp->drm_fd, comp->connector->encoders[i]);
            if (!enc) continue;
            for (int j = 0; j < comp->drm_res->count_crtcs; j++) {
                if (!(enc->possible_crtcs & (1 << j))) continue;
                comp->crtc = drmModeGetCrtc(comp->drm_fd, comp->drm_res->crtcs[j]);
                if (comp->crtc) { drmModeFreeEncoder(enc); goto found_crtc; }
            }
            drmModeFreeEncoder(enc);
        }
        found_crtc:;
    }

    if (!comp->crtc) {
        fprintf(stderr, "wjzos: no suitable CRTC found\n");
        drmModeFreeConnector(comp->connector);
        drmModeFreeResources(comp->drm_res);
        close(comp->drm_fd);
        return -1;
    }

    /* 创建输出 */
    struct wjz_output *output = calloc(1, sizeof(*output));
    if (!output) return -1;

    output->comp = comp;
    output->crtc_id = comp->crtc->crtc_id;
    output->connector_id = comp->connector->connector_id;
    output->width = comp->mode.hdisplay;
    output->height = comp->mode.vdisplay;
    output->refresh = comp->mode.vrefresh * 1000;

    wl_list_init(&comp->outputs);
    wl_list_insert(&comp->outputs, &output->link);

    printf("wjzos: DRM initialized: %dx%d@%dHz\n",
           output->width, output->height, output->refresh / 1000);

    return 0;
}

int wjz_drm_page_flip(struct wjz_output *output) {
    struct wjz_compositor *comp = output->comp;

    struct wjz_gbm_bo *fb = wjz_gbm_get_fb(output);
    if (!fb) return -1;

    int ret = drmModePageFlip(comp->drm_fd, output->crtc_id, fb->fb_id,
                               DRM_MODE_PAGE_FLIP_EVENT, output);
    if (ret < 0) {
        fprintf(stderr, "wjzos: page flip failed: %s\n", strerror(-ret));
        return -1;
    }

    output->current_fb_id = fb->fb_id;
    return 0;
}

void wjz_drm_finish(struct wjz_compositor *comp) {
    struct wjz_output *output, *tmp;
    wl_list_for_each_safe(output, tmp, &comp->outputs, link) {
        free(output);
    }

    if (comp->crtc) drmModeFreeCrtc(comp->crtc);
    if (comp->connector) drmModeFreeConnector(comp->connector);
    if (comp->drm_res) drmModeFreeResources(comp->drm_res);
    if (comp->drm_fd >= 0) {
        drmDropMaster(comp->drm_fd);
        close(comp->drm_fd);
    }
}
