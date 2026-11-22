/*
 * WjZOS å­ä½æ²æå•æ
 * - FreeType å­ä½åè½½
 * - å­å½æ²æ(ä½å/ç°åº/äºåƒç)
 * - å­ä½çå­˜(LRU)
 * - ä­æ‡å­ä½ææ(åä½/é‘ä½/æ·ä½)
 * - å­ä½åžéæºå¶
 *
 * äè: FreeType2 (ft2build.h)
 * çè‘æ¶é -lfreetype
 */

#include "font.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* FreeType å¤æ‡ä¶(æä¶çè‘) */
#ifdef WJZ_HAS_FREETYPE
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_LCD_FILTER_H
#include FT_TRUETYPE_TABLES_H
#endif

/*  å­ä½å†éƒçæž  */
struct wjz_font {
    char           path[256];
    int            face_index;
    int            size_pt;
    int            dpi;
    wjz_render_mode_t render_mode;
    bool           hinting;
#ifdef WJZ_HAS_FREETYPE
    FT_Face        ft_face;
#endif
    void          *ft_library_ref;  /* æ‡å‘åå FT_Library */
    int            refcount;
};

/*  åå FreeType åº  */
#ifdef WJZ_HAS_FREETYPE
static FT_Library g_ft_library = NULL;
#endif
static bool g_ft_initialized = false;

/*  å­å½çå­˜(çå• LRU ååè)  */
#define CACHE_HASH_SIZE 4096

typedef struct _cache_entry {
    uint32_t           codepoint;
    wjz_font_t        *font;
    wjz_glyph_t        glyph;
    struct _cache_entry *next;
    struct _cache_entry *lru_prev;
    struct _cache_entry *lru_next;
} cache_entry_t;

static cache_entry_t *g_cache_hash[CACHE_HASH_SIZE];
static cache_entry_t *g_cache_lru_head = NULL;
static cache_entry_t *g_cache_lru_tail = NULL;
static int g_cache_count = 0;
static int g_cache_max   = 4096;

static wjz_font_cache_config_t g_cache_cfg = {
    .glyph_cache_size = 4096,
    .atlas_width      = 2048,
    .atlas_height     = 2048,
};

/*  çå­˜åå  */
static unsigned _cache_hash(uint32_t cp, wjz_font_t *font)
{
    unsigned h = (unsigned)(uintptr_t)font;
    h = h * 31 + cp;
    return h % CACHE_HASH_SIZE;
}

/*  çå­˜ææ  */
static cache_entry_t *_cache_find(wjz_font_t *font, uint32_t cp)
{
    unsigned h = _cache_hash(cp, font);
    cache_entry_t *e = g_cache_hash[h];
    while (e) {
        if (e->codepoint == cp && e->font == font) return e;
        e = e->next;
    }
    return NULL;
}

/*  LRU æå‡  */
static void _cache_promote(cache_entry_t *e)
{
    if (e == g_cache_lru_head) return;
    /* æ‘˜é¤ */
    if (e->lru_prev) e->lru_prev->lru_next = e->lru_next;
    if (e->lru_next) e->lru_next->lru_prev = e->lru_prev;
    if (e == g_cache_lru_tail) g_cache_lru_tail = e->lru_prev;
    /* æå°å¤éƒ */
    e->lru_prev = NULL;
    e->lru_next = g_cache_lru_head;
    if (g_cache_lru_head) g_cache_lru_head->lru_prev = e;
    g_cache_lru_head = e;
    if (!g_cache_lru_tail) g_cache_lru_tail = e;
}

/*  çå­˜éé  */
static void _cache_evict(void)
{
    cache_entry_t *old = g_cache_lru_tail;
    if (!old) return;

    /* äéèæ‘˜é¤ */
    g_cache_lru_tail = old->lru_prev;
    if (g_cache_lru_tail) g_cache_lru_tail->lru_next = NULL;
    if (old == g_cache_lru_head) g_cache_lru_head = NULL;

    /* äååæ¶æ‘˜é¤ */
    unsigned h = _cache_hash(old->codepoint, old->font);
    cache_entry_t **pp = &g_cache_hash[h];
    while (*pp) {
        if (*pp == old) { *pp = old->next; break; }
        pp = &(*pp)->next;
    }

    /* é‡æå­å½ */
    if (old->glyph.owns_bitmap) free(old->glyph.bitmap);
    free(old);
    g_cache_count--;
}

/*  çå­˜æå  */
static void _cache_insert(wjz_font_t *font, uint32_t cp, wjz_glyph_t *glyph)
{
    while (g_cache_count >= g_cache_max) _cache_evict();

    cache_entry_t *e = (cache_entry_t *)calloc(1, sizeof(cache_entry_t));
    e->codepoint = cp;
    e->font      = font;
    e->glyph     = *glyph;
    e->glyph.owns_bitmap = false; /* çå­˜ææ */

    unsigned h = _cache_hash(cp, font);
    e->next = g_cache_hash[h];
    g_cache_hash[h] = e;

    /* LRU å¤éƒ */
    e->lru_prev = NULL;
    e->lru_next = g_cache_lru_head;
    if (g_cache_lru_head) g_cache_lru_head->lru_prev = e;
    g_cache_lru_head = e;
    if (!g_cache_lru_tail) g_cache_lru_tail = e;

    g_cache_count++;
}

/*  ååå  */
int wjz_font_init(void)
{
    if (g_ft_initialized) return 0;

#ifdef WJZ_HAS_FREETYPE
    FT_Error err = FT_Init_FreeType(&g_ft_library);
    if (err) {
        fprintf(stderr, "[font] FreeType init failed: %d\n", err);
        return -1;
    }
    /* LCD æ¤æ³ */
    FT_Library_SetLcdFilter(g_ft_library, FT_LCD_FILTER_DEFAULT);
#else
    printf("[font] FreeType not linked, using stub mode\n");
#endif

    memset(g_cache_hash, 0, sizeof(g_cache_hash));
    g_ft_initialized = true;
    return 0;
}

/*  å³é­  */
void wjz_font_shutdown(void)
{
    wjz_font_cache_clear();

#ifdef WJZ_HAS_FREETYPE
    if (g_ft_library) {
        FT_Done_FreeType(g_ft_library);
        g_ft_library = NULL;
    }
#endif
    g_ft_initialized = false;
}

/*  åè½½å­ä½  */
wjz_font_t *wjz_font_load(const char *path, int face_index)
{
    if (!g_ft_initialized) wjz_font_init();

    wjz_font_t *f = (wjz_font_t *)calloc(1, sizeof(wjz_font_t));
    if (!f) return NULL;

    snprintf(f->path, sizeof(f->path), "%s", path);
    f->face_index  = face_index;
    f->size_pt     = 12;
    f->dpi         = 96;
    f->render_mode = WJZ_RENDER_GRAY;
    f->hinting     = true;
    f->refcount    = 1;

#ifdef WJZ_HAS_FREETYPE
    FT_Error err = FT_New_Face(g_ft_library, path, face_index, &f->ft_face);
    if (err) {
        fprintf(stderr, "[font] cannot load '%s' face %d: %d\n", path, face_index, err);
        free(f);
        return NULL;
    }
    f->ft_library_ref = g_ft_library;
    printf("[font] loaded: %s (family=%s, style=%s)\n",
           path, f->ft_face->family_name, f->ft_face->style_name);
#else
    printf("[font] stub load: %s\n", path);
#endif
    return f;
}

wjz_font_t *wjz_font_load_from_memory(const uint8_t *data, size_t size, int face_index)
{
    if (!g_ft_initialized) wjz_font_init();

    wjz_font_t *f = (wjz_font_t *)calloc(1, sizeof(wjz_font_t));
    if (!f) return NULL;

    snprintf(f->path, sizeof(f->path), "<memory:%p>", data);
    f->face_index  = face_index;
    f->size_pt     = 12;
    f->dpi         = 96;
    f->render_mode = WJZ_RENDER_GRAY;
    f->hinting     = true;
    f->refcount    = 1;

#ifdef WJZ_HAS_FREETYPE
    /* FreeType éèäææ•°æå­˜æåžéåºæ·èæå•çèæ•° */
    FT_Error err = FT_New_Memory_Face(g_ft_library, data, (FT_Long)size, face_index, &f->ft_face);
    if (err) {
        fprintf(stderr, "[font] cannot load from memory: %d\n", err);
        free(f);
        return NULL;
    }
#else
    (void)data; (void)size;
#endif
    return f;
}

/*  é‡æå­ä½  */
void wjz_font_free(wjz_font_t *font)
{
    if (!font) return;
    if (--font->refcount > 0) return;

#ifdef WJZ_HAS_FREETYPE
    if (font->ft_face) FT_Done_Face(font->ft_face);
#endif
    free(font);
}

/*  èç½å¤å°  */
void wjz_font_set_size(wjz_font_t *font, int size_pt, int dpi)
{
    if (!font) return;
    font->size_pt = size_pt;
    font->dpi     = dpi;

#ifdef WJZ_HAS_FREETYPE
    FT_Set_Char_Size(font->ft_face, 0, size_pt * 64, dpi, dpi);
#else
    (void)font;
#endif
}

/*  èç½æ²ææå  */
void wjz_font_set_render_mode(wjz_font_t *font, wjz_render_mode_t mode)
{
    if (font) font->render_mode = mode;
}

/*  èç½ hinting  */
void wjz_font_set_hinting(wjz_font_t *font, bool enabled)
{
    if (font) font->hinting = enabled;
}

/*  å­ä½åºé‡  */
wjz_font_metrics_t wjz_font_get_metrics(wjz_font_t *font)
{
    wjz_font_metrics_t m;
    memset(&m, 0, sizeof(m));

    if (!font) return m;

#ifdef WJZ_HAS_FREETYPE
    FT_Face face = font->ft_face;
    m.ascender           = (int)(face->size->metrics.ascender >> 6);
    m.descender          = (int)(face->size->metrics.descender >> 6);
    m.height             = (int)(face->size->metrics.height >> 6);
    m.max_advance_width  = (int)(face->size->metrics.max_advance >> 6);

    /* ä OS/2 èè·åäåçºäæ */
    TT_OS2 *os2 = (TT_OS2 *)FT_Get_Sfnt_Table(face, FT_SFNT_OS2);
    if (os2) {
        m.underline_position  = os2->underlinePosition;
        m.underline_thickness = os2->underlineThickness;
    }
#endif
    return m;
}

/*  å­å½æ²æ  */
wjz_glyph_t *wjz_font_render_glyph(wjz_font_t *font, uint32_t codepoint)
{
    if (!font) return NULL;

    /* åæçå­˜ */
    cache_entry_t *cached = _cache_find(font, codepoint);
    if (cached) {
        _cache_promote(cached);
        wjz_glyph_t *ret = (wjz_glyph_t *)calloc(1, sizeof(wjz_glyph_t));
        *ret = cached->glyph;
        ret->owns_bitmap = false;
        return ret;
    }

    wjz_glyph_t *glyph = (wjz_glyph_t *)calloc(1, sizeof(wjz_glyph_t));
    if (!glyph) return NULL;

    glyph->codepoint = codepoint;

#ifdef WJZ_HAS_FREETYPE
    FT_Face face = font->ft_face;
    FT_Int32 load_flags = FT_LOAD_DEFAULT;

    if (!font->hinting) load_flags |= FT_LOAD_NO_HINTING;

    switch (font->render_mode) {
    case WJZ_RENDER_MONO:
        load_flags |= FT_LOAD_MONOCHROME;
        break;
    case WJZ_RENDER_LCD_H:
    case WJZ_RENDER_LCD_V:
        load_flags |= FT_LOAD_TARGET_LCD;
        break;
    default:
        load_flags |= FT_LOAD_TARGET_NORMAL;
        break;
    }

    FT_Error err = FT_Load_Char(face, codepoint, load_flags);
    if (err) { free(glyph); return NULL; }

    FT_Render_Mode render_mode = FT_RENDER_MODE_NORMAL;
    switch (font->render_mode) {
    case WJZ_RENDER_MONO:  render_mode = FT_RENDER_MODE_MONO;  break;
    case WJZ_RENDER_LCD_H: render_mode = FT_RENDER_MODE_LCD;   break;
    case WJZ_RENDER_LCD_V: render_mode = FT_RENDER_MODE_LCD_V; break;
    default:               render_mode = FT_RENDER_MODE_NORMAL; break;
    }

    err = FT_Render_Glyph(face->glyph, render_mode);
    if (err) { free(glyph); return NULL; }

    FT_Bitmap *bmp = &face->glyph->bitmap;

    glyph->width     = (int)bmp->width;
    glyph->height    = (int)bmp->rows;
    glyph->pitch     = (int)bmp->pitch;
    glyph->bearing_x = face->glyph->bitmap_left;
    glyph->bearing_y = face->glyph->bitmap_top;
    glyph->advance_x = (int)(face->glyph->advance.x);
    glyph->mode      = font->render_mode;

    /* æ·èä½å */
    size_t bmp_size = (size_t)bmp->pitch * bmp->rows;
    if (bmp_size > 0 && bmp->buffer) {
        glyph->bitmap = (uint8_t *)malloc(bmp_size);
        if (glyph->bitmap) {
            memcpy(glyph->bitmap, bmp->buffer, bmp_size);
            glyph->owns_bitmap = true;
        }
    }
#else
    /* æ FreeType: çæåä½å­å½ */
    glyph->width     = 10;
    glyph->height    = 14;
    glyph->pitch     = 10;
    glyph->bearing_x = 0;
    glyph->bearing_y = 12;
    glyph->advance_x = 10 << 6;
    glyph->mode      = WJZ_RENDER_GRAY;
    glyph->bitmap    = (uint8_t *)calloc(1, 140);
    glyph->owns_bitmap = true;
#endif

    /* æåçå­˜ */
    _cache_insert(font, codepoint, glyph);

    wjz_glyph_t *ret = (wjz_glyph_t *)calloc(1, sizeof(wjz_glyph_t));
    *ret = *glyph;
    ret->owns_bitmap = false;
    return ret;
}

/*  é‡æå­å½  */
void wjz_glyph_free(wjz_glyph_t *glyph)
{
    if (!glyph) return;
    if (glyph->owns_bitmap) free(glyph->bitmap);
    free(glyph);
}

/*  Kerning  */
int wjz_font_get_kerning(wjz_font_t *font, uint32_t left, uint32_t right)
{
    if (!font) return 0;
#ifdef WJZ_HAS_FREETYPE
    if (!FT_HAS_KERNING(font->ft_face)) return 0;
    FT_UInt l = FT_Get_Char_Index(font->ft_face, left);
    FT_UInt r = FT_Get_Char_Index(font->ft_face, right);
    FT_Vector kern;
    FT_Get_Kerning(font->ft_face, l, r, FT_KERNING_DEFAULT, &kern);
    return (int)(kern.x >> 6);
#else
    (void)left; (void)right;
    return 0;
#endif
}

/*  æ‡æ¬å½åº  */
int wjz_font_text_width(wjz_font_t *font, const char *utf8_text)
{
    if (!font || !utf8_text) return 0;

    int width = 0;
    const uint8_t *p = (const uint8_t *)utf8_text;
    uint32_t prev_cp = 0;

    while (*p) {
        uint32_t cp;
        if (*p < 0x80) { cp = *p++; }
        else if ((*p & 0xE0) == 0xC0) { cp = (*p++ & 0x1F) << 6;  cp |= (*p++ & 0x3F); }
        else if ((*p & 0xF0) == 0xE0) { cp = (*p++ & 0x0F) << 12; cp |= (*p++ & 0x3F) << 6; cp |= (*p++ & 0x3F); }
        else if ((*p & 0xF8) == 0xF0) { cp = (*p++ & 0x07) << 18; cp |= (*p++ & 0x3F) << 12; cp |= (*p++ & 0x3F) << 6; cp |= (*p++ & 0x3F); }
        else { p++; continue; }

        wjz_glyph_t *g = wjz_font_render_glyph(font, cp);
        if (g) {
            width += g->advance_x >> 6;
            if (prev_cp) width += wjz_font_get_kerning(font, prev_cp, cp);
            prev_cp = cp;
            wjz_glyph_free(g);
        }
    }
    return width;
}

int wjz_font_text_width_utf32(wjz_font_t *font, const uint32_t *codepoints, int count)
{
    if (!font || !codepoints) return 0;

    int width = 0;
    for (int i = 0; i < count; i++) {
        wjz_glyph_t *g = wjz_font_render_glyph(font, codepoints[i]);
        if (g) {
            width += g->advance_x >> 6;
            if (i > 0) width += wjz_font_get_kerning(font, codepoints[i-1], codepoints[i]);
            wjz_glyph_free(g);
        }
    }
    return width;
}

/*  çå­˜çç†  */
void wjz_font_cache_init(wjz_font_cache_config_t *cfg)
{
    if (cfg) g_cache_cfg = *cfg;
    g_cache_max = g_cache_cfg.glyph_cache_size;
    wjz_font_cache_clear();
}

void wjz_font_cache_clear(void)
{
    for (int i = 0; i < CACHE_HASH_SIZE; i++) {
        cache_entry_t *e = g_cache_hash[i];
        while (e) {
            cache_entry_t *next = e->next;
            if (e->glyph.owns_bitmap) free(e->glyph.bitmap);
            free(e);
            e = next;
        }
        g_cache_hash[i] = NULL;
    }
    g_cache_lru_head = NULL;
    g_cache_lru_tail = NULL;
    g_cache_count    = 0;
}

wjz_glyph_t *wjz_font_cache_get(wjz_font_t *font, uint32_t codepoint)
{
    cache_entry_t *e = _cache_find(font, codepoint);
    if (e) {
        _cache_promote(e);
        wjz_glyph_t *ret = (wjz_glyph_t *)calloc(1, sizeof(wjz_glyph_t));
        *ret = e->glyph;
        ret->owns_bitmap = false;
        return ret;
    }
    return wjz_font_render_glyph(font, codepoint);
}

/*  åžéæºå¶  */
void wjz_font_fallback_init(wjz_font_fallback_t *fb)
{
    memset(fb, 0, sizeof(*fb));
}

void wjz_font_fallback_add(wjz_font_fallback_t *fb, const char *family)
{
    if (fb->count >= WJZ_FONT_FALLBACK_MAX) return;
    fb->families[fb->count] = strdup(family);
    fb->count++;
}

wjz_font_t *wjz_font_fallback_find(wjz_font_fallback_t *fb, uint32_t codepoint,
                                    int size_pt, int dpi)
{
    /*
     * éå†åžéé,å°è•åè½½æäªå­ä½å¹¶æ£ææ˜ååå«èçç¹ã
     * ååžéç³çä­,äåæ£æå­ä½ç cmap èã
     */
    for (int i = 0; i < fb->count; i++) {
        /* æžéè·å(çå: å‡è /usr/share/fonts/<family>/<family>.ttf) */
        char path[512];
        snprintf(path, sizeof(path), "/usr/share/fonts/%s/%s.ttf",
                 fb->families[i], fb->families[i]);

        wjz_font_t *f = wjz_font_load(path, 0);
        if (!f) continue;

        wjz_font_set_size(f, size_pt, dpi);

#ifdef WJZ_HAS_FREETYPE
        FT_UInt idx = FT_Get_Char_Index(f->ft_face, codepoint);
        if (idx != 0) return f; /* æå°äº† */
#endif
        wjz_font_free(f);
    }
    return NULL;
}

/*  ä­æ‡å­ä½éè  */
typedef struct {
    const char *family;
    const char *path;
} cn_font_entry_t;

static const cn_font_entry_t CN_FONTS[] = {
    [WJZ_CN_FONT_SONGTI]   = { "SimSun",   "/usr/share/fonts/truetype/simsun.ttc" },
    [WJZ_CN_FONT_HEITI]    = { "SimHei",   "/usr/share/fonts/truetype/simhei.ttf" },
    [WJZ_CN_FONT_KAITI]    = { "KaiTi",    "/usr/share/fonts/truetype/kaiti.ttf" },
    [WJZ_CN_FONT_FANGSONG] = { "FangSong", "/usr/share/fonts/truetype/fangsong.ttf" },
};

wjz_font_t *wjz_font_load_chinese(wjz_cn_font_t type, int size_pt, int dpi)
{
    if (type < 0 || type > WJZ_CN_FONT_FANGSONG) return NULL;

    const cn_font_entry_t *entry = &CN_FONTS[type];
    wjz_font_t *f = wjz_font_load(entry->path, 0);
    if (!f) {
        /* å¤‡éè·å */
        char alt[512];
        snprintf(alt, sizeof(alt), "/usr/share/fonts/wjzos/%s.ttf", entry->family);
        f = wjz_font_load(alt, 0);
    }
    if (f) wjz_font_set_size(f, size_pt, dpi);
    return f;
}
