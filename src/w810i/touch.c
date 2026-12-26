#include "w810i/touch.h"
#include <stdlib.h>
#include <string.h>

#define TITLE_Y 45    /* ниже строки состояния и заголовка */
#define SOFT_Y 196    /* подписи программных кнопок */
#define BAR_MIN 14
#define BAR_MAX 64
#define EDGE 40       /* перепад яркости канала на краю полосы */
#define BAR_COLUMNS 60
#define OVERLAP 5     /* полоса заходит на верх следующей строки */
#define MAX_STEPS 12
#define ANSWER_MS 1500 /* дольше экран не ждём */
#define SETTLE_MS 500  /* бегущая строка не затихает никогда */

static const uint8_t *at(const uint8_t *frame, int x, int y) { return frame + (y * SCREEN_W + x) * 4; }

static int difference(const uint8_t *a, const uint8_t *b)
{
    return abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2]);
}

/* Сила края в столбце: полоса лежит на ровном фоне, поэтому сверху и снизу перепад одинаков. */
static int column(const uint8_t *frame, int x, int top, int bottom)
{
    const uint8_t *above = at(frame, x, top - 1), *first = at(frame, x, top);
    const uint8_t *last = at(frame, x, bottom - 1), *below = at(frame, x, bottom);
    int best = 0;
    for (int c = 0; c < 3; c++) {
        int a = first[c] - above[c], b = last[c] - below[c];
        int low = abs(a) < abs(b) ? abs(a) : abs(b);
        if ((a > 0) != (b > 0) || abs(a - b) > low / 8 + 8) { continue; }
        if (low > best) { best = low; }
    }
    return best;
}

bool touch_find_bar(const uint8_t *frame, TouchBar *bar)
{
    int best = 0;
    for (int top = TITLE_Y; top + BAR_MIN < SOFT_Y; top++) {
        int strong = 0;
        for (int x = 2; x < 150; x++) {
            const uint8_t *p = at(frame, x, top), *q = at(frame, x, top - 1);
            strong += abs(p[0] - q[0]) >= EDGE || abs(p[1] - q[1]) >= EDGE || abs(p[2] - q[2]) >= EDGE;
        }
        if (strong < BAR_COLUMNS) { continue; }
        for (int bottom = top + BAR_MIN; bottom <= top + BAR_MAX && bottom <= SOFT_Y; bottom++) {
            int columns = 0, sum = 0, left = 0;
            for (int x = 2; x < 150; x++) {
                int edge = column(frame, x, top, bottom);
                if (edge >= EDGE) { columns++; sum += edge; left += x >= 12 && x < 60; }
            }
            /* полоса идёт от левого края без разрывов, иначе это рамка или ползунок */
            if (columns >= BAR_COLUMNS && left >= 29 && sum > best) { best = sum; *bar = (TouchBar){top, bottom}; }
        }
    }
    return best > 0;
}

/* Сколько резких переходов по горизонтали: значок или текст против ровного фона. */
static int detail(const uint8_t *frame, int x0, int x1, int y0, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) { n += difference(at(frame, x, y), at(frame, x + 1, y)) > 60; }
    }
    return n;
}

#define CELL_W 56
#define CELL_H 35
#define CELL_X 32 /* середина первого значка */
#define CELL_Y 63
bool touch_is_grid(const uint8_t *frame)
{
    int busy_gaps = 0;
    for (int row = 0; row < 4; row++) {
        int y = CELL_Y + CELL_H * row;
        for (int col = 0; col < 3; col++) {
            int x = CELL_X + CELL_W * col;
            if (detail(frame, x - 12, x + 12, y - 10, y + 10) < 15) { return false; }
        }
        for (int col = 0; col < 4; col++) {
            int x = CELL_X - CELL_W / 2 + CELL_W * col;
            busy_gaps += detail(frame, x > 3 ? x - 3 : 0, x < SCREEN_W - 4 ? x + 3 : SCREEN_W - 1, y - 10, y + 10) > 2;
        }
    }
    return busy_gaps <= 3; /* выделенный значок крупнее соседей */
}

#define RULER_Y 167
#define RULER_X 24     /* первое деление, 87,5 МГц; дальше через 3 точки по 0,5 МГц */
#define RULER_TICKS 42
bool touch_is_radio(const uint8_t *frame)
{
    int ticks = 0;
    for (int i = 0; i < RULER_TICKS; i++) {
        const uint8_t *p = at(frame, RULER_X + 3 * i, RULER_Y);
        ticks += difference(p, p - 4) > 60 && difference(p, p + 4) > 60 && difference(p - 4, p + 4) < 60;
    }
    return ticks >= RULER_TICKS - 4;
}
Key touch_radio(int x, int y, int *khz)
{
    *khz = 0;
    if (y >= SOFT_Y || y < 47) { return KEY_NONE; }
    if (y < 107) { return x < 122 ? KEY_NONE : y < 80 ? KEY_UP : KEY_DOWN; } /* сохранённые станции */
    if (y < 154) { return x < 48 ? KEY_LEFT : x >= 132 ? KEY_RIGHT : KEY_SELECT; }
    int at_khz = 87500 + (x - RULER_X) * 1000 / 6;
    *khz = at_khz < 87500 ? 87500 : at_khz > 108000 ? 108000 : (at_khz + 50) / 100 * 100;
    return KEY_NONE;
}

static int limit(int v, int max) { return v > max ? max : v < 0 ? 0 : v; }

static Key move(Touch *t, TouchBar bar, uint64_t now)
{
    t->down = t->y >= bar.bottom;
    t->from = bar;
    t->pressed = now;
    t->steps++;
    t->active = true;
    return t->down ? KEY_DOWN : KEY_UP;
}

Key touch_start(Touch *t, const uint8_t *frame, int x, int y, uint64_t now)
{
    *t = (Touch){.y = y};
    if (y >= SOFT_Y) { return x < SCREEN_W * 2 / 5 ? KEY_SOFT_LEFT : x >= SCREEN_W * 3 / 5 ? KEY_SOFT_RIGHT : KEY_SELECT; }
    TouchBar bar;
    if (touch_find_bar(frame, &bar)) {
        if (y >= bar.top && y < bar.bottom) { return KEY_SELECT; }
        if (y < TITLE_Y) { return x < SCREEN_W / 3 ? KEY_LEFT : x >= SCREEN_W * 2 / 3 ? KEY_RIGHT : KEY_NONE; } /* вкладки */
        /* Мимо строк списка не нажимаем: выделение ушло бы по кругу. */
        if (detail(frame, 4, 160, limit(y - 7, SCREEN_H - 14), limit(y + 7, SCREEN_H)) < 12) { return KEY_NONE; }
        return move(t, bar, now);
    }
    if (y >= TITLE_Y && touch_is_grid(frame)) { /* пункты сетки открываются цифрами */
        int col = limit((x - (CELL_X - CELL_W / 2)) / CELL_W, 2), row = limit((y - (CELL_Y - CELL_H / 2)) / CELL_H, 3);
        return (Key)(KEY_1 + row * 3 + col);
    }
    return KEY_NONE;
}

Key touch_step(Touch *t, const uint8_t *frame, bool quiet, uint64_t now)
{
    TouchBar bar;
    uint64_t passed = now - t->pressed;
    if (!t->active || (!quiet && passed < SETTLE_MS)) { return KEY_NONE; }
    bool found = touch_find_bar(frame, &bar);
    if (!found || bar.top == t->from.top) {
        if (passed >= ANSWER_MS) { t->active = false; }
        return KEY_NONE;
    }
    if (t->down) { bar.bottom -= OVERLAP; }
    t->active = false;
    if (t->down != (bar.top > t->from.top)) { return KEY_NONE; } /* ушли по кругу */
    if (t->y >= bar.top && t->y < bar.bottom) { return KEY_SELECT; }
    if (t->down != (t->y >= bar.bottom) || t->steps >= MAX_STEPS) { return KEY_NONE; }
    return move(t, bar, now);
}
