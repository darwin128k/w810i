#include "w810i/text.h"
#include "font.h"
#include <lh/core/str/utf8.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

static Canvas atlas;

bool text_init(const char *png) { return canvas_load(&atlas, png); }
void text_free(void) { canvas_free(&atlas); }

static const Glyph *glyph(uint32_t code)
{
    int lo = 0, hi = sizeof(font_glyphs) / sizeof(*font_glyphs) - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (font_glyphs[mid].code == code) { return &font_glyphs[mid]; }
        if (font_glyphs[mid].code < code) { lo = mid + 1; } else { hi = mid - 1; }
    }
    return code == '?' ? &font_glyphs[0] : glyph('?');
}
static float width_n(const char *s, size_t bytes, float size)
{
    float w = 0;
    for (const char *end = s + bytes; s < end;) {
        uint32_t code = lh_str_utf8_get_next_code(&s);
        w += glyph(code)->advance;
    }
    return w * size / FONT_SIZE;
}
float text_width(const char *s, float size) { return width_n(s, strlen(s), size); }

static void draw_n(Canvas *c, float x, float y, float size, uint32_t color, const char *s, size_t bytes)
{
    float k = size / FONT_SIZE;
    for (const char *end = s + bytes; s < end;) {
        const Glyph *g = glyph(lh_str_utf8_get_next_code(&s));
        Canvas from = canvas_part(&atlas, (Box){g->x, 0, g->width, FONT_HEIGHT});
        Canvas to = canvas_new((int)ceilf(g->width * k), (int)ceilf(FONT_HEIGHT * k));
        canvas_scale(&from, &to);
        for (int i = 0; i < to.width * to.height; i++) { /* в атласе важна только прозрачность */
            uint8_t *p = to.pixels + i * 4;
            p[0] = color >> 24; p[1] = color >> 16; p[2] = color >> 8;
            p[3] = p[3] * (color & 255) / 255;
        }
        canvas_put(c, &to, (int)roundf(x - FONT_PAD * k), (int)roundf(y));
        canvas_free(&to);
        x += g->advance * k;
    }
}
void text_draw(Canvas *c, float x, float y, float size, uint32_t color, const char *s)
{
    draw_n(c, x, y, size, color, s, strlen(s));
}
void text_draw_box(Canvas *c, float x, float y, float width, float size, uint32_t color, const char *s)
{
    struct { const char *s; size_t bytes; } lines[8];
    int n = 0;
    while (*s && n < 8) {
        const char *end = s, *best = NULL;
        for (;; end++) { /* самый длинный кусок до пробела или «_», который помещается */
            if (*end && *end != ' ' && *end != '_') { continue; }
            size_t bytes = end - s + (*end == '_');
            if (best && width_n(s, bytes, size) > width) { break; }
            best = s + bytes;
            if (!*end) { break; }
        }
        lines[n].s = s;
        lines[n++].bytes = best - s;
        s = best + (*best == ' ');
    }
    float step = size * 1.25f, top = y - step * n / 2;
    for (int i = 0; i < n; i++) {
        draw_n(c, x - width_n(lines[i].s, lines[i].bytes, size) / 2, top + step * i, size, color, lines[i].s, lines[i].bytes);
    }
}
