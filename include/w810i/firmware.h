/* Телефоны: образ памяти собирается из файлов firmware/ и патчей .vkp.
 *
 * Телефон — это список патчей. Образ каждый раз собирается заново, поэтому патч
 * снимается без следа. Исходные файлы только читаются. Готовое лежит в рабочей папке:
 * firmware/ИМЯ и профиль input/fw-ИМЯ.json. */
#ifndef FIRMWARE_H
#define FIRMWARE_H
#include "w810i/host.h"

typedef struct Firmware {
    Host host;
    char error[512]; /* причина, если функция вернула false */
} Firmware;

/* patches — файлы на этом компьютере. */
bool firmware_new(Firmware *f, const char *name, const char *from, const char *const *patches, int count);
bool firmware_add(Firmware *f, const char *name, const char *const *patches, int count);
bool firmware_remove(Firmware *f, const char *name, const char *const *patches, int count);
bool firmware_check(Firmware *f, const char *patch); /* подходит ли к заводской прошивке */
/* dump — сохранённая память (64 МБ), путь внутри Linux; NULL — заводская. */
bool firmware_flash(Firmware *f, const char *name, const char *dump);
bool firmware_exists(Firmware *f, const char *name, bool *exists);
bool firmware_list(Firmware *f); /* печатает в stdout */
#endif
