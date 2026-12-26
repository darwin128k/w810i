/* Карта памяти выключенного телефона, открытая как папка. */
#ifndef CARD_H
#define CARD_H
#include "w810i/host.h"

typedef struct Card Card;
/* Подключает cards/VARIANT.img и показывает папку в Проводнике. NULL — не вышло. */
Card *card_open(const Host *h, const char *variant);
/* Дописывает всё на карту и отключает её; false — на карте есть открытые файлы. */
bool card_close(Card *card);
void card_free(Card *card); /* неотключённую карту отключает без ожидания */

/* Для проверок: адрес папки карты для этого компьютера. */
void card_folder(const Host *h, const char *variant, char *out, size_t size);
#endif
