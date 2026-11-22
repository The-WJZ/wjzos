/*
 * WJZOS — zwp_linux_dmabuf_v1 协议实现
 * 零拷贝 buffer 共享，支持多平面 DMA-BUF
 */
#include "../compositor.h"
#include <wayland-server.h>
#include <linux-dmabuf-unstable-v1-server-protocol.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <GLES2/gl2ext.h>
#include <drm_fourcc.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>

/* EGL 函数指针 */
static PFNEGLCREATEIMAGEKHRPROC eglCreateImageKHR;
static PFNEGLDESTROYIMAGEKHRPROC eglDestroyImageKHR;
static PFNEGLQUERYDMABUFFORMATSEXTPROC eglQueryDmaBufFormatsEXT;
static PFNEGLQUERYDMABUFMODIFIERSEXTPROC eglQueryDmaBufModifiersEXT;

/* ── 支持的格式缓存 ── */
static uint32_t *supported_formats = NULL;
static int num_supported_formats = 0;

static void init_dmabuf_formats(struct wjz_compositor *comp) {
    if (supported_formats) return;

    eglCreateImageKHR = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    eglDestroyImageKHR = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    eglQueryDmaBufFormatsEXT = (PFNEGLQUERYDMABUFFORMATSEXTPROC)eglGetProcAddress("eglQueryDmaBufFormatsEXT");
    eglQueryDmaBufModifiersEXT = (PFNEGLQUERYDMABUFMODIFIERSEXTPROC)eglGetProcAddress("eglQueryDmaBufModifiersEXT");

    if (!eglQueryDmaBufFormatsEXT) {
        /* 回退：使用常见格式 */
        num_supported_formats = 4;
        supported_formats = malloc(num_supported_formats * sizeof(uint32_t));
        supported_formats[0] = DRM_FORMAT_ARGB8888;
        supported_formats[1] = DRM_FORMAT_XRGB8888;
        supported_formats[2] = DRM_FORMAT_NV12;
        supported_formats[3] = DRM_FORMAT_YUV420;
        return;
    }

    EGLint count = 0;
    eglQueryDmaBufFormatsEXT(comp->egl_display, 0, NULL, &count);
    if (count > 0) {
        supported_formats = malloc(count * sizeof(uint32_t));
        eglQueryDmaBufFormatsEXT(comp->egl_display, count, (EGLint *)supported_formats, &count);
        num_supported_formats = count;
    }
}

/* ══════════════════════════════════════════
 *  zwp_linux_buffer_params_v1 实现
 * ══════════════════════════════════════════ */

struct wjz_dmabuf_params {
    struct wl_resource     *resource;
    struct wjz_compositor  *comp;
    int32_t                 width, height;
    uint32_t                format;
    uint32_t                flags; /* ZWP_LINUX_BUFFER_PARAMS_V1_FLAGS_* */
    /* 平面 */
    struct {
        int         fd;
        uint32_t    offset;
        uint32_t    stride;
        uint64_t    modifier;
        bool        set;
    } planes[4];
    int                     plane_count;
};

static void params_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void params_add(struct wl_client *client, struct wl_resource *resource,
                       int32_t fd, uint32_t plane_idx, uint32_t offset,
                       uint32_t stride, uint32_t modifier_hi, uint32_t modifier_lo) {
    struct wjz_dmabuf_params *params = wl_resource_get_user_data(resource);

    if (plane_idx >= 4) {
        wl_resource_post_error(resource,
                               ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX,
                               "plane index %u out of range", plane_idx);
        close(fd);
        return;
    }

    if (params->planes[plane_idx].set) {
        wl_resource_post_error(resource,
                               ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_SET,
                               "plane %u already set", plane_idx);
        close(fd);
        return;
    }

    params->planes[plane_idx].fd = fd;
    params->planes[plane_idx].offset = offset;
    params->planes[plane_idx].stride = stride;
    params->planes[plane_idx].modifier = ((uint64_t)modifier_hi << 32) | modifier_lo;
    params->planes[plane_idx].set = true;
    if ((int)plane_idx >= params->plane_count) {
        params->plane_count = plane_idx + 1;
    }
}

/* 从 DMA-BUF 创建 EGLImage */
static EGLImageKHR create_egl_image(struct wjz_compositor *comp, struct wjz_dmabuf_buffer *buf) {
    if (!eglCreateImageKHR) return EGL_NO_IMAGE_KHR;

    EGLint attrs[64];
    int i = 0;

    attrs[i++] = EGL_WIDTH;  attrs[i++] = buf->width;
    attrs[i++] = EGL_HEIGHT; attrs[i++] = buf->height;
    attrs[i++] = EGL_LINUX_DRM_FOURCC_EXT; attrs[i++] = buf->format;

    /* 平面 0 */
    if (buf->plane_count >= 1) {
        attrs[i++] = EGL_DMA_BUF_PLANE0_FD_EXT;     attrs[i++] = buf->fds[0];
        attrs[i++] = EGL_DMA_BUF_PLANE0_OFFSET_EXT;  attrs[i++] = buf->offsets[0];
        attrs[i++] = EGL_DMA_BUF_PLANE0_PITCH_EXT;   attrs[i++] = buf->strides[0];
        if (buf->modifier != DRM_FORMAT_MOD_INVALID) {
            attrs[i++] = EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT; attrs[i++] = buf->modifier & 0xFFFFFFFF;
            attrs[i++] = EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT; attrs[i++] = buf->modifier >> 32;
        }
    }
    /* 平面 1 */
    if (buf->plane_count >= 2) {
        attrs[i++] = EGL_DMA_BUF_PLANE1_FD_EXT;     attrs[i++] = buf->fds[1];
        attrs[i++] = EGL_DMA_BUF_PLANE1_OFFSET_EXT;  attrs[i++] = buf->offsets[1];
        attrs[i++] = EGL_DMA_BUF_PLANE1_PITCH_EXT;   attrs[i++] = buf->strides[1];
        if (buf->modifier != DRM_FORMAT_MOD_INVALID) {
            attrs[i++] = EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT; attrs[i++] = buf->modifier & 0xFFFFFFFF;
            attrs[i++] = EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT; attrs[i++] = buf->modifier >> 32;
        }
    }
    /* 平面 2 */
    if (buf->plane_count >= 3) {
        attrs[i++] = EGL_DMA_BUF_PLANE2_FD_EXT;     attrs[i++] = buf->fds[2];
        attrs[i++] = EGL_DMA_BUF_PLANE2_OFFSET_EXT;  attrs[i++] = buf->offsets[2];
        attrs[i++] = EGL_DMA_BUF_PLANE2_PITCH_EXT;   attrs[i++] = buf->strides[2];
        if (buf->modifier != DRM_FORMAT_MOD_INVALID) {
            attrs[i++] = EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT; attrs[i++] = buf->modifier & 0xFFFFFFFF;
            attrs[i++] = EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT; attrs[i++] = buf->modifier >> 32;
        }
    }
    /* 平面 3 */
    if (buf->plane_count >= 4) {
        attrs[i++] = EGL_DMA_BUF_PLANE3_FD_EXT;     attrs[i++] = buf->fds[3];
        attrs[i++] = EGL_DMA_BUF_PLANE3_OFFSET_EXT;  attrs[i++] = buf->offsets[3];
        attrs[i++] = EGL_DMA_BUF_PLANE3_PITCH_EXT;   attrs[i++] = buf->strides[3];
        if (buf->modifier != DRM_FORMAT_MOD_INVALID) {
            attrs[i++] = EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT; attrs[i++] = buf->modifier & 0xFFFFFFFF;
            attrs[i++] = EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT; attrs[i++] = buf->modifier >> 32;
        }
    }

    attrs[i++] = EGL_NONE;

    return eglCreateImageKHR(comp->egl_display, EGL_NO_CONTEXT,
                             EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
}

/* 从 EGLImage 创建 GL 纹理 */
static GLuint create_texture_from_image(EGLImageKHR image) {
    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    void (*glImgTarget)(GLenum, GLeglImageOES) = (void (*)(GLenum, GLeglImageOES))eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (glImgTarget) glImgTarget(GL_TEXTURE_2D, image);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return tex;
}

static void dmabuf_buffer_destroy(struct wjz_buffer *base) {
    struct wjz_dmabuf_buffer *buf = (struct wjz_dmabuf_buffer *)base;
    if (buf->texture) glDeleteTextures(1, &buf->texture);
    if (buf->egl_image != EGL_NO_IMAGE_KHR) eglDestroyImageKHR(eglGetCurrentDisplay(), buf->egl_image);
    for (int i = 0; i < buf->plane_count; i++) {
        if (buf->fds[i] >= 0) close(buf->fds[i]);
    }
    free(buf);
}

static bool dmabuf_buffer_apply(struct wjz_buffer *base, struct wjz_surface *surf) {
    struct wjz_dmabuf_buffer *buf = (struct wjz_dmabuf_buffer *)base;

    /* 如果还没有纹理，创建之 */
    if (!buf->texture) {
        buf->egl_image = create_egl_image(surf->comp, buf);
        if (buf->egl_image == EGL_NO_IMAGE_KHR) return false;
        buf->texture = create_texture_from_image(buf->egl_image);
        if (!buf->texture) return false;
    }

    surf->texture = buf->texture;
    surf->texture_dirty = false;
    return true;
}

static void params_create_common(struct wl_client *client, struct wl_resource *resource,
                                 uint32_t buffer_id, bool immediate) {
    struct wjz_dmabuf_params *params = wl_resource_get_user_data(resource);

    /* 验证参数 */
    if (params->width <= 0 || params->height <= 0) {
        wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS,
                               "invalid buffer dimensions: %dx%d", params->width, params->height);
        goto fail;
    }

    if (params->plane_count == 0) {
        wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE,
                               "no planes added");
        goto fail;
    }

    /* 验证所有使用的平面都有 fd */
    for (int i = 0; i < params->plane_count; i++) {
        if (!params->planes[i].set) {
            wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE,
                                   "plane %d not set", i);
            goto fail;
        }
    }

    /* 创建 buffer */
    struct wjz_dmabuf_buffer *buf = calloc(1, sizeof(*buf));
    if (!buf) {
        wl_resource_post_no_memory(resource);
        goto fail;
    }

    buf->width = params->width;
    buf->height = params->height;
    buf->format = params->format;
    buf->plane_count = params->plane_count;
    buf->egl_image = EGL_NO_IMAGE_KHR;
    buf->texture = 0;
    buf->base.width = params->width;
    buf->base.height = params->height;
    buf->base.destroy = dmabuf_buffer_destroy;
    buf->base.apply = dmabuf_buffer_apply;

    for (int i = 0; i < params->plane_count; i++) {
        buf->fds[i] = params->planes[i].fd;
        buf->strides[i] = params->planes[i].stride;
        buf->offsets[i] = params->planes[i].offset;
    }
    buf->modifier = params->planes[0].modifier;

    /* 创建 wl_buffer 资源 */
    buf->base.resource = wl_resource_create(client, &wl_buffer_interface, 1, buffer_id);
    if (!buf->base.resource) {
        free(buf);
        wl_resource_post_no_memory(resource);
        goto fail;
    }

    wl_resource_set_user_data(buf->base.resource, buf);

    if (immediate) {
        /* 直接创建成功通知 */
        zwp_linux_buffer_params_v1_send_created(resource, buf->base.resource);
    }

    /* 标记 fd 已转移给 buffer */
    for (int i = 0; i < params->plane_count; i++) {
        params->planes[i].fd = -1;
    }
    return;

fail:
    if (immediate) {
        zwp_linux_buffer_params_v1_send_failed(resource);
    }
    /* 关闭所有 fd */
    for (int i = 0; i < params->plane_count; i++) {
        if (params->planes[i].fd >= 0) {
            close(params->planes[i].fd);
            params->planes[i].fd = -1;
        }
    }
}

static void params_create(struct wl_client *client, struct wl_resource *resource,
                          int32_t width, int32_t height, uint32_t format, uint32_t flags) {
    struct wjz_dmabuf_params *params = wl_resource_get_user_data(resource);
    params->width = width;
    params->height = height;
    params->format = format;
    params->flags = flags;
    /* 异步模式：先设置参数，等 create_immediate 或 create */
}

static void params_create_immed(struct wl_client *client, struct wl_resource *resource,
                                uint32_t id, int32_t width, int32_t height,
                                uint32_t format, uint32_t flags) {
    struct wjz_dmabuf_params *params = wl_resource_get_user_data(resource);
    params->width = width;
    params->height = height;
    params->format = format;
    params->flags = flags;
    params_create_common(client, resource, id, true);
}

static const struct zwp_linux_buffer_params_v1_interface params_impl = {
    .destroy         = params_destroy,
    .add             = params_add,
    .create          = params_create,
    .create_immed    = params_create_immed,
};

static void params_resource_destroy(struct wl_resource *resource) {
    struct wjz_dmabuf_params *params = wl_resource_get_user_data(resource);
    if (params) {
        /* 关闭未转移的 fd */
        for (int i = 0; i < 4; i++) {
            if (params->planes[i].fd >= 0) close(params->planes[i].fd);
        }
        free(params);
    }
}

/* ══════════════════════════════════════════
 *  zwp_linux_dmabuf_v1 实现
 * ══════════════════════════════════════════ */

static void dmabuf_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static void dmabuf_create_params(struct wl_client *client, struct wl_resource *resource, uint32_t id) {
    struct wjz_compositor *comp = wl_resource_get_user_data(resource);

    struct wjz_dmabuf_params *params = calloc(1, sizeof(*params));
    if (!params) {
        wl_resource_post_no_memory(resource);
        return;
    }

    params->comp = comp;
    params->resource = wl_resource_create(client, &zwp_linux_buffer_params_v1_interface, 1, id);
    if (!params->resource) {
        free(params);
        wl_resource_post_no_memory(resource);
        return;
    }

    wl_resource_set_implementation(params->resource, &params_impl, params,
                                   params_resource_destroy);
}

static const struct zwp_linux_dmabuf_v1_interface dmabuf_impl = {
    .destroy       = dmabuf_destroy,
    .create_params = dmabuf_create_params,
};

static void dmabuf_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &zwp_linux_dmabuf_v1_interface, 3, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &dmabuf_impl, data, NULL);

    struct wjz_compositor *comp = data;
    init_dmabuf_formats(comp);

    /* 发送支持的格式和修饰符 */
    for (int i = 0; i < num_supported_formats; i++) {
        uint32_t fmt = supported_formats[i];

        /* 查询修饰符 */
        if (eglQueryDmaBufModifiersEXT) {
            EGLint mod_count = 0;
            eglQueryDmaBufModifiersEXT(comp->egl_display, fmt, 0, NULL, NULL, &mod_count);
            if (mod_count > 0) {
                uint64_t *modifiers = malloc(mod_count * sizeof(uint64_t));
                EGLint *external_only = malloc(mod_count * sizeof(EGLint));
                eglQueryDmaBufModifiersEXT(comp->egl_display, fmt, mod_count,
                                            (EGLuint64KHR *)modifiers, external_only, &mod_count);
                for (int j = 0; j < mod_count; j++) {
                    zwp_linux_dmabuf_v1_send_modifier(resource, fmt,
                                                       modifiers[j] >> 32,
                                                       modifiers[j] & 0xFFFFFFFF);
                }
                free(modifiers);
                free(external_only);
                continue;
            }
        }

        /* 无修饰符查询支持时，发送 INVALID 修饰符 */
        zwp_linux_dmabuf_v1_send_modifier(resource, fmt,
                                           DRM_FORMAT_MOD_INVALID >> 32,
                                           DRM_FORMAT_MOD_INVALID & 0xFFFFFFFF);
    }
}

void wjz_dmabuf_init(struct wjz_compositor *comp) {
    comp->dmabuf_global = wl_global_create(comp->display,
                                            &zwp_linux_dmabuf_v1_interface, 3,
                                            comp, dmabuf_bind);
}
