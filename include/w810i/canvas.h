/* Холст: картинка RGBA в памяти и то, чем на ней рисуют. */
#ifndef CANVAS_H
#define CANVAS_H
#include <stdbool.h>
#include <stdint.h>

typedef struct Canvas {
    uint8_t *pixels;
    int width, height, stride; /* stride — байт в строке */
} Canvas;
typedef struct Box { int x, y, w, h; } Box;

/* Цвета — 0xRRGGBBAA. */
Canvas canvas_new(int width, int height); /* прозрачный */
bool canvas_load(Canvas *c, const char *png);
bool canvas_save(const Canvas *c, const char *png);
void canvas_free(Canvas *c);
Canvas canvas_part(const Canvas *c, Box box); /* окно в те же точки, free не нужен; box внутри c */
void canvas_scale(const Canvas *from, Canvas *to); /* заменяет точки to */
void canvas_put(Canvas *c, const Canvas *what, int x, int y); /* накладывает с прозрачностью */
void canvas_fill(Canvas *c, Box box, uint32_t color);
void canvas_border(Canvas *c, Box box, int thickness, uint32_t color);
/* Дуга эллипса от угла from на sweep радиан, thickness — внутрь от радиуса. */
void canvas_arc(Canvas *c, float cx, float cy, float rx, float ry, float from, float sweep, float thickness, uint32_t color);
#endif
