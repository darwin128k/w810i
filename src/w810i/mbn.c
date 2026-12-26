#include "w810i/mbn.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int by_address(const void *a, const void *b)
{
    uint32_t x = ((const Span *)a)->address, y = ((const Span *)b)->address;
    return (x > y) - (x < y);
}
static int fault(const char **why, const char *text) { *why = text; return 0; }

int mbn_load(const uint8_t *file, size_t size, Span **spans, const char **why)
{
    *spans = NULL;
    if (size < 0x380 || memcmp(file, "\xba\xbe\x00", 3) || (file[3] != 3 && file[3] != 4)) {
        return fault(why, "это не BABE v3/v4");
    }
    uint32_t count = u32(file + 0x2e8);
    if (!count || count > 4096) { return fault(why, "неверное число записей"); }
    Span *record = calloc(count, sizeof(*record));
    size_t at = 0x380 + (size_t)count * (file[3] == 4 ? 20 : 1);
    const char *bad = NULL;
    for (uint32_t i = 0; i < count && !bad; i++) {
        if (at + 8 > size) { bad = "файл обрывается"; break; }
        uint32_t address = u32(file + at), n = u32(file + at + 4);
        at += 8;
        if (!n || n > 0x10000 || n > size - at || address < NOR_BASE || (uint64_t)address + n > (uint64_t)NOR_BASE + NOR_SIZE) {
            bad = "неверная запись";
            break;
        }
        record[i] = (Span){address, n, (uint8_t *)file + at};
        at += n;
    }
    if (!bad) { qsort(record, count, sizeof(*record), by_address); }
    for (uint32_t i = 1; i < count && !bad; i++) {
        if (record[i - 1].address + record[i - 1].size > record[i].address) { bad = "записи перекрываются"; }
    }
    if (bad) { free(record); return fault(why, bad); }
    /* Запись не длиннее 64 КБ, поэтому границу банка пересекает не больше одного раза. */
    Span *out = calloc((size_t)count * 2, sizeof(*out));
    int n = 0;
    for (uint32_t i = 0; i < count; i++) {
        Span r = record[i];
        while (r.size) {
            size_t room = NOR_BANK - (r.address - NOR_BASE) % NOR_BANK, part = r.size < room ? r.size : room;
            bool joins = n && out[n - 1].address + out[n - 1].size == r.address && (r.address - NOR_BASE) % NOR_BANK;
            if (!joins) { out[n++] = (Span){r.address, 0, malloc(room)}; }
            Span *last = &out[n - 1];
            if (!last->data) { abort(); }
            memcpy(last->data + last->size, r.data, part);
            last->size += part;
            r.address += (uint32_t)part; r.data += part; r.size -= part;
        }
    }
    free(record);
    *spans = out;
    return n;
}
void spans_free(Span *spans, int count)
{
    for (int i = 0; i < count; i++) { free(spans[i].data); }
    free(spans);
}

/* ---- .vkp: строки «адрес: старые новые», «+смещение» и примечания после ; ---- */
static size_t hex_run(const char *s, const char *end)
{
    size_t n = 0;
    while (s + n < end && isxdigit((unsigned char)s[n])) { n++; }
    return n;
}
static const char *skip(const char *s, const char *end)
{
    while (s < end && isspace((unsigned char)*s)) { s++; }
    return s;
}
static uint8_t byte_at(const char *s)
{
    char two[3] = {s[0], s[1], 0};
    return (uint8_t)strtoul(two, NULL, 16);
}
bool vkp_apply(Span *image, const char *text, size_t size, char *error, size_t error_size)
{
    const char *stop = text + size;
    long long base = 0;
    int line = 0, changes = 0;
    while (text < stop) {
        const char *end = memchr(text, '\n', stop - text), *next = end ? end + 1 : stop;
        if (!end) { end = stop; }
        const char *note = memchr(text, ';', end - text);
        if (note) { end = note; }
        const char *s = skip(text, end);
        while (end > s && isspace((unsigned char)end[-1])) { end--; }
        text = next;
        line++;
        if (s == end) { continue; }
        if (*s == '+' || *s == '-') {
            size_t n = hex_run(s + 1, end);
            if (n && n <= 8 && s + 1 + n == end) { base = strtoll(s, NULL, 16); continue; }
        }
        size_t digits = hex_run(s, end);
        const char *colon = skip(s + digits, end), *old = colon < end ? skip(colon + 1, end) : end;
        size_t n = hex_run(old, end);
        const char *fresh = skip(old + n, end);
        if (!digits || digits > 8 || colon == end || *colon != ':' || !n || n % 2 || fresh == old + n ||
            hex_run(fresh, end) != n || fresh + n != end) {
            snprintf(error, error_size, "строка %d не разобрана", line);
            return false;
        }
        long long address = strtoll(s, NULL, 16) + base, at = address - image->address;
        bool same = at >= 0 && (unsigned long long)at + n / 2 <= image->size;
        for (size_t i = 0; same && i < n / 2; i++) { same = image->data[at + i] == byte_at(old + 2 * i); }
        if (!same) {
            snprintf(error, error_size, "строка %d: по адресу %#llx другие байты. Патч для другой версии "
                                        "или спорит с уже поставленным", line, address);
            return false;
        }
        for (size_t i = 0; i < n / 2; i++) { image->data[at + i] = byte_at(fresh + 2 * i); }
        changes++;
    }
    if (!changes) { snprintf(error, error_size, "в патче нет изменений"); }
    return changes > 0;
}
