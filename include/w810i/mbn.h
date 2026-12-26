/* Файлы прошивки: .mbn/.fbn (контейнер BABE v3/v4) и патчи .vkp. */
#ifndef MBN_H
#define MBN_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NOR_BASE 0x44000000u
#define NOR_SIZE 0x04000000u
#define NOR_BANK 0x02000000u

typedef struct Span { uint32_t address; size_t size; uint8_t *data; } Span;

/* Сплошные куски образа по возрастанию адресов; через границу банка не склеиваются.
 * Возвращает их число (spans_free) или 0, тогда why — причина. */
int mbn_load(const uint8_t *file, size_t size, Span **spans, const char **why);
void spans_free(Span *spans, int count);

/* Ставит патч на image. Старые байты сверяются; при ошибке image мог измениться частично. */
bool vkp_apply(Span *image, const char *text, size_t size, char *error, size_t error_size);
#endif
