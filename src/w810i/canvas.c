#include "w810i/canvas.h"
#include "w810i/host.h"
#include <lh/core/draw/image/scale.h>
#include <lh/core/draw/png.h>
#include <lh/core/draw/raster.h>
#include <lh/core/draw/target/backend.h>
#include <lh/os/fs/file.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define ARC_STEPS 48

static lh_draw_target_t target(Canvas *c)
{
    lh_draw_target_t t;
    lh_draw_target_init(&t, c->pixels, c->width, c->height, c->stride);
    return t;
}
static lh_draw_image_t image(const Canvas *c)
{
    lh_draw_image_t i;
    lh_draw_image_init(&i, c->pixels, c->width, c->height, c->stride);
    return i;
}
static lh_math_rect_t rect(int x, int y, int w, int h)
{
    lh_math_rect_t r;
    lh_math_rect_init(&r, x, y, w, h);
    return r;
}

Canvas canvas_new(int width, int height)
{
    return (Canvas){calloc(height, width * 4), width, height, width * 4};
}
void canvas_free(Canvas *c)
{
    free(c->pixels);
    *c = (Canvas){0};
}
bool canvas_load(Canvas *c, const char *png)
{
    size_t size;
    lh_u32_t width, height;
    uint8_t *file = host_load(png, &size);
    *c = (Canvas){0};
    if (file && lh_draw_png_try_probe(file, size, &width, &height)) {
        *c = canvas_new(width, height);
        if (!lh_draw_png_try_decode(file, size, c->pixels, (lh_usize_t)c->stride * height, &width, &height)) { canvas_free(c); }
    }
    free(file);
    return c->pixels != NULL;
}
bool canvas_save(const Canvas *c, const char *png)
{
    lh_usize_t bound, size;
    lh_draw_image_t from = image(c);
    if (!lh_draw_png_try_bound(c->width, c->height, &bound)) { return false; }
    lh_compress_deflate_encoder_t *encoder = malloc(sizeof(*encoder));
    uint8_t *out = malloc(bound);
    lh_compress_deflate_encoder_init(encoder, LH_COMPRESS_DEFLATE_MATCHER_CHAIN_LIMIT);
    lh_os_fs_file_t file;
    lh_os_fs_file_init(&file);
    bool ok = lh_draw_png_try_encode(encoder, &from, out, bound, &size) &&
              lh_os_fs_file_open_cstr(&file, png, lh_fs_file_mode_write) && lh_os_fs_file_write_all(&file, out, size);
    lh_os_fs_file_deinit(&file);
    free(out);
    free(encoder);
    return ok;
}

Canvas canvas_part(const Canvas *c, Box b)
{
    return (Canvas){c->pixels + (size_t)b.y * c->stride + b.x * 4, b.w, b.h, c->stride};
}
void canvas_scale(const Canvas *from, Canvas *to)
{
    lh_draw_image_t i = image(from);
    lh_draw_target_t t = target(to);
    lh_draw_image_try_scale(&i, &t);
}
void canvas_put(Canvas *c, const Canvas *what, int x, int y)
{
    lh_draw_target_t t = target(c);
    lh_draw_image_t i = image(what);
    lh_math_rect_t from = rect(0, 0, what->width, what->height), to = rect(x, y, what->width, what->height);
    lh_draw_target_backend_blit(&t, &i, &from, &to);
}
void canvas_fill(Canvas *c, Box b, uint32_t color)
{
    lh_draw_target_t t = target(c);
    lh_math_rect_t r = rect(b.x, b.y, b.w, b.h);
    lh_draw_target_backend_fill_rect(&t, &r, color);
}
void canvas_border(Canvas *c, Box b, int thickness, uint32_t color)
{
    lh_draw_target_t t = target(c);
    lh_math_rect_t r = rect(b.x, b.y, b.w, b.h), all = rect(0, 0, c->width, c->height);
    lh_draw_target_backend_border(&t, &r, &all, thickness, color);
}
void canvas_arc(Canvas *c, float cx, float cy, float rx, float ry, float from, float sweep, float thickness, uint32_t color)
{
    /* Наружный край туда, внутренний обратно — получается замкнутая полоса. */
    enum { POINTS = 2 * (ARC_STEPS + 1) };
    struct { float x, y; } p[POINTS];
    lh_draw_raster_edge_t edges[POINTS];
    for (int i = 0; i <= ARC_STEPS; i++) {
        float t = from + sweep * i / ARC_STEPS, x = cosf(t), y = sinf(t);
        p[i].x = cx + rx * x; p[i].y = cy + ry * y;
        p[POINTS - 1 - i].x = cx + (rx - thickness) * x; p[POINTS - 1 - i].y = cy + (ry - thickness) * y;
    }
    for (int i = 0; i < POINTS; i++) {
        int next = (i + 1) % POINTS;
        lh_draw_raster_edge_init(&edges[i], p[i].x, p[i].y, p[next].x, p[next].y);
    }
    size_t room = (size_t)(2 * rx + 3) * (size_t)(2 * ry + 3), line = (size_t)(2 * rx + 4) * sizeof(float);
    uint8_t *memory = malloc(room);
    float *scan = malloc(line);
    lh_memory_arena_t arena, scratch;
    lh_memory_arena_init(&arena, memory, room);
    lh_memory_arena_init(&scratch, scan, line);
    lh_s32_t left, top;
    lh_draw_mask_t mask;
    if (lh_draw_raster_try_edges(edges, POINTS, &arena, &scratch, &left, &top, &mask)) {
        lh_draw_target_t t = target(c);
        int w = lh_draw_mask_get_width(&mask), h = lh_draw_mask_get_height(&mask);
        lh_math_rect_t all = rect(0, 0, w, h), to = rect(left, top, w, h);
        lh_draw_target_backend_blit_mask(&t, &mask, &all, &to, color);
    }
    free(scan);
    free(memory);
}
