/* Телефон: QEMU с моделью W810, управление по QMP, кадры и звук. */
#ifndef EMULATOR_H
#define EMULATOR_H
#include "w810i/keys.h"
#include <stddef.h>

/* Что прошивка оставляет в памяти, перезагружая телефон. Настоящая память это переживает,
 * эмулятор же запускается заново. Нули — телефон просто включили. */
typedef struct Restart {
    char record[57]; /* запись о причине, 28 байт шестнадцатеричными цифрами */
    bool files;      /* режим передачи файлов: телефон отдаёт диски по USB */
    bool unplugged;  /* кабель вынут; иначе телефон считает, что он вставлен */
} Restart;
extern const Restart restart_for_files; /* так перезагружается телефон, в котором выбрали передачу файлов */

typedef struct EmulatorConfig {
    const char *variant; /* имя из w810fw list */
    const char *work;    /* папка с qemu, input/ и firmware/ (для Windows — внутри WSL) */
    const char *distro;  /* дистрибутив WSL; вне Windows не нужен */
    const char *qemu;    /* имя программы в work */
    const char *log;     /* журнал QEMU */
    const char *bootrom; /* необязательный проверенный Boot ROM, путь внутри Linux/WSL */
    int shift;           /* команда процессора телефона длится 2^shift нс */
    int card_mb;         /* размер новой карты памяти; 0 — без карты */
    bool mute;
    Restart start;       /* чем кончилась прошлая работа телефона */
} EmulatorConfig;

typedef enum SaveState { SAVE_NONE, SAVE_BUSY, SAVE_DONE, SAVE_FAILED } SaveState;
typedef struct Status {
    Message text;     /* MSG_NONE — всё в порядке */
    char detail[256]; /* уточнение эмулятора или пустая строка */
} Status;
typedef struct Emulator Emulator;
Emulator *emulator_start(const EmulatorConfig *config);
void emulator_keys(Emulator *e, uint32_t down);
void emulator_save(Emulator *e);
SaveState emulator_save_state(Emulator *e); /* чем кончилось последнее сохранение */
/* true — картинка новее *serial; пиксели XRGB8888, SCREEN_W x SCREEN_H. */
bool emulator_frame(Emulator *e, uint32_t *pixels, unsigned *serial);
void emulator_status(Emulator *e, Status *status);
/* Код языка, выбранного в телефоне («en»); false — пока неизвестен. */
bool emulator_language(Emulator *e, char code[3]);
/* gaps — сколько раз звук прервался посреди мелодии */
void emulator_sound_stats(Emulator *e, unsigned *packets, unsigned *loud, unsigned *gaps);
bool emulator_alive(Emulator *e);
bool emulator_powered_off(Emulator *e); /* телефон выключили его же кнопкой */
bool emulator_restart(Emulator *e, Restart *next); /* прошивка просит перезагрузку; дальше она только ждёт */
int emulator_radio(Emulator *e); /* частота приёмника в кГц; 0 — радио выключено */
/* Станция из radio.txt не дальше 0,5 МГц от этой частоты, а если такой нет — сама частота. */
int emulator_station_near(const Emulator *e, int khz);
int emulator_usb_port(Emulator *e); /* порт, где Linux видит телефон; -1 — ещё не видит */
void emulator_unplug(Emulator *e);  /* вынимает кабель USB */
/* Дожидается начатого сохранения, выключает телефон и освобождает всё. */
void emulator_stop(Emulator *e);

/* Для проверок. */
/* card — файл карты или NULL */
char *emulator_live_profile(const char *json, int shift, const char *card, int card_mb, const Restart *start, const char *bootrom);
int emulator_read_stations(const char *text, int *khz, int limit);
bool emulator_decode_frame(const char *hex, uint32_t *pixels);
bool emulator_decode_language(const char *dump, char code[3]);
#endif
