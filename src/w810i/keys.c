#include "w810i/keys.h"
#include <string.h>

const KeyInfo key_info[KEY_COUNT] = {
    /* Порядок важен: круглые кнопки лежат поверх соседних. */
    [KEY_WALKMAN] = {"walkman", "Walkman", MSG_NONE, true, 285, 1530, 418, 1745},
    [KEY_ACTIVITY] = {"activity", NULL, MSG_KEY_ACTIVITY, true, 1188, 1530, 1322, 1745},
    [KEY_SELECT] = {"select", NULL, MSG_KEY_SELECT, true, 726, 1557, 876, 1707},
    [KEY_POWER] = {"power", NULL, MSG_KEY_POWER, false, 330, 172, 480, 250},
    [KEY_CAMERA] = {"camera", NULL, MSG_KEY_CAMERA, false, 1345, 1595, 1420, 1935},
    [KEY_VOLUME_UP] = {"volume-up", NULL, MSG_KEY_VOLUME_UP, false, 1345, 385, 1420, 545},
    [KEY_VOLUME_DOWN] = {"volume-down", NULL, MSG_KEY_VOLUME_DOWN, false, 1345, 545, 1420, 705},
    [KEY_SOFT_LEFT] = {"soft-left", NULL, MSG_KEY_SOFT_LEFT, false, 330, 1470, 597, 1638},
    [KEY_BACK] = {"back", NULL, MSG_KEY_BACK, false, 330, 1638, 597, 1808},
    [KEY_SOFT_RIGHT] = {"soft-right", NULL, MSG_KEY_SOFT_RIGHT, false, 1008, 1470, 1275, 1638},
    [KEY_CLEAR] = {"clear", "C", MSG_NONE, false, 1008, 1638, 1275, 1808},
#define DIGIT(id, name, label, x, y) [id] = {name, label, MSG_NONE, false, x, y, (x) + 268, (y) + 108}
    DIGIT(KEY_1, "1", "1", 364, 1870), DIGIT(KEY_2, "2", "2", 669, 1870), DIGIT(KEY_3, "3", "3", 975, 1870),
    DIGIT(KEY_4, "4", "4", 364, 2012), DIGIT(KEY_5, "5", "5", 669, 2012), DIGIT(KEY_6, "6", "6", 975, 2012),
    DIGIT(KEY_7, "7", "7", 364, 2157), DIGIT(KEY_8, "8", "8", 669, 2157), DIGIT(KEY_9, "9", "9", 975, 2157),
    DIGIT(KEY_STAR, "star", "*", 364, 2300), DIGIT(KEY_0, "0", "0", 669, 2300), DIGIT(KEY_HASH, "hash", "#", 975, 2300),
    [KEY_UP] = {"up", NULL, MSG_KEY_UP, false, 0, 0, 0, 0},
    [KEY_DOWN] = {"down", NULL, MSG_KEY_DOWN, false, 0, 0, 0, 0},
    [KEY_LEFT] = {"left", NULL, MSG_KEY_LEFT, false, 0, 0, 0, 0},
    [KEY_RIGHT] = {"right", NULL, MSG_KEY_RIGHT, false, 0, 0, 0, 0},
    [KEY_PLAY_PAUSE] = {"play-pause", NULL, MSG_ACT_PLAY, false, 0, 0, 0, 0},
};

Key key_at(float x, float y)
{
    for (int i = 0; i < KEY_COUNT; i++) {
        const KeyInfo *k = &key_info[i];
        if (!k->x1) { continue; }
        if (k->oval) {
            float dx = (2 * x - k->x0 - k->x1) / (k->x1 - k->x0);
            float dy = (2 * y - k->y0 - k->y1) / (k->y1 - k->y0);
            if (dx * dx + dy * dy <= 1) { return (Key)i; }
        } else if (x >= k->x0 && x < k->x1 && y >= k->y0 && y < k->y1) {
            return (Key)i;
        }
    }
    float dx = x - RING_X, dy = y - RING_Y;
    if (dx * dx + dy * dy > 180 * 180) { return KEY_NONE; }
    if (dx * dx > dy * dy) { return dx > 0 ? KEY_RIGHT : KEY_LEFT; }
    return dy > 0 ? KEY_DOWN : KEY_UP;
}

Key key_by_name(const char *name)
{
    for (int i = 0; i < KEY_COUNT; i++) {
        if (!strcmp(key_info[i].name, name)) { return (Key)i; }
    }
    return KEY_NONE;
}

void key_center(Key key, float *x, float *y)
{
    const KeyInfo *k = &key_info[key];
    *x = k->x1 ? (k->x0 + k->x1) / 2.f : RING_X + (key == KEY_RIGHT ? 140 : key == KEY_LEFT ? -140 : 0);
    *y = k->x1 ? (k->y0 + k->y1) / 2.f : RING_Y + (key == KEY_DOWN ? 140 : key == KEY_UP ? -140 : 0);
}

static bool wanted(const KeyQueue *q, Key key)
{
    for (unsigned i = q->count; i-- > 0;) {
        if (q->events[i].key == key) { return q->events[i].on; }
    }
    return q->down >> key & 1;
}

static void put(KeyQueue *q, Key key, bool on)
{
    if (key < 0 || key >= KEY_COUNT || wanted(q, key) == on) { return; }
    /* Место под отпускания держим всегда, иначе кнопка могла бы залипнуть. */
    unsigned limit = sizeof(q->events) / sizeof(q->events[0]) - (on ? KEY_COUNT : 0);
    if (q->count >= limit) { return; }
    q->events[q->count].key = key;
    q->events[q->count++].on = on;
}
void keys_press(KeyQueue *q, Key key) { put(q, key, true); }
void keys_release(KeyQueue *q, Key key) { put(q, key, false); }
void keys_release_all(KeyQueue *q)
{
    for (int i = 0; i < KEY_COUNT; i++) { put(q, (Key)i, false); }
}

bool keys_step(KeyQueue *q, uint64_t now)
{
    if (!q->count) { return false; }
    Key key = q->events[0].key;
    bool on = q->events[0].on;
    if (q->changed[key] && now - q->changed[key] < (on ? KEY_GAP_MS : KEY_HOLD_MS)) { return false; }
    memmove(q->events, q->events + 1, --q->count * sizeof(q->events[0]));
    q->changed[key] = now;
    q->down = on ? q->down | 1u << key : q->down & ~(1u << key);
    return true;
}
