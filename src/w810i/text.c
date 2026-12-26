#include "w810i/text.h"
#include "font.h"

static SDL_Texture *atlas;

bool text_init(SDL_Renderer *r, const char *png)
{
    SDL_Surface *s = SDL_LoadPNG(png);
    atlas = s ? SDL_CreateTextureFromSurface(r, s) : NULL;
    SDL_DestroySurface(s);
    if (atlas) { SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND); }
    return atlas != NULL;
}
void text_free(void) { SDL_DestroyTexture(atlas); atlas = NULL; }

static const Glyph *glyph(Uint32 code)
{
    int lo = 0, hi = SDL_arraysize(font_glyphs) - 1;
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
    while (bytes) {
        Uint32 code = SDL_StepUTF8(&s, &bytes);
        if (!code) { break; }
        w += glyph(code)->advance;
    }
    return w * size / FONT_SIZE;
}
float text_width(const char *s, float size) { return width_n(s, SDL_strlen(s), size); }

static void draw_n(SDL_Renderer *r, float x, float y, float size, SDL_Color c, const char *s, size_t bytes)
{
    float k = size / FONT_SIZE;
    SDL_SetTextureColorMod(atlas, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(atlas, c.a);
    while (bytes) {
        Uint32 code = SDL_StepUTF8(&s, &bytes);
        if (!code) { break; }
        const Glyph *g = glyph(code);
        SDL_FRect from = {g->x, 0, g->width, FONT_HEIGHT}, to = {x - FONT_PAD * k, y, g->width * k, FONT_HEIGHT * k};
        SDL_RenderTexture(r, atlas, &from, &to);
        x += g->advance * k;
    }
}
void text_draw(SDL_Renderer *r, float x, float y, float size, SDL_Color c, const char *s)
{
    draw_n(r, x, y, size, c, s, SDL_strlen(s));
}
void text_draw_box(SDL_Renderer *r, float x, float y, float width, float size, SDL_Color c, const char *s)
{
    struct { const char *s; size_t bytes; } lines[6];
    int n = 0;
    while (*s && n < 6) {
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
        draw_n(r, x - width_n(lines[i].s, lines[i].bytes, size) / 2, top + step * i, size, c, lines[i].s, lines[i].bytes);
    }
}
