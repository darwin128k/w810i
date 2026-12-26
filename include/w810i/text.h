/* Надписи из готового атласа assets/font.png. */
#ifndef TEXT_H
#define TEXT_H
#include "w810i/canvas.h"
bool text_init(const char *png);
void text_free(void);
float text_width(const char *s, float size);
void text_draw(Canvas *c, float x, float y, float size, uint32_t color, const char *s);
/* По центру x, с переносом по словам; y — середина блока. */
void text_draw_box(Canvas *c, float x, float y, float width, float size, uint32_t color, const char *s);
#endif
