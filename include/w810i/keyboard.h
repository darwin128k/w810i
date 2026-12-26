/* Клавиши компьютера, которые нажимают кнопки телефона. */
#ifndef KEYBOARD_H
#define KEYBOARD_H
#include "w810i/keys.h"
#include <lh/core/input/event.h>
Key key_from_keyboard(const lh_input_event_t *event);
#endif
