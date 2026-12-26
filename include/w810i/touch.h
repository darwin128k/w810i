/* Нажатие мышью по экрану телефона. Экран у W810 не сенсорный: щелчок превращается в кнопки. */
#ifndef TOUCH_H
#define TOUCH_H
#include "w810i/keys.h"

/* Кадр — RGBA, SCREEN_W × SCREEN_H. */
typedef struct TouchBar { int top, bottom; } TouchBar; /* строки [top, bottom) */
/* Полоса, которой прошивка выделяет строку списка; false — на экране её нет. */
bool touch_find_bar(const uint8_t *frame, TouchBar *bar);
/* Главное меню: значки сеткой 3 × 4. */
bool touch_is_grid(const uint8_t *frame);

/* Экран радио узнаём по шкале частот: рисунок делений одинаков во всех темах. */
bool touch_is_radio(const uint8_t *frame);
/* Кнопка для стрелок и цифр на экране радио; на шкале — KEY_NONE и частота в *khz, иначе там 0. */
Key touch_radio(int x, int y, int *khz);

/* Ведёт выделение к месту щелчка по одной строке и каждый раз смотрит, где оно оказалось. */
typedef struct Touch {
    bool active, down; /* down — шли вниз */
    int y, steps;
    TouchBar from;     /* где полоса была до нажатия */
    uint64_t pressed;
} Touch;
/* Кнопка, которую надо нажать сейчас, или KEY_NONE. */
Key touch_start(Touch *t, const uint8_t *frame, int x, int y, uint64_t now_ms);
/* Звать, пока t->active; quiet — экран успел перерисоваться и нажатия кончились. */
Key touch_step(Touch *t, const uint8_t *frame, bool quiet, uint64_t now_ms);
#endif
