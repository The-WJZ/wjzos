#ifndef WJZOS_FONT_H
#define WJZOS_FONT_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/*  æ²ææå  */
typedef enum {
    WJZ_RENDER_MONO     = 0,  /* 1-bit ä½å */
    WJZ_RENDER_GRAY     = 1,  /* 8-bit ç°åº */
    WJZ_RENDER_LCD_H    = 2,  /* æ°å¹³äºåƒç(LCD) */
    WJZ_RENDER_LCD_V    = 3,  /* åžçäºåƒç */
} wjz_render_mode_t;

/*  å­å½æ•°æ  */
typedef struct {
    uint32_t  codepoint;       /* Unicode çç¹ */
    int       width;           /* ä½åå½(px) */
    int       height;          /* ä½åé«˜(px) */
    int       pitch;           /* èå­èæ•° */
    int       bearing_x;       /* å·äè½æ */
    int       bearing_y;       /* é¶éƒè½æ */
    int       advance_x;       /* æ°å¹³æ­è(26.6 åç¹) */
    uint8_t  *bitmap;          /* åƒçæ•°æ */
    wjz_render_mode_t mode;    /* æ²ææå */
    bool      owns_bitmap;     /* æ˜åææ bitmap å†å­˜ */
} wjz_glyph_t;

/*  å­ä½åºé‡  */
typedef struct {
    int  ascender;             /* äå‡é«˜åº(px) */
    int  descender;            /* äéé«˜åº(pxèå) */
    int  height;               /* èé«˜(px) */
    int  max_advance_width;
    int  max_advance_height;
    int  underline_position;
    int  underline_thickness;
} wjz_font_metrics_t;

/*  å­ä½åæ(å†éƒäéæ˜)  */
typedef struct wjz_font wjz_font_t;

/*  å­ä½çå­˜éç½  */
typedef struct {
    int  glyph_cache_size;     /* å­å½çå­˜æçæ•°(é˜è¤ 4096) */
    int  atlas_width;          /* åé†å½(é˜è¤ 2048) */
    int  atlas_height;         /* åé†é«˜(é˜è¤ 2048) */
} wjz_font_cache_config_t;

/*  å­ä½åžéé  */
#define WJZ_FONT_FALLBACK_MAX 8

typedef struct {
    char *families[WJZ_FONT_FALLBACK_MAX];
    int   count;
} wjz_font_fallback_t;

/*  API  */

/* åååå­ä½å•æ */
int  wjz_font_init(void);
void wjz_font_shutdown(void);

/* åè½½å­ä½æ‡ä¶ */
wjz_font_t *wjz_font_load(const char *path, int face_index);
wjz_font_t *wjz_font_load_from_memory(const uint8_t *data, size_t size, int face_index);
void         wjz_font_free(wjz_font_t *font);

/* å­ä½éç½ */
void wjz_font_set_size(wjz_font_t *font, int size_pt, int dpi);
void wjz_font_set_render_mode(wjz_font_t *font, wjz_render_mode_t mode);
void wjz_font_set_hinting(wjz_font_t *font, bool enabled);

/* åºé‡ */
wjz_font_metrics_t wjz_font_get_metrics(wjz_font_t *font);

/* å­å½æä½ */
wjz_glyph_t *wjz_font_render_glyph(wjz_font_t *font, uint32_t codepoint);
void         wjz_glyph_free(wjz_glyph_t *glyph);
int          wjz_font_get_kerning(wjz_font_t *font, uint32_t left, uint32_t right);

/* æ‡æ¬æé‡ */
int  wjz_font_text_width(wjz_font_t *font, const char *utf8_text);
int  wjz_font_text_width_utf32(wjz_font_t *font, const uint32_t *codepoints, int count);

/*  å­ä½çå­˜  */
void wjz_font_cache_init(wjz_font_cache_config_t *cfg);
void wjz_font_cache_clear(void);
wjz_glyph_t *wjz_font_cache_get(wjz_font_t *font, uint32_t codepoint);

/*  åžéæºå¶  */
void wjz_font_fallback_init(wjz_font_fallback_t *fb);
void wjz_font_fallback_add(wjz_font_fallback_t *fb, const char *family);
wjz_font_t *wjz_font_fallback_find(wjz_font_fallback_t *fb, uint32_t codepoint,
                                    int size_pt, int dpi);

/*  ä­æ‡å­ä½éè  */
typedef enum {
    WJZ_CN_FONT_SONGTI  = 0,   /* åä½ */
    WJZ_CN_FONT_HEITI   = 1,   /* é‘ä½ */
    WJZ_CN_FONT_KAITI   = 2,   /* æ·ä½ */
    WJZ_CN_FONT_FANGSONG = 3,  /* äå */
} wjz_cn_font_t;

wjz_font_t *wjz_font_load_chinese(wjz_cn_font_t type, int size_pt, int dpi);

#endif /* WJZOS_FONT_H */
