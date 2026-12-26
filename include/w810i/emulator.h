/* Телефон: QEMU с моделью W810, управление по QMP, кадры и звук. */
#ifndef EMULATOR_H
#define EMULATOR_H
#include "w810i/keys.h"
#include <stddef.h>

typedef struct EmulatorConfig {
    const char *variant; /* имя из w810fw list */
    const char *work;    /* папка с qemu, input/ и firmware/ (для Windows — внутри WSL) */
    const char *distro;  /* дистрибутив WSL; вне Windows не нужен */
    const char *qemu;    /* имя программы в work */
    const char *log;     /* журнал QEMU */
    int shift;           /* команда процессора телефона длится 2^shift нс */
    int card_mb;         /* размер новой карты памяти; 0 — без карты */
    bool mute;
} EmulatorConfig;

typedef enum SaveState { SAVE_NONE, SAVE_BUSY, SAVE_DONE, SAVE_FAILED } SaveState;
typedef struct Emulator Emulator;
Emulator *emulator_start(const EmulatorConfig *config);
void emulator_keys(Emulator *e, uint32_t down);
void emulator_save(Emulator *e);
SaveState emulator_save_state(Emulator *e); /* чем кончилось последнее сохранение */
/* true — картинка новее *serial; пиксели XRGB8888, SCREEN_W x SCREEN_H. */
bool emulator_frame(Emulator *e, uint32_t *pixels, unsigned *serial);
/* Пустая строка — всё в порядке. */
void emulator_status(Emulator *e, char *text, size_t size);
/* gaps — сколько раз звук прервался посреди мелодии */
void emulator_sound_stats(Emulator *e, unsigned *packets, unsigned *loud, unsigned *gaps);
bool emulator_alive(Emulator *e);
bool emulator_powered_off(Emulator *e); /* телефон выключили его же кнопкой */
bool emulator_wants_files(Emulator *e); /* в телефоне выбрана передача файлов: он ждёт компьютер */
/* Дожидается начатого сохранения, выключает телефон и освобождает всё. */
void emulator_stop(Emulator *e);

/* Для проверок. */
/* card — файл карты или NULL */
char *emulator_live_profile(const char *json, int shift, const char *card, int card_mb);
bool emulator_decode_frame(const char *hex, uint32_t *pixels);
#endif
