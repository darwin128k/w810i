/* Надписи из готового атласа assets/font.png. */
#ifndef TEXT_H
#define TEXT_H
#include <SDL3/SDL.h>
bool text_init(SDL_Renderer *r, const char *png);
void text_free(void);
float text_width(const char *s, float size);
void text_draw(SDL_Renderer *r, float x, float y, float size, SDL_Color color, const char *s);
/* По центру x, с переносом по словам; y — середина блока. */
void text_draw_box(SDL_Renderer *r, float x, float y, float width, float size, SDL_Color color, const char *s);
#endif
