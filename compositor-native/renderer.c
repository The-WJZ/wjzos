/*
 * WJZOS — EGL/GLES2 合成渲染器
 */
#include "compositor.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <stdio.h>
#include <string.h>

/* ── 着色器 ── */

static const char *vertex_shader_src =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_tex;\n"
    "varying vec2 v_tex;\n"
    "uniform mat4 u_proj;\n"
    "void main() {\n"
    "    gl_Position = u_proj * vec4(a_pos, 0.0, 1.0);\n"
    "    v_tex = a_tex;\n"
    "}\n";

static const char *fragment_shader_src =
    "precision mediump float;\n"
    "varying vec2 v_tex;\n"
    "uniform sampler2D u_tex;\n"
    "uniform float u_alpha;\n"
    "void main() {\n"
    "    vec4 color = texture2D(u_tex, v_tex);\n"
    "    gl_FragColor = vec4(color.rgb, color.a * u_alpha);\n"
    "}\n";

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, NULL);
    glCompileShader(shader);

    GLint ok;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        fprintf(stderr, "wjzos: shader compile error: %s\n", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

int wjz_renderer_init(struct wjz_compositor *comp) {
    /* EGL 初始化 */
    comp->egl_display = eglGetDisplay((EGLNativeDisplayType)comp->gbm_device);
    if (comp->egl_display == EGL_NO_DISPLAY) {
        fprintf(stderr, "wjzos: failed to get EGL display\n");
        return -1;
    }

    EGLint major, minor;
    if (!eglInitialize(comp->egl_display, &major, &minor)) {
        fprintf(stderr, "wjzos: failed to initialize EGL\n");
        return -1;
    }

    eglBindAPI(EGL_OPENGL_ES_API);

    EGLint config_attribs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_NONE,
    };

    EGLint num_configs;
    eglChooseConfig(comp->egl_display, config_attribs, &comp->egl_config, 1, &num_configs);
    if (num_configs == 0) {
        fprintf(stderr, "wjzos: no suitable EGL config\n");
        return -1;
    }

    EGLint context_attribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 2,
        EGL_NONE,
    };

    comp->egl_context = eglCreateContext(comp->egl_display, comp->egl_config,
                                          EGL_NO_CONTEXT, context_attribs);
    if (comp->egl_context == EGL_NO_CONTEXT) {
        fprintf(stderr, "wjzos: failed to create EGL context\n");
        return -1;
    }

    /* 为每个输出创建 EGL surface */
    struct wjz_output *output;
    wl_list_for_each(output, &comp->outputs, link) {
        output->egl_surface = eglCreateWindowSurface(comp->egl_display, comp->egl_config,
                                                      (EGLNativeWindowType)output->gbm_surface,
                                                      NULL);
        if (output->egl_surface == EGL_NO_SURFACE) {
            fprintf(stderr, "wjzos: failed to create EGL window surface\n");
            return -1;
        }
    }

    /* 使上下文当前 */
    struct wjz_output *first;
    wl_list_for_each(first, &comp->outputs, link) break;
    eglMakeCurrent(comp->egl_display, first->egl_surface, first->egl_surface, comp->egl_context);

    /* 编译着色器 */
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vertex_shader_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fragment_shader_src);
    if (!vs || !fs) {
        /* [FIX] 清理已创建的 EGL surfaces */
        struct wjz_output *out;
        wl_list_for_each(out, &comp->outputs, link) {
            if (out->egl_surface != EGL_NO_SURFACE) {
                eglDestroySurface(comp->egl_display, out->egl_surface);
                out->egl_surface = EGL_NO_SURFACE;
            }
        }
        eglDestroyContext(comp->egl_display, comp->egl_context);
        comp->egl_context = EGL_NO_CONTEXT;
        return -1;
    }

    comp->program = glCreateProgram();
    glAttachShader(comp->program, vs);
    glAttachShader(comp->program, fs);
    glLinkProgram(comp->program);

    GLint ok;
    glGetProgramiv(comp->program, GL_LINK_STATUS, &ok);
    if (!ok) {
        fprintf(stderr, "wjzos: shader link error\n");
        return -1;
    }

    glDeleteShader(vs);
    glDeleteShader(fs);

    comp->proj_uniform = glGetUniformLocation(comp->program, "u_proj");
    comp->tex_uniform = glGetUniformLocation(comp->program, "u_tex");
    comp->alpha_uniform = glGetUniformLocation(comp->program, "u_alpha");

    /* 创建 VBO */
    glGenBuffers(1, &comp->vbo);

    /* OpenGL 状态 */
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    printf("wjzos: EGL renderer initialized (EGL %d.%d)\n", major, minor);
    return 0;
}

void wjz_renderer_begin(struct wjz_output *output) {
    struct wjz_compositor *comp = output->comp;
    eglMakeCurrent(comp->egl_display, output->egl_surface, output->egl_surface, comp->egl_context);

    glViewport(0, 0, output->width, output->height);
    glClearColor(0.1f, 0.1f, 0.15f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(comp->program);

    /* 正交投影矩阵 */
    float proj[16] = {
        2.0f / output->width, 0, 0, 0,
        0, -2.0f / output->height, 0, 0,
        0, 0, 1, 0,
        -1, 1, 0, 1,
    };
    glUniformMatrix4fv(comp->proj_uniform, 1, GL_FALSE, proj);
}

void wjz_renderer_draw_surface(struct wjz_surface *surf, int x, int y) {
    /* 防御：跳过无效 surface */
    if (!surf || !surf->mapped || !surf->current.buffer) return;
    if (!surf->comp) return;

    /* 如果纹理未创建/已过期，更新它 */
    if (surf->texture_dirty && surf->current.buffer->apply) {
        surf->current.buffer->apply(surf->current.buffer, surf);
    }

    if (!surf->texture) return;

    int w = surf->current.buffer->width;
    int h = surf->current.buffer->height;
    /* 防御：无效尺寸不渲染 */
    if (w <= 0 || h <= 0) return;

    /* 计算几何位置 */
    float x1 = x, y1 = y;
    float x2 = x + w, y2 = y + h;

    struct wjz_vertex verts[6] = {
        { x1, y1, 0, 0 },
        { x2, y1, 1, 0 },
        { x1, y2, 0, 1 },
        { x2, y1, 1, 0 },
        { x2, y2, 1, 1 },
        { x1, y2, 0, 1 },
    };

    glBindBuffer(GL_ARRAY_BUFFER, surf->comp->vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_DYNAMIC_DRAW);

    GLint pos_loc = glGetAttribLocation(surf->comp->program, "a_pos");
    GLint tex_loc = glGetAttribLocation(surf->comp->program, "a_tex");

    glEnableVertexAttribArray(pos_loc);
    glVertexAttribPointer(pos_loc, 2, GL_FLOAT, GL_FALSE, sizeof(struct wjz_vertex), (void *)0);

    glEnableVertexAttribArray(tex_loc);
    glVertexAttribPointer(tex_loc, 2, GL_FLOAT, GL_FALSE, sizeof(struct wjz_vertex),
                          (void *)(2 * sizeof(float)));

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, surf->texture);
    glUniform1i(surf->comp->tex_uniform, 0);
    glUniform1f(surf->comp->alpha_uniform, 1.0f);

    glDrawArrays(GL_TRIANGLES, 0, 6);

    glDisableVertexAttribArray(pos_loc);
    glDisableVertexAttribArray(tex_loc);
}

void wjz_renderer_end(struct wjz_output *output) {
    struct wjz_compositor *comp = output->comp;
    glFlush();
    eglSwapBuffers(comp->egl_display, output->egl_surface);
}

GLuint wjz_renderer_create_texture_from_shm(int width, int height, int stride,
                                             uint32_t format, const void *data) {
    /* 防御：无效尺寸 */
    if (width <= 0 || height <= 0 || stride <= 0 || !data) return 0;

    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);

    GLenum gl_format = GL_BGRA_EXT;
    GLenum gl_type = GL_UNSIGNED_BYTE;

    /* 根据格式选择 */
    switch (format) {
    case WL_SHM_FORMAT_ARGB8888:
    case WL_SHM_FORMAT_XRGB8888:
        gl_format = GL_BGRA_EXT;
        break;
    case WL_SHM_FORMAT_ABGR8888:
    case WL_SHM_FORMAT_XBGR8888:
        gl_format = GL_RGBA;
        break;
    case WL_SHM_FORMAT_RGBA8888:
        gl_format = GL_RGBA;
        break;
    case WL_SHM_FORMAT_RGB888:
        gl_format = GL_RGB;
        break;
    case WL_SHM_FORMAT_RGB565:
        gl_format = GL_RGB;
        gl_type = GL_UNSIGNED_SHORT_5_6_5;
        break;
    default:
        gl_format = GL_BGRA_EXT;
        break;
    }

    glPixelStorei(GL_UNPACK_ROW_LENGTH_EXT, stride / 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                  gl_format, gl_type, data);
    glPixelStorei(GL_UNPACK_ROW_LENGTH_EXT, 0);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    return tex;
}

void wjz_renderer_finish(struct wjz_compositor *comp) {
    if (comp->vbo) glDeleteBuffers(1, &comp->vbo);
    if (comp->program) glDeleteProgram(comp->program);
    if (comp->egl_context != EGL_NO_CONTEXT) eglDestroyContext(comp->egl_display, comp->egl_context);
    if (comp->egl_display != EGL_NO_DISPLAY) eglTerminate(comp->egl_display);
}
