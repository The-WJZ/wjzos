#define _GNU_SOURCE
/*
 * WJZOS 开机动画
 *
 * 时序：
 *   Phase 1 (1.5s) : 白点从屏幕四周汇聚到中间形成圆环
 *   Phase 2 (0.5s) : 圆环过渡为 LOGO，底部出现文字
 *   Phase 3 (等待)  : 保持 LOGO，等待系统加载完成 + 3秒
 *   Phase 4 (0.3s) : WJZOS 五字放大，Z 居中，淡出透明
 *
 * 渲染：DRM/GBM/EGL/OpenGL ES 2.0 + Cairo 文字
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/mman.h>

#include <xf86drm.h>
#include <xf86drmMode.h>
#include <gbm.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>

#include <cairo/cairo.h>
#include <cairo/cairo-ft.h>
#include <fontconfig/fontconfig.h>

#define PARTICLE_COUNT    400
#define PHASE1_DURATION   1.5f
#define PHASE2_DURATION   0.5f
#define PHASE3_SIGNAL     "/tmp/wjzos_boot_done"
#define PHASE3_EXTRA_WAIT 3.0f
#define PHASE4_DURATION   0.3f
#define BG_R 0.0f
#define BG_G 0.0f
#define BG_B 0.02f
#define BG_A 1.0f

static struct {
    int drm_fd;
    drmModeRes *res;
    drmModeConnector *conn;
    drmModeModeInfo *mode;
    uint32_t crtc_id;
    uint32_t fb_id;
    struct gbm_device *gbm_dev;
    struct gbm_surface *gbm_surf;
    EGLDisplay egl_display;
    EGLConfig egl_config;
    EGLContext egl_ctx;
    EGLSurface egl_surf;
    int width, height;
} drm = {0};

static struct {
    GLuint particle_prog;
    GLuint particle_vbo;
    GLint p_a_pos, p_a_size, p_a_alpha;
    GLuint ring_prog;
    GLint r_u_center, r_u_radius, r_u_thickness, r_u_alpha;
    GLint r_u_resolution;
    GLuint tex_prog;
    GLuint tex_vbo;
    GLint t_a_pos, t_a_tex;
    GLint t_u_mvp, t_u_alpha, t_u_tex;
} gl_res = {0};

static const char *particle_vs =
    "attribute vec2 a_pos;\n"
    "attribute float a_size;\n"
    "attribute float a_alpha;\n"
    "varying float v_alpha;\n"
    "void main() {\n"
    "    gl_Position = vec4(a_pos, 0.0, 1.0);\n"
    "    gl_PointSize = a_size;\n"
    "    v_alpha = a_alpha;\n"
    "}\n";

static const char *particle_fs =
    "precision mediump float;\n"
    "varying float v_alpha;\n"
    "void main() {\n"
    "    vec2 c = gl_PointCoord - vec2(0.5);\n"
    "    float d = length(c);\n"
    "    if (d > 0.5) discard;\n"
    "    float a = smoothstep(0.5, 0.25, d) * v_alpha;\n"
    "    gl_FragColor = vec4(1.0, 1.0, 1.0, a);\n"
    "}\n";

static const char *fullscreen_vs =
    "attribute vec2 a_pos;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    gl_Position = vec4(a_pos, 0.0, 1.0);\n"
    "    v_uv = a_pos * 0.5 + 0.5;\n"
    "}\n";

static const char *ring_fs =
    "precision mediump float;\n"
    "uniform vec2 u_center;\n"
    "uniform float u_radius;\n"
    "uniform float u_thickness;\n"
    "uniform float u_alpha;\n"
    "uniform vec2 u_resolution;\n"
    "void main() {\n"
    "    vec2 p = gl_FragCoord.xy;\n"
    "    p.y = u_resolution.y - p.y;\n"
    "    float d = length(p - u_center);\n"
    "    float ring = smoothstep(u_radius - u_thickness - 1.0, u_radius - u_thickness, d)\n"
    "               - smoothstep(u_radius + u_thickness - 1.0, u_radius + u_thickness, d);\n"
    "    gl_FragColor = vec4(1.0, 1.0, 1.0, ring * u_alpha);\n"
    "}\n";

static const char *tex_vs =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_tex;\n"
    "varying vec2 v_tex;\n"
    "uniform mat4 u_mvp;\n"
    "void main() {\n"
    "    gl_Position = u_mvp * vec4(a_pos, 0.0, 1.0);\n"
    "    v_tex = a_tex;\n"
    "}\n";

static const char *tex_fs =
    "precision mediump float;\n"
    "varying vec2 v_tex;\n"
    "uniform sampler2D u_tex;\n"
    "uniform float u_alpha;\n"
    "void main() {\n"
    "    vec4 c = texture2D(u_tex, v_tex);\n"
    "    gl_FragColor = vec4(c.rgb, c.a * u_alpha);\n"
    "}\n";

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        fprintf(stderr, "[Boot] Shader error: %s\n", log);
    }
    return s;
}

static GLuint link_prog(GLuint vs, GLuint fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    GLint ok;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(p, sizeof(log), NULL, log);
        fprintf(stderr, "[Boot] Link error: %s\n", log);
    }
    return p;
}

static int drm_init(void) {
    const char *paths[] = {"/dev/dri/card0", "/dev/dri/card1", NULL};
    for (int i = 0; paths[i]; i++) {
        drm.drm_fd = open(paths[i], O_RDWR | O_CLOEXEC);
        if (drm.drm_fd >= 0) break;
    }
    if (drm.drm_fd < 0) {
        fprintf(stderr, "[Boot] 无法打开 DRM\n");
        return -1;
    }
    drm.res = drmModeGetResources(drm.drm_fd);
    if (!drm.res) return -1;
    for (int i = 0; i < drm.res->count_connectors; i++) {
        drm.conn = drmModeGetConnector(drm.drm_fd, drm.res->connectors[i]);
        if (drm.conn && drm.conn->connection == DRM_MODE_CONNECTED &&
            drm.conn->count_modes > 0)
            break;
        if (drm.conn) {
            drmModeFreeConnector(drm.conn);
            drm.conn = NULL;
        }
    }
    if (!drm.conn) {
        fprintf(stderr, "[Boot] 无显示器\n");
        return -1;
    }
    drm.mode = &drm.conn->modes[0];
    drm.width = drm.mode->hdisplay;
    drm.height = drm.mode->vdisplay;
    for (int i = 0; i < drm.res->count_crtcs; i++) {
        if (drm.res->crtcs[i]) {
            drm.crtc_id = drm.res->crtcs[i];
            break;
        }
    }
    drm.gbm_dev = gbm_create_device(drm.drm_fd);
    drm.gbm_surf = gbm_surface_create(drm.gbm_dev, drm.width, drm.height,
        GBM_FORMAT_ARGB8888, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
    return 0;
}

static int egl_init(void) {
    drm.egl_display = eglGetPlatformDisplay(EGL_PLATFORM_GBM_MESA,
        drm.gbm_dev, NULL);
    eglInitialize(drm.egl_display, NULL, NULL);
    EGLint attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_NONE
    };
    EGLint n;
    eglChooseConfig(drm.egl_display, attrs, &drm.egl_config, 1, &n);
    EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    drm.egl_ctx = eglCreateContext(drm.egl_display, drm.egl_config,
        EGL_NO_CONTEXT, ctx_attrs);
    drm.egl_surf = eglCreateWindowSurface(drm.egl_display, drm.egl_config,
        (EGLNativeWindowType)drm.gbm_surf, NULL);
    eglMakeCurrent(drm.egl_display, drm.egl_surf, drm.egl_surf, drm.egl_ctx);
    return 0;
}

static struct gbm_bo *prev_bo = NULL;
static uint32_t prev_fb = 0;

static void add_fb(uint32_t bo_handle, uint32_t *fb_id) {
    /* [FIX] 检查 drmModeAddFB 返回值 */
    int ret = drmModeAddFB(drm.drm_fd, drm.width, drm.height, 24, 32,
        drm.width * 4, bo_handle, fb_id);
    if (ret != 0) {
        fprintf(stderr, "[Boot] drmModeAddFB 失败: %d\n", ret);
        *fb_id = 0;
    }
}

static void page_flip(void) {
    eglSwapBuffers(drm.egl_display, drm.egl_surf);
    struct gbm_bo *bo = gbm_surface_lock_front_buffer(drm.gbm_surf);
    uint32_t handle = gbm_bo_get_handle(bo).u32;
    uint32_t fb = 0;
    add_fb(handle, &fb);
    if (!prev_bo) {
        drmModeSetCrtc(drm.drm_fd, drm.crtc_id, fb, 0, 0,
            &drm.conn->connector_id, 1, drm.mode);
    } else {
        drmModePageFlip(drm.drm_fd, drm.crtc_id, fb,
            DRM_MODE_PAGE_FLIP_EVENT, NULL);
        drmEventContext ev = {.version = 2};
        drmHandleEvent(drm.drm_fd, &ev);
    }
    if (prev_fb) drmModeRmFB(drm.drm_fd, prev_fb);
    if (prev_bo) gbm_surface_release_buffer(drm.gbm_surf, prev_bo);
    prev_bo = bo;
    prev_fb = fb;
}

typedef struct {
    float sx, sy;
    float tx, ty;
    float cx, cy;
    float size;
    float alpha;
    float delay;
} Particle;

static Particle particles[PARTICLE_COUNT];

static float randf(void) { return (float)rand() / RAND_MAX; }

static float circle_radius_ndc;

static void particles_init(float r) {
    srand((unsigned)time(NULL));
    for (int i = 0; i < PARTICLE_COUNT; i++) {
        float angle = (float)i / PARTICLE_COUNT * M_PI * 2.0f;
        particles[i].tx = cosf(angle) * r;
        particles[i].ty = sinf(angle) * r * ((float)drm.width / drm.height);
        int edge = rand() % 4;
        float t = randf();
        switch (edge) {
        case 0: particles[i].sx = -1.0f + t * 2.0f; particles[i].sy = 1.0f; break;
        case 1: particles[i].sx = -1.0f + t * 2.0f; particles[i].sy = -1.0f; break;
        case 2: particles[i].sx = -1.0f; particles[i].sy = -1.0f + t * 2.0f; break;
        case 3: particles[i].sx = 1.0f; particles[i].sy = -1.0f + t * 2.0f; break;
        }
        particles[i].cx = particles[i].sx;
        particles[i].cy = particles[i].sy;
        particles[i].size = 3.0f + randf() * 5.0f;
        particles[i].alpha = 0.0f;
        particles[i].delay = randf() * 0.3f;
    }
}

static float ease_out_cubic(float t) {
    return 1.0f - powf(1.0f - t, 3.0f);
}

static void particles_update(float progress) {
    for (int i = 0; i < PARTICLE_COUNT; i++) {
        float p = (progress - particles[i].delay) / (1.0f - particles[i].delay);
        if (p < 0) p = 0;
        if (p > 1) p = 1;
        float ep = ease_out_cubic(p);
        particles[i].cx = particles[i].sx + (particles[i].tx - particles[i].sx) * ep;
        particles[i].cy = particles[i].sy + (particles[i].ty - particles[i].sy) * ep;
        particles[i].alpha = ep;
        particles[i].size = 3.0f + 4.0f * ep;
    }
}

static void particles_render(void) {
    struct { float pos[2]; float size; float alpha; } vdata[PARTICLE_COUNT];
    for (int i = 0; i < PARTICLE_COUNT; i++) {
        vdata[i].pos[0] = particles[i].cx;
        vdata[i].pos[1] = particles[i].cy;
        vdata[i].size = particles[i].size;
        vdata[i].alpha = particles[i].alpha;
    }
    glUseProgram(gl_res.particle_prog);
    glBindBuffer(GL_ARRAY_BUFFER, gl_res.particle_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vdata), vdata, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(gl_res.p_a_pos);
    glVertexAttribPointer(gl_res.p_a_pos, 2, GL_FLOAT, GL_FALSE,
        sizeof(vdata[0]), (void *)0);
    glEnableVertexAttribArray(gl_res.p_a_size);
    glVertexAttribPointer(gl_res.p_a_size, 1, GL_FLOAT, GL_FALSE,
        sizeof(vdata[0]), (void *)8);
    glEnableVertexAttribArray(gl_res.p_a_alpha);
    glVertexAttribPointer(gl_res.p_a_alpha, 1, GL_FLOAT, GL_FALSE,
        sizeof(vdata[0]), (void *)12);
    glDrawArrays(GL_POINTS, 0, PARTICLE_COUNT);
}

typedef struct {
    GLuint tex;
    int w, h;
    float draw_w, draw_h;
} TextTexture;

static TextTexture text_wjzos_large = {0};
static TextTexture text_the_wjz = {0};
static TextTexture text_ai_note = {0};

static float circle_cx_px, circle_cy_px, circle_radius_px;

static char *find_font(const char *pattern) {
    FcConfig *config = FcInitLoadConfigAndFonts();
    FcPattern *pat = FcNameParse((const FcChar8 *)pattern);
    FcConfigSubstitute(config, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult result;
    FcPattern *match = FcFontMatch(config, pat, &result);
    FcChar8 *file = NULL;
    if (match) FcPatternGetString(match, FC_FILE, 0, &file);
    char *path = file ? strdup((char *)file) : NULL;
    FcPatternDestroy(pat);
    FcPatternDestroy(match);
    FcConfigDestroy(config);
    return path;
}

static TextTexture render_text_to_texture(const char *text, int font_size,
                                           const char *font_pattern,
                                           float r, float g, float b, float a) {
    TextTexture tt = {0};
    char *font_path = find_font(font_pattern);
    if (!font_path) font_path = find_font("sans-serif");

    cairo_font_face_t *face = NULL;
    FT_Library ft = NULL;
    FT_Face ft_face = NULL;
    if (font_path) {
        FT_Init_FreeType(&ft);
        FT_New_Face(ft, font_path, 0, &ft_face);
        face = cairo_ft_font_face_create_for_ft_face(ft_face, 0);
    }

    cairo_surface_t *measure = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    cairo_t *mc = cairo_create(measure);
    if (face) cairo_set_font_face(mc, face);
    cairo_set_font_size(mc, font_size);
    cairo_text_extents_t ext;
    cairo_text_extents(mc, text, &ext);
    tt.w = (int)(ext.width + 8);
    tt.h = (int)(ext.height + font_size + 8);
    if (tt.w < 1) tt.w = 1;
    if (tt.h < 1) tt.h = 1;
    cairo_destroy(mc);
    cairo_surface_destroy(measure);

    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, tt.w, tt.h);
    cairo_t *cr = cairo_create(surf);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    if (face) cairo_set_font_face(cr, face);
    cairo_set_font_size(cr, font_size);
    cairo_move_to(cr, -ext.x_bearing + 4, -ext.y_bearing + 4);
    cairo_show_text(cr, text);
    cairo_destroy(cr);

    unsigned char *data = cairo_image_surface_get_data(surf);

    /* [FIX] Cairo 输出 BGRA，GLES2 需要 RGBA — 转换颜色通道 */
    int npixels = tt.w * tt.h;
    for (int i = 0; i < npixels; i++) {
        unsigned char b = data[i * 4 + 0];
        unsigned char g = data[i * 4 + 1];
        unsigned char r = data[i * 4 + 2];
        unsigned char a = data[i * 4 + 3];
        data[i * 4 + 0] = r;
        data[i * 4 + 1] = g;
        data[i * 4 + 2] = b;
        data[i * 4 + 3] = a;
    }

    glGenTextures(1, &tt.tex);
    glBindTexture(GL_TEXTURE_2D, tt.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tt.w, tt.h, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    cairo_surface_destroy(surf);
    if (ft_face) FT_Done_Face(ft_face);
    if (ft) FT_Done_FreeType(ft);
    free(font_path);

    tt.draw_w = (float)tt.w / drm.width * 2.0f;
    tt.draw_h = (float)tt.h / drm.height * 2.0f;
    return tt;
}

static void text_render(TextTexture *tt, float cx, float cy,
                         float scale, float alpha) {
    if (!tt->tex) return;
    float w = tt->draw_w * scale;
    float h = tt->draw_h * scale;
    float verts[] = {
        cx - w / 2, cy - h / 2, 0, 1,
        cx + w / 2, cy - h / 2, 1, 1,
        cx - w / 2, cy + h / 2, 0, 0,
        cx + w / 2, cy + h / 2, 1, 0,
    };
    glUseProgram(gl_res.tex_prog);
    glBindTexture(GL_TEXTURE_2D, tt->tex);
    float mvp[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    glUniformMatrix4fv(gl_res.t_u_mvp, 1, GL_FALSE, mvp);
    glUniform1f(gl_res.t_u_alpha, alpha);
    glUniform1i(gl_res.t_u_tex, 0);
    glBindBuffer(GL_ARRAY_BUFFER, gl_res.tex_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(gl_res.t_a_pos);
    glVertexAttribPointer(gl_res.t_a_pos, 2, GL_FLOAT, GL_FALSE, 16, (void *)0);
    glEnableVertexAttribArray(gl_res.t_a_tex);
    glVertexAttribPointer(gl_res.t_a_tex, 2, GL_FLOAT, GL_FALSE, 16, (void *)8);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static struct timespec t_start;

static void time_reset(void) { clock_gettime(CLOCK_MONOTONIC, &t_start); }

static float time_elapsed(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - t_start.tv_sec) +
           (now.tv_nsec - t_start.tv_nsec) / 1e9f;
}

static void clear_screen(void) {
    glClearColor(BG_R, BG_G, BG_B, BG_A);
    glClear(GL_COLOR_BUFFER_BIT);
}

static void ring_render(float cx, float cy, float radius,
                         float thickness, float alpha) {
    float verts[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    glUseProgram(gl_res.ring_prog);
    glUniform2f(gl_res.r_u_center, cx, cy);
    glUniform1f(gl_res.r_u_radius, radius);
    glUniform1f(gl_res.r_u_thickness, thickness);
    glUniform1f(gl_res.r_u_alpha, alpha);
    glUniform2f(gl_res.r_u_resolution, (float)drm.width, (float)drm.height);
    GLint a_pos = glGetAttribLocation(gl_res.ring_prog, "a_pos");
    glEnableVertexAttribArray(a_pos);
    glVertexAttribPointer(a_pos, 2, GL_FLOAT, GL_FALSE, 0, verts);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void render_phase1(float t) {
    particles_update(t);
    particles_render();
}

static void render_phase2(float t) {
    float ring_alpha = ease_out_cubic(t);
    float text_alpha = ease_out_cubic(fmaxf(0, t - 0.2f) / 0.8f);

    for (int i = 0; i < PARTICLE_COUNT; i++)
        particles[i].alpha = 1.0f - t;
    particles_render();

    ring_render(circle_cx_px, circle_cy_px, circle_radius_px, 3.0f, ring_alpha);

    float letter_gap = circle_radius_px * 0.5f;
    float wjz_x = (circle_cx_px - circle_radius_px - letter_gap * 1.5f) /
                   drm.width * 2.0f - 1.0f;
    text_render(&text_wjzos_large, wjz_x, 0.0f, 0.7f, text_alpha);
    text_render(&text_the_wjz, 0.0f, -0.6f, 1.0f, text_alpha);
    text_render(&text_ai_note, 0.0f, -0.72f, 1.0f, text_alpha * 0.7f);
}

static void render_phase3(float alpha) {
    ring_render(circle_cx_px, circle_cy_px, circle_radius_px, 3.0f, alpha);
    float letter_gap = circle_radius_px * 0.5f;
    float wjz_x = (circle_cx_px - circle_radius_px - letter_gap * 1.5f) /
                   drm.width * 2.0f - 1.0f;
    text_render(&text_wjzos_large, wjz_x, 0.0f, 0.7f, alpha);
    text_render(&text_the_wjz, 0.0f, -0.6f, 1.0f, alpha);
    text_render(&text_ai_note, 0.0f, -0.72f, 1.0f, alpha * 0.7f);
}

static void render_phase4(float t) {
    float scale = 1.0f + t * 15.0f;
    float alpha = 1.0f - ease_out_cubic(t);
    float char_w = text_wjzos_large.draw_w;
    float gap = char_w * 1.1f;
    for (int i = 0; i < 5; i++) {
        float offset = (i - 2) * gap;
        float x = offset * scale;
        float char_alpha = alpha;
        if (i != 2)
            char_alpha *= fmaxf(0, 1.0f - fabsf(offset * scale) * 2.0f);
        if (char_alpha <= 0) continue;
        text_render(&text_wjzos_large, x, 0.0f, scale, char_alpha);
    }
}

static volatile int running = 1;

static void on_signal(int sig) { (void)sig; running = 0; }

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    printf("[Boot] WJZOS 开机动画启动\n");

    if (drm_init() != 0) {
        fprintf(stderr, "[Boot] DRM 初始化失败\n");
        return 1;
    }
    if (egl_init() != 0) {
        fprintf(stderr, "[Boot] EGL 初始化失败\n");
        return 1;
    }

    /* GLES2 init */
    {
        GLuint pvs = compile_shader(GL_VERTEX_SHADER, particle_vs);
        GLuint pfs = compile_shader(GL_FRAGMENT_SHADER, particle_fs);
        gl_res.particle_prog = link_prog(pvs, pfs);
        gl_res.p_a_pos = glGetAttribLocation(gl_res.particle_prog, "a_pos");
        gl_res.p_a_size = glGetAttribLocation(gl_res.particle_prog, "a_size");
        gl_res.p_a_alpha = glGetAttribLocation(gl_res.particle_prog, "a_alpha");
        glGenBuffers(1, &gl_res.particle_vbo);

        GLuint rvs = compile_shader(GL_VERTEX_SHADER, fullscreen_vs);
        GLuint rfs = compile_shader(GL_FRAGMENT_SHADER, ring_fs);
        gl_res.ring_prog = link_prog(rvs, rfs);
        gl_res.r_u_center = glGetUniformLocation(gl_res.ring_prog, "u_center");
        gl_res.r_u_radius = glGetUniformLocation(gl_res.ring_prog, "u_radius");
        gl_res.r_u_thickness = glGetUniformLocation(gl_res.ring_prog, "u_thickness");
        gl_res.r_u_alpha = glGetUniformLocation(gl_res.ring_prog, "u_alpha");
        gl_res.r_u_resolution = glGetUniformLocation(gl_res.ring_prog, "u_resolution");

        GLuint tvs = compile_shader(GL_VERTEX_SHADER, tex_vs);
        GLuint tfs = compile_shader(GL_FRAGMENT_SHADER, tex_fs);
        gl_res.tex_prog = link_prog(tvs, tfs);
        gl_res.t_a_pos = glGetAttribLocation(gl_res.tex_prog, "a_pos");
        gl_res.t_a_tex = glGetAttribLocation(gl_res.tex_prog, "a_tex");
        gl_res.t_u_mvp = glGetUniformLocation(gl_res.tex_prog, "u_mvp");
        gl_res.t_u_alpha = glGetUniformLocation(gl_res.tex_prog, "u_alpha");
        gl_res.t_u_tex = glGetUniformLocation(gl_res.tex_prog, "u_tex");
        glGenBuffers(1, &gl_res.tex_vbo);

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    circle_radius_ndc = 0.18f;
    circle_cx_px = drm.width / 2.0f;
    circle_cy_px = drm.height / 2.0f;
    circle_radius_px = drm.height * 0.18f;

    particles_init(circle_radius_ndc);

    /* 文字资源 */
    {
        int base_size = drm.height / 12;
        text_wjzos_large = render_text_to_texture(
            "WJZOS", base_size, "Noto Sans,Sans-Serif", 1, 1, 1, 1);
        text_the_wjz = render_text_to_texture(
            "the wjz", base_size / 3, "Noto Sans,Sans-Serif", 0.7, 0.7, 0.7, 1);
        text_ai_note = render_text_to_texture(
            "\xe9\x83\xa8\xe5\x88\x86\xe5\x86\x85\xe5\xae\xb9\xe7\x94\xb1"
            "AI\xe7\x94\x9f\xe6\x88\x90",
            base_size / 4,
            "Noto Sans CJK SC,WenQuanYi Micro Hei,Sans-Serif",
            0.45, 0.45, 0.5, 0.8);
    }

    /* Phase 1 */
    printf("[Boot] Phase 1: 粒子汇聚\n");
    time_reset();
    while (running) {
        float t = time_elapsed();
        if (t >= PHASE1_DURATION) break;
        clear_screen();
        render_phase1(t / PHASE1_DURATION);
        page_flip();
    }

    /* Phase 2 */
    printf("[Boot] Phase 2: 形成 LOGO\n");
    time_reset();
    while (running) {
        float t = time_elapsed();
        if (t >= PHASE2_DURATION) break;
        clear_screen();
        particles_update(1.0f);
        render_phase2(t / PHASE2_DURATION);
        page_flip();
    }

    /* Phase 3 */
    printf("[Boot] Phase 3: 等待系统就绪\n");
    time_reset();
    int signal_received = 0;
    while (running) {
        if (!signal_received && access(PHASE3_SIGNAL, F_OK) == 0) {
            signal_received = 1;
            printf("[Boot] 收到就绪信号\n");
            unlink(PHASE3_SIGNAL);
            time_reset();
        }
        if (signal_received && time_elapsed() >= PHASE3_EXTRA_WAIT) break;
        if (!signal_received && time_elapsed() > 30.0f) {
            printf("[Boot] 超时，继续启动\n");
            break;
        }
        clear_screen();
        render_phase3(1.0f);
        page_flip();
    }

    /* Phase 4 */
    printf("[Boot] Phase 4: 淡出\n");
    time_reset();
    while (running) {
        float t = time_elapsed();
        if (t >= PHASE4_DURATION) break;
        clear_screen();
        render_phase4(t / PHASE4_DURATION);
        page_flip();
    }

    clear_screen();
    page_flip();

    eglDestroySurface(drm.egl_display, drm.egl_surf);
    eglDestroyContext(drm.egl_display, drm.egl_ctx);
    eglTerminate(drm.egl_display);
    if (prev_fb) drmModeRmFB(drm.drm_fd, prev_fb);
    if (prev_bo) gbm_surface_release_buffer(drm.gbm_surf, prev_bo);
    gbm_surface_destroy(drm.gbm_surf);
    gbm_device_destroy(drm.gbm_dev);
    drmModeFreeConnector(drm.conn);
    drmModeFreeResources(drm.res);
    close(drm.drm_fd);

    printf("[Boot] 开机动画完成\n");
    return 0;
}