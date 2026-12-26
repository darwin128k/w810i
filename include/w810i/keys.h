/* Кнопки W810: где они на фото и в каком порядке уходят в телефон. */
#ifndef KEYS_H
#define KEYS_H
#include "w810i/message.h"
#include <stdbool.h>
#include <stdint.h>

/* Координаты — в пикселях исходного фото. */
#define CROP_X 205
#define CROP_Y 160
#define CROP_W 1215
#define CROP_H 2495
#define LCD_X 405
#define LCD_Y 386
#define LCD_W 790
#define LCD_H 987
#define RING_X 801
#define RING_Y 1632
#define RING_R 176
#define SCREEN_W 176
#define SCREEN_H 220

typedef enum Key {
    KEY_WALKMAN, KEY_ACTIVITY, KEY_SELECT, KEY_POWER, KEY_CAMERA, KEY_VOLUME_UP, KEY_VOLUME_DOWN,
    KEY_SOFT_LEFT, KEY_BACK, KEY_SOFT_RIGHT, KEY_CLEAR,
    KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_STAR, KEY_0, KEY_HASH,
    KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_PLAY_PAUSE, KEY_COUNT, KEY_NONE = -1
} Key;

typedef struct KeyInfo {
    const char *name;  /* имя в модели */
    const char *label; /* подпись, одинаковая на всех языках, или NULL */
    Message text;      /* подпись, если label — NULL */
    bool oval;
    int x0, y0, x1, y1; /* x1 = 0: кнопки нет на фото */
} KeyInfo;
extern const KeyInfo key_info[KEY_COUNT];

Key key_at(float x, float y);
Key key_by_name(const char *name);
void key_center(Key key, float *x, float *y);

/* Прошивка может не заметить слишком короткий щелчок и слить два подряд. */
#define KEY_HOLD_MS 120
#define KEY_GAP_MS 80
typedef struct KeyQueue {
    struct { Key key; bool on; } events[64];
    unsigned count;
    uint32_t down; /* бит на кнопку */
    uint64_t changed[KEY_COUNT];
} KeyQueue;
void keys_press(KeyQueue *q, Key key);
void keys_release(KeyQueue *q, Key key);
void keys_release_all(KeyQueue *q);
/* Применяет одно созревшее событие; true — q->down изменился. */
bool keys_step(KeyQueue *q, uint64_t now_ms);
#endif
