/* Место, где живёт эмулятор: в Windows — WSL, в Linux — этот же компьютер. */
#ifndef HOST_H
#define HOST_H
#include "w810i/proc.h"

typedef struct Host {
    const char *work;   /* рабочая папка, путь внутри Linux */
    const char *distro; /* дистрибутив WSL; вне Windows не нужен */
} Host;

/* Рабочая папка по умолчанию: переменная W810_WORK или заданная при сборке.
 * Вызывается первой: даёт память библиотеке lh. */
Host host_default(void);
bool host_prepare(const Host *h); /* создаёт рабочую папку */
Proc *host_start(const Host *h, const char *log, const char *const *command);
/* Скрипт sh в рабочей папке, параметры $1 и $2, на входе input. Вывод (free) или NULL. */
char *host_shell(const Host *h, const char *script, const char *one, const char *two,
                 const void *input, size_t input_size, size_t *output_size);
/* Пишет файл целиком: прежний заменяется, только когда новый записан полностью. */
bool host_write(const Host *h, const char *path, const void *data, size_t size);
/* Файл этого компьютера целиком, с нулём на конце (free), или NULL. */
void *host_load(const char *path, size_t *size);
#endif
