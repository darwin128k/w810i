/* Дочерний процесс с блокирующими каналами stdin/stdout. */
#ifndef PROC_H
#define PROC_H
#include <stdbool.h>
#include <stddef.h>

typedef struct Proc Proc;
/* argv кончается NULL. dir — рабочая папка или NULL. log — файл для stderr или NULL. */
Proc *proc_start(const char *const *argv, const char *dir, const char *log);
bool proc_write(Proc *p, const void *data, size_t size);
void proc_close_input(Proc *p);
bool proc_read(Proc *p, void *data, size_t size); /* ровно size байт; false — канал закрыт */
char *proc_read_line(Proc *p);                    /* без перевода строки, освобождать free */
char *proc_read_all(Proc *p, size_t *size);       /* до закрытия, с нулём в конце, free */
bool proc_wait(Proc *p, int timeout_ms, int *code);
void proc_kill(Proc *p);
void proc_free(Proc *p); /* живой процесс завершает */
#endif
