#include "w810i/emulator.h"
#include "w810i/firmware.h"
#include "w810i/host.h"
#include <cjson/cJSON.h>
#include <lh/core/atomic/uint.h>
#include <lh/os/audio.h>
#include <lh/os/condition.h>
#include <lh/os/mutex.h>
#include <lh/os/thread.h>
#include <lh/os/tick.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PACKET_BYTES (960 * 4) /* 20 мс, 48 кГц, стерео, s16 */
#define SOUND_START 4          /* пакетов в запасе перед началом */
#define SOUND_LIMIT 15         /* дальше лучше пропустить, чем копить задержку */

struct Emulator {
    EmulatorConfig config;
    Host host;
    char keypad[256];
    char error[256];
    Proc *qemu, *sound;
    lh_os_thread_t worker, listener;
    bool working, listening;
    lh_os_audio_t speaker;
    lh_atomic_uint_t packets, loud, gaps;

    lh_os_mutex_t lock; /* всё ниже */
    lh_os_condition_t wake;
    uint32_t keys[64];
    unsigned key_count;
    bool save, quit, alive;
    SaveState saving;
    char status[256];
    uint32_t pixels[SCREEN_W * SCREEN_H];
    unsigned serial;
};

static void set_status(Emulator *e, const char *text)
{
    lh_os_mutex_lock(&e->lock);
    snprintf(e->status, sizeof(e->status), "%.*s", (int)sizeof(e->status) - 1, text);
    lh_os_mutex_unlock(&e->lock);
}
static char *shell(Emulator *e, const char *script, const char *one, const char *two, const char *input)
{
    return host_shell(&e->host, script, one, two, input, input ? strlen(input) : 0, NULL);
}
static bool fail(Emulator *e, const char *text)
{
    if (!e->error[0]) { snprintf(e->error, sizeof(e->error), "%s", text); }
    return false;
}

/* ---- профиль ---- */
char *emulator_live_profile(const char *json, int shift, const char *card, int card_mb)
{
    cJSON *prof = cJSON_Parse(json);
    cJSON *timebase = cJSON_GetObjectItemCaseSensitive(prof, "timebase");
    if (!cJSON_IsObject(timebase)) { cJSON_Delete(prof); return NULL; }
    static const char *const off[] = {"record_diagnostics", "research_guards"}; /* в разы быстрее */
    for (int i = 0; i < 2; i++) {
        cJSON_DeleteItemFromObjectCaseSensitive(prof, off[i]);
        cJSON_AddFalseToObject(prof, off[i]);
    }
    cJSON_DeleteItemFromObjectCaseSensitive(prof, "instruction_limit"); /* предел для опытов */
    cJSON_DeleteItemFromObjectCaseSensitive(timebase, "icount_shift");
    cJSON_AddNumberToObject(timebase, "icount_shift", shift);
    /* Условные задержки «две команды» идут вместе с процессором. */
    for (cJSON *part = prof->child; part; part = part->next) {
        cJSON *latency = cJSON_IsObject(part) ? cJSON_GetObjectItemCaseSensitive(part, "latency_ns") : NULL;
        if (cJSON_IsNumber(latency) && latency->valuedouble == 128) { cJSON_SetNumberValue(latency, (2 << shift)); }
    }
    cJSON_DeleteItemFromObjectCaseSensitive(prof, "memorystick_slot");
    cJSON *slot = cJSON_AddObjectToObject(prof, "memorystick_slot");
    cJSON_AddStringToObject(slot, "profile", card ? "pro-card" : "gpio42-empty-slot");
    if (card) {
        cJSON_AddStringToObject(slot, "image", card);
        cJSON_AddNumberToObject(slot, "size_mb", card_mb);
    }
    char *text = cJSON_PrintUnformatted(prof);
    cJSON_Delete(prof);
    return text;
}

/* ---- QMP ---- */
/* Пары имя-строка после команды, конец — NULL. Возвращает поле return (cJSON_Delete) или NULL. */
static cJSON *qmp(Emulator *e, const char *command, ...)
{
    cJSON *request = cJSON_CreateObject(), *arguments = cJSON_CreateObject();
    cJSON_AddStringToObject(request, "execute", command);
    cJSON_AddItemToObject(request, "arguments", arguments);
    cJSON_AddStringToObject(request, "id", command);
    va_list args;
    va_start(args, command);
    for (const char *name; (name = va_arg(args, const char *));) {
        cJSON_AddStringToObject(arguments, name, va_arg(args, const char *));
    }
    va_end(args);
    char *text = cJSON_PrintUnformatted(request);
    cJSON_Delete(request);
    bool sent = proc_write(e->qemu, text, strlen(text)) && proc_write(e->qemu, "\n", 1);
    cJSON_free(text);
    while (sent) {
        char *line = proc_read_line(e->qemu);
        if (!line) { break; }
        cJSON *reply = cJSON_Parse(line);
        free(line);
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply, "id"));
        if (!id || strcmp(id, command)) { cJSON_Delete(reply); continue; } /* приветствие и события */
        cJSON *result = cJSON_DetachItemFromObjectCaseSensitive(reply, "return");
        if (!result) {
            const char *why = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
                cJSON_GetObjectItemCaseSensitive(reply, "error"), "desc"));
            fail(e, why ? why : "эмулятор вернул непонятный ответ");
        }
        cJSON_Delete(reply);
        return result;
    }
    fail(e, "эмулятор завершился, подробности в журнале");
    return NULL;
}
static bool qmp_ok(Emulator *e, cJSON *result)
{
    (void)e;
    cJSON_Delete(result);
    return result != NULL;
}
/* Свойство модели, внутри которого строка с JSON. */
static cJSON *property(Emulator *e, const char *path, const char *name)
{
    cJSON *result = qmp(e, "qom-get", "path", path, "property", name, NULL);
    cJSON *inner = cJSON_Parse(cJSON_GetStringValue(result));
    if (result && !inner) { fail(e, "эмулятор вернул непонятный ответ"); }
    cJSON_Delete(result);
    return inner;
}
static bool find_keypad(Emulator *e, const char *path, int depth)
{
    cJSON *list = qmp(e, "qom-list", "path", path, NULL), *x;
    bool found = false;
    cJSON_ArrayForEach(x, list) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(x, "name"));
        if (name && !strcmp(name, "pressed")) {
            snprintf(e->keypad, sizeof(e->keypad), "%s", path);
            found = true;
            break;
        }
    }
    if (!found && depth < 6) {
        cJSON_ArrayForEach(x, list) {
            const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(x, "name"));
            const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(x, "type"));
            char child[256];
            if (!name || !type || strncmp(type, "child<", 6)) { continue; }
            if (snprintf(child, sizeof(child), "%s/%s", path, name) >= (int)sizeof(child)) { continue; }
            if (find_keypad(e, child, depth + 1)) { found = true; break; }
        }
    }
    cJSON_Delete(list);
    return found;
}

/* ---- кадры, кнопки, сохранение ---- */
static int digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}
bool emulator_decode_frame(const char *hex, uint32_t *pixels)
{
    if (!hex || strlen(hex) != SCREEN_W * SCREEN_H * 4) { return false; }
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        int a = digit(hex[i * 4]), b = digit(hex[i * 4 + 1]), c = digit(hex[i * 4 + 2]), d = digit(hex[i * 4 + 3]);
        if ((a | b | c | d) < 0) { return false; }
        uint32_t v = a << 12 | b << 8 | c << 4 | d;
        pixels[i] = 0xff000000u | (v >> 11) * 255 / 31 << 16 | (v >> 5 & 63) * 255 / 63 << 8 | (v & 31) * 255 / 31;
    }
    return true;
}
static bool take_frame(Emulator *e, uint32_t *next, bool *moved)
{
    cJSON *display = property(e, "/machine", "display");
    if (!display) { return false; }
    const char *hex = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(display, "pixels_hex"));
    if (emulator_decode_frame(hex, next) && memcmp(next, e->pixels, sizeof(e->pixels))) {
        lh_os_mutex_lock(&e->lock);
        memcpy(e->pixels, next, sizeof(e->pixels));
        e->serial++;
        lh_os_mutex_unlock(&e->lock);
        *moved = true;
    }
    cJSON_Delete(display);
    return true;
}
static bool send_keys(Emulator *e, uint32_t down)
{
    char list[512] = "[";
    int at = 1;
    for (int i = 0; i < KEY_COUNT; i++) {
        if (!(down >> i & 1)) { continue; }
        at += snprintf(list + at, sizeof(list) - at, "%s\"%s\"", at > 1 ? "," : "", key_info[i].name);
    }
    snprintf(list + at, sizeof(list) - at, "]");
    return qmp_ok(e, qmp(e, "qom-set", "path", e->keypad, "property", "pressed", "value", list, NULL));
}
static bool save_flash(Emulator *e)
{
    char out[512];
    snprintf(out, sizeof(out), "%s/saves/%s.new", e->config.work, e->config.variant);
    char *made = shell(e, "mkdir -p \"$1\"", out, NULL, NULL);
    if (!made) { return false; }
    free(made);
    if (!qmp_ok(e, qmp(e, "stop", NULL))) { return false; }
    bool written = qmp_ok(e, qmp(e, "qom-set", "path", "/machine", "property", "flash-byte-export", "value", out, NULL));
    if (!qmp_ok(e, qmp(e, "cont", NULL)) || !written) { return false; }
    /* Ничего не изменилось — не пишем; прошлое сохранение остаётся в ИМЯ.old.bin. */
    char *moved = shell(e, "set -e; new=\"saves/$1.new/nor.bin\"; "
                           "if cmp -s \"$new\" \"firmware/$1/nor.bin\"; then rm \"$new\"; echo same; else "
                           "if [ -e \"saves/$1.bin\" ]; then mv \"saves/$1.bin\" \"saves/$1.old.bin\"; fi; "
                           "mv \"$new\" \"saves/$1.bin\"; fi; rmdir \"saves/$1.new\"", e->config.variant, NULL, NULL);
    if (!moved) { return false; }
    bool same = moved[0] == 's';
    free(moved);
    if (same) { return true; }
    Firmware fw = {.host = e->host};
    snprintf(out, sizeof(out), "%s/saves/%s.bin", e->config.work, e->config.variant);
    if (firmware_flash(&fw, e->config.variant, out)) { return true; }
    fprintf(stderr, "%s\n", fw.error);
    return false;
}

/* ---- звук: длина заголовка (u32 BE), JSON, отсчёты ---- */
static lh_void listen_sound(void *opaque)
{
    Emulator *e = opaque;
    uint8_t size[4], *pcm = NULL, *wait = malloc(PACKET_BYTES * SOUND_START);
    int waiting = 0;
    bool playing = false;
    /* Читать надо всегда, даже без колонок: иначе канал встанет. */
    while (proc_read(e->sound, size, 4)) {
        uint32_t n = (uint32_t)size[0] << 24 | size[1] << 16 | size[2] << 8 | size[3];
        char header[4097];
        if (!n || n >= sizeof(header) || !proc_read(e->sound, header, n)) { break; }
        header[n] = 0;
        cJSON *h = cJSON_Parse(header);
        cJSON *count = cJSON_GetObjectItemCaseSensitive(h, "frame_count");
        bool last = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(h, "eos"));
        int bytes = cJSON_IsNumber(count) && count->valueint >= 0 && count->valueint <= 960 ? count->valueint * 4 : -1;
        cJSON_Delete(h);
        pcm = realloc(pcm, PACKET_BYTES);
        if (bytes < 0 || !proc_read(e->sound, pcm, bytes)) { break; }
        lh_atomic_uint_fetch_add_relaxed(&e->packets, 1);
        for (int i = 0; i < bytes; i++) { if (pcm[i]) { lh_atomic_uint_fetch_add_relaxed(&e->loud, 1); break; } }
        if (!lh_os_audio_is_open(&e->speaker)) { continue; }
        int queued = (int)lh_os_audio_get_queued(&e->speaker);
        if (queued >= PACKET_BYTES * SOUND_LIMIT) { continue; }
        if (!queued && playing) { lh_atomic_uint_fetch_add_relaxed(&e->gaps, 1); }
        playing = queued > 0 && !last;
        if (queued > 0) {
            lh_os_audio_write(&e->speaker, pcm, bytes);
            continue;
        }
        memcpy(wait + waiting, pcm, bytes);
        waiting += bytes;
        if (last || waiting > PACKET_BYTES * (SOUND_START - 1)) {
            lh_os_audio_write(&e->speaker, wait, waiting);
            playing = !last;
            waiting = 0;
        }
    }
    free(pcm); free(wait);
}

/* ---- рабочий поток ---- */
static bool boot(Emulator *e)
{
    const EmulatorConfig *c = &e->config;
    char *stored = shell(e, "cat \"input/fw-$1.json\"", c->variant, NULL, NULL);
    if (!stored) { return fail(e, "нет такого варианта прошивки или недоступна папка эмулятора"); }
    char card[400];
    snprintf(card, sizeof(card), "%s/cards/%s.img", c->work, c->variant);
    char *live = emulator_live_profile(stored, c->shift, c->card_mb ? card : NULL, c->card_mb);
    free(stored);
    if (!live) { return fail(e, "профиль прошивки повреждён"); }
    char *ready = shell(e, "set -e; mkdir -p cards \"live-$1\"; cd \"live-$1\"; rm -f sound.in sound.out; "
                           "mkfifo sound.in sound.out; cat > \"../input/live-$1.json\"", c->variant, NULL, live);
    cJSON_free(live);
    if (!ready) { return fail(e, "не удалось подготовить папку запуска"); }
    free(ready);

    char program[300], machine[400], icount[32], uart[4][300], pipe[300];
    snprintf(program, sizeof(program), "%s/%s", c->work, c->qemu);
    snprintf(machine, sizeof(machine), "db2010,state=%s/input/live-%s.json,research-guards=off", c->work, c->variant);
    snprintf(icount, sizeof(icount), "shift=%d,align=on", c->shift);
    for (int i = 0; i < 4; i++) {
        snprintf(uart[i], sizeof(uart[i]), "file,id=uart%d,path=live-%s/uart%d.bin", i, c->variant, i);
    }
    snprintf(pipe, sizeof(pipe), "pipe,id=audio,path=live-%s/sound", c->variant);
    const char *command[] = {
        /* QEMU печатает предупреждения в stdout и рвал бы ими ответы QMP: отдаём их в журнал. */
        "sh", "-c", "exec \"$@\" 3>&1 1>&2", "sh", "env", "W810_ROM_PERMISSIVE=1", "W810_MMIO_LATCH=1",
        "W810_EDSP=1", "W810_KG3_MODE=engine", program, "-machine", machine, "-accel", "tcg,thread=single",
        "-icount", icount, "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "none",
        "-chardev", uart[0], "-chardev", uart[1], "-chardev", uart[2], "-chardev", uart[3], "-chardev", pipe,
        "-chardev", "file,id=qmp,path=/dev/fd/3,input-path=/dev/fd/0", "-mon", "chardev=qmp,mode=control", NULL};
    if (!(e->qemu = host_start(&e->host, c->log, command))) { return fail(e, "не удалось запустить эмулятор"); }
    char out[300];
    snprintf(out, sizeof(out), "live-%s/sound.out", c->variant);
    const char *cat[] = {"cat", out, NULL};
    e->sound = host_start(&e->host, NULL, cat);
    e->listening = e->sound && lh_os_thread_start(&e->listener, listen_sound, e, -1, 0);
    if (!e->listening) {
        return fail(e, "не удалось открыть канал звука");
    }
    if (!qmp_ok(e, qmp(e, "qmp_capabilities", NULL))) { return false; }
    return find_keypad(e, "/machine", 0) || fail(e, "в модели нет клавиатуры");
}
static bool check_running(Emulator *e, bool *stopped)
{
    cJSON *state = qmp(e, "query-status", NULL);
    if (!state) { return false; }
    bool running = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(state, "running"));
    cJSON_Delete(state);
    if (running || *stopped) { return true; }
    *stopped = true;
    cJSON *summary = property(e, "/machine", "summary");
    if (!summary) { return false; }
    const char *why = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(summary, "stop"), "reason"));
    char text[256];
    snprintf(text, sizeof(text), "ОСТАНОВ: %s", why ? why : "причина неизвестна");
    set_status(e, text);
    cJSON_Delete(summary);
    return true;
}
static lh_void work(void *opaque)
{
    Emulator *e = opaque;
    uint32_t *next = malloc(sizeof(e->pixels));
    uint64_t moved = 0, checked = 0;
    bool ok = boot(e), stopped = false;
    if (ok) { set_status(e, ""); }
    while (ok) {
        lh_os_mutex_lock(&e->lock);
        if (!e->key_count && !e->save && !e->quit) { /* пока картинка меняется, опрашиваем чаще */
            lh_os_condition_wait_for(&e->wake, &e->lock, lh_os_tick_ms64() - moved < 1000 ? 5 : 30);
        }
        bool quit = e->quit && !e->save, save = !e->key_count && e->save, press = e->key_count > 0;
        uint32_t down = e->keys[0];
        if (press) { memmove(e->keys, e->keys + 1, --e->key_count * sizeof(e->keys[0])); }
        if (save) { e->save = false; }
        lh_os_mutex_unlock(&e->lock);
        if (quit) { break; }
        if (press) { ok = send_keys(e, down); }
        if (ok && save) {
            set_status(e, "сохраняю флеш…");
            bool saved = save_flash(e);
            set_status(e, saved ? "флеш сохранён" : "флеш НЕ сохранён");
            lh_os_mutex_lock(&e->lock);
            if (!e->save) { e->saving = saved ? SAVE_DONE : SAVE_FAILED; }
            lh_os_mutex_unlock(&e->lock);
            ok = !e->error[0];
        }
        bool changed = false;
        ok = ok && take_frame(e, next, &changed);
        uint64_t now = lh_os_tick_ms64();
        if (changed) { moved = now; }
        if (ok && now - checked >= 500) {
            checked = now;
            ok = check_running(e, &stopped);
        }
    }
    if (ok) {
        qmp_ok(e, qmp(e, "quit", NULL));
    } else {
        char text[sizeof(e->status) + 32];
        snprintf(text, sizeof(text), "ошибка: %s", e->error);
        set_status(e, text);
    }
    lh_os_mutex_lock(&e->lock);
    e->alive = false;
    if (e->saving == SAVE_BUSY) { e->saving = SAVE_FAILED; }
    lh_os_mutex_unlock(&e->lock);
    free(next);
}

/* ---- снаружи ---- */
Emulator *emulator_start(const EmulatorConfig *config)
{
    Emulator *e = calloc(1, sizeof(*e));
    e->config = *config;
    e->host = (Host){.work = config->work, .distro = config->distro};
    e->alive = true;
    lh_os_mutex_init(&e->lock);
    lh_os_condition_init(&e->wake);
    lh_os_thread_init(&e->worker);
    lh_os_thread_init(&e->listener);
    lh_os_audio_init(&e->speaker);
    bool ready = lh_os_mutex_open(&e->lock) && lh_os_condition_open(&e->wake);
    snprintf(e->status, sizeof(e->status), "включается…");
    if (!config->mute) { lh_os_audio_open(&e->speaker, 48000, 2); } /* без звука телефон тоже работает */
    e->working = ready && lh_os_thread_start(&e->worker, work, e, -1, 0);
    if (!e->working) { e->alive = false; }
    return e;
}
void emulator_keys(Emulator *e, uint32_t down)
{
    lh_os_mutex_lock(&e->lock);
    if (e->key_count == sizeof(e->keys) / sizeof(*e->keys)) { e->key_count--; } /* последнее состояние важнее */
    e->keys[e->key_count++] = down;
    lh_os_condition_signal(&e->wake);
    lh_os_mutex_unlock(&e->lock);
}
void emulator_save(Emulator *e)
{
    lh_os_mutex_lock(&e->lock);
    e->save = e->alive;
    e->saving = e->alive ? SAVE_BUSY : SAVE_FAILED;
    lh_os_condition_signal(&e->wake);
    lh_os_mutex_unlock(&e->lock);
}
SaveState emulator_save_state(Emulator *e)
{
    lh_os_mutex_lock(&e->lock);
    SaveState state = e->saving;
    lh_os_mutex_unlock(&e->lock);
    return state;
}
bool emulator_frame(Emulator *e, uint32_t *pixels, unsigned *serial)
{
    lh_os_mutex_lock(&e->lock);
    bool fresh = e->serial != *serial;
    if (fresh) {
        memcpy(pixels, e->pixels, sizeof(e->pixels));
        *serial = e->serial;
    }
    lh_os_mutex_unlock(&e->lock);
    return fresh;
}
void emulator_status(Emulator *e, char *text, size_t size)
{
    lh_os_mutex_lock(&e->lock);
    snprintf(text, size, "%s", e->status);
    lh_os_mutex_unlock(&e->lock);
}
void emulator_sound_stats(Emulator *e, unsigned *packets, unsigned *loud, unsigned *gaps)
{
    *packets = lh_atomic_uint_get_relaxed(&e->packets);
    *loud = lh_atomic_uint_get_relaxed(&e->loud);
    *gaps = lh_atomic_uint_get_relaxed(&e->gaps);
}
bool emulator_alive(Emulator *e)
{
    lh_os_mutex_lock(&e->lock);
    bool alive = e->alive;
    lh_os_mutex_unlock(&e->lock);
    return alive;
}
void emulator_stop(Emulator *e)
{
    if (!e) { return; }
    lh_os_mutex_lock(&e->lock);
    e->quit = true;
    lh_os_condition_signal(&e->wake);
    lh_os_mutex_unlock(&e->lock);
    if (e->working) { lh_os_thread_join(&e->worker); }
    if (e->qemu) { proc_wait(e->qemu, 5000, NULL); }
    if (e->sound) { proc_kill(e->sound); } /* после этого чтение звука кончится */
    if (e->listening) { lh_os_thread_join(&e->listener); }
    proc_free(e->qemu);
    proc_free(e->sound);
    lh_os_audio_close(&e->speaker);
    lh_os_condition_close(&e->wake);
    lh_os_mutex_close(&e->lock);
    free(e);
}
