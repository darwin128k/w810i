#include "w810i/keyboard.h"
#include <stddef.h>

/* Код клавиши в системе: в X11 и macOS он значит место клавиши, в Windows — её основной
 * смысл, который у цифр и латинских букв от русской раскладки не зависит. */
static const struct { unsigned short code; signed char key; } codes[] = {
#if defined(_WIN32) /* VK_*; без NumLock цифровой блок сам становится стрелками */
    {'1', KEY_1}, {'2', KEY_2}, {'3', KEY_3}, {'4', KEY_4}, {'5', KEY_5},
    {'6', KEY_6}, {'7', KEY_7}, {'8', KEY_8}, {'9', KEY_9}, {'0', KEY_0},
    {0x61, KEY_1}, {0x62, KEY_2}, {0x63, KEY_3}, {0x64, KEY_4}, {0x65, KEY_5},
    {0x66, KEY_6}, {0x67, KEY_7}, {0x68, KEY_8}, {0x69, KEY_9}, {0x60, KEY_0},
    {0x6a, KEY_STAR}, {0x6b, KEY_VOLUME_UP}, {0x6d, KEY_VOLUME_DOWN}, {0xbb, KEY_VOLUME_UP}, {0xbd, KEY_VOLUME_DOWN},
    {'W', KEY_WALKMAN}, {'A', KEY_ACTIVITY}, {'P', KEY_PLAY_PAUSE}, {0x70, KEY_SOFT_LEFT}, {0x71, KEY_SOFT_RIGHT},
#elif defined(__APPLE__) /* kVK_* */
    {18, KEY_1}, {19, KEY_2}, {20, KEY_3}, {21, KEY_4}, {23, KEY_5},
    {22, KEY_6}, {26, KEY_7}, {28, KEY_8}, {25, KEY_9}, {29, KEY_0},
    {83, KEY_1}, {84, KEY_2}, {85, KEY_3}, {86, KEY_4}, {87, KEY_5},
    {88, KEY_6}, {89, KEY_7}, {91, KEY_8}, {92, KEY_9}, {82, KEY_0}, {76, KEY_SELECT},
    {67, KEY_STAR}, {69, KEY_VOLUME_UP}, {78, KEY_VOLUME_DOWN}, {24, KEY_VOLUME_UP}, {27, KEY_VOLUME_DOWN},
    {13, KEY_WALKMAN}, {0, KEY_ACTIVITY}, {35, KEY_PLAY_PAUSE}, {122, KEY_SOFT_LEFT}, {120, KEY_SOFT_RIGHT},
#else /* X11: коды evdev + 8 */
    {10, KEY_1}, {11, KEY_2}, {12, KEY_3}, {13, KEY_4}, {14, KEY_5},
    {15, KEY_6}, {16, KEY_7}, {17, KEY_8}, {18, KEY_9}, {19, KEY_0},
    {87, KEY_1}, {88, KEY_2}, {89, KEY_3}, {83, KEY_4}, {84, KEY_5},
    {85, KEY_6}, {79, KEY_7}, {80, KEY_8}, {81, KEY_9}, {90, KEY_0}, {104, KEY_SELECT},
    {63, KEY_STAR}, {86, KEY_VOLUME_UP}, {82, KEY_VOLUME_DOWN}, {21, KEY_VOLUME_UP}, {20, KEY_VOLUME_DOWN},
    {25, KEY_WALKMAN}, {38, KEY_ACTIVITY}, {33, KEY_PLAY_PAUSE}, {67, KEY_SOFT_LEFT}, {68, KEY_SOFT_RIGHT},
#endif
};

Key key_from_keyboard(const lh_input_event_t *e)
{
    unsigned code = lh_input_event_get_scancode(e);
    for (size_t i = 0; i < sizeof(codes) / sizeof(*codes); i++) {
        if (codes[i].code != code) { continue; }
        if (i < 10 && lh_input_event_get_mods(e) & LH_INPUT_MODS_SHIFT) { /* верхний ряд: * и # */
            if (codes[i].key == KEY_8) { return KEY_STAR; }
            if (codes[i].key == KEY_3) { return KEY_HASH; }
        }
        return (Key)codes[i].key;
    }
    switch (lh_input_event_get_key(e)) {
    case lh_key_up: return KEY_UP;
    case lh_key_down: return KEY_DOWN;
    case lh_key_left: return KEY_LEFT;
    case lh_key_right: return KEY_RIGHT;
    case lh_key_enter: return KEY_SELECT;
    case lh_key_escape: return KEY_BACK;
    case lh_key_backspace: return KEY_CLEAR;
    case lh_key_end: return KEY_POWER;
    default: return KEY_NONE;
    }
}
