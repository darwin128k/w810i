/* Надписи программы на языке, который выбран в телефоне. */
#ifndef MESSAGE_H
#define MESSAGE_H
#include <stdbool.h>

typedef enum Language { LANG_EN, LANG_DE, LANG_FR, LANG_TR, LANG_RU, LANG_COUNT } Language;

typedef enum Message {
    MSG_NONE, /* пустая строка */
    MSG_ACT_SAVE, MSG_ACT_FILES, MSG_ACT_PLAY, MSG_ACT_POWER, MSG_ACT_TOP, MSG_ACT_MINIMIZE, MSG_ACT_CLOSE,
    MSG_ACT_DISCARD,
    MSG_KEY_ACTIVITY, MSG_KEY_SELECT, MSG_KEY_POWER, MSG_KEY_CAMERA, MSG_KEY_VOLUME_UP, MSG_KEY_VOLUME_DOWN,
    MSG_KEY_SOFT_LEFT, MSG_KEY_BACK, MSG_KEY_SOFT_RIGHT, MSG_KEY_UP, MSG_KEY_DOWN, MSG_KEY_LEFT, MSG_KEY_RIGHT,
    MSG_FILES_CONNECTING, MSG_FILES_OPEN, MSG_FILES_FAILED, MSG_FILES_WRITING, MSG_FILES_LEAVING, MSG_FILES_BUSY,
    MSG_STARTING, MSG_SAVING, MSG_SAVED,
    MSG_SAVE_FAILED,
    MSG_STOPPED, /* отсюда и до конца — message_is_fatal */
    MSG_BAD_REPLY, MSG_EXITED, MSG_NO_PHONE, MSG_BAD_PROFILE, MSG_NO_FOLDER, MSG_NO_EMULATOR, MSG_NO_SOUND,
    MSG_NO_KEYPAD, MSG_NO_USB,
    MSG_COUNT
} Message;

/* Код языка из телефона («en»); для языка без перевода — английский. */
Language language_by_code(const char *code);
const char *message_text(Language language, Message message);
/* Телефон больше не работает: сохранять его память нельзя. */
bool message_is_fatal(Message message);
#endif
