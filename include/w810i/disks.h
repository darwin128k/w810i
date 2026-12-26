/* Память телефона и карта памяти: диски, которые телефон отдаёт компьютеру по USB. */
#ifndef DISKS_H
#define DISKS_H
#include "w810i/host.h"

typedef enum DisksState {
    DISKS_WAITING, /* телефон ещё готовит диски */
    DISKS_READY,   /* папки открыты */
    DISKS_FAILED,
    DISKS_CLOSING, /* дописываем файлы */
    DISKS_BUSY,    /* на дисках остались открытые файлы: попросить закрыть и повторить */
    DISKS_CLOSED   /* кабель можно отключать */
} DisksState;
typedef struct Disks Disks;
/* Ждёт диски на виртуальном порту USB, подключает их как папки и показывает в Проводнике.
 * card — в телефоне есть карта. Всё происходит в своём потоке. NULL — не запустилось. */
Disks *disks_open(const Host *h, const char *variant, int port, bool card);
DisksState disks_state(Disks *d);
void disks_close(Disks *d);
void disks_free(Disks *d); /* неотключённые диски отключает сама */

/* Для проверок: адрес папки с дисками для этого компьютера. */
void disks_folder(const Host *h, const char *variant, char *out, size_t size);
#endif
