#include "w810i/emulator.h"
#include "w810i/proc.h"
#include <SDL3/SDL.h>
#include <cJSON.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define PACKET_BYTES (960 * 4) /* 20 мс, 48 кГц, стерео, s16 */
#define SOUND_START 4          /* пакетов в запасе перед началом */
#define SOUND_LIMIT 15         /* дальше лучше пропустить, чем копить задержку */

struct Emulator {
    EmulatorConfig config;
    char keypad[256];
    char error[256];
    Proc *qemu, *sound;
    SDL_Thread *worker, *listener;
    SDL_AudioStream *speaker;
    SDL_AtomicInt packets, loud, gaps;

    SDL_Mutex *lock; /* всё ниже */
    SDL_Condition *wake;
    uint32_t keys[64];
    unsigned key_count;
    bool save, quit, alive;
    char status[256];
    uint32_t pixels[SCREEN_W * SCREEN_H];
    unsigned serial;
};

static void set_status(Emulator *e, const char *text)
{
    SDL_LockMutex(e->lock);
    SDL_strlcpy(e->status, text, sizeof(e->status));
    SDL_UnlockMutex(e->lock);
}
static bool fail(Emulator *e, const char *text)
{
    if (!e->error[0]) { SDL_strlcpy(e->error, text, sizeof(e->error)); }
    return false;
}

/* ---- запуск команд там, где живёт эмулятор ---- */
static Proc *start(Emulator *e, const char *log, const char *const *command)
{
    const char *argv[80];
    int n = 0;
#ifdef _WIN32
    const char *wsl[] = {"wsl.exe", "-d", e->config.distro, "-u", "root", "--cd", e->config.work, "--exec"};
    for (size_t i = 0; i < SDL_arraysize(wsl); i++) { argv[n++] = wsl[i]; }
    const char *dir = NULL;
#else
    const char *dir = e->config.work;
#endif
    for (int i = 0; command[i] && n < 79; i++) { argv[n++] = command[i]; }
    argv[n] = NULL;
    return proc_start(argv, dir, log);
}
/* Скрипт sh, параметры $1 и $2. Возвращает вывод (free) или NULL. */
static char *shell(Emulator *e, const char *script, const char *one, const char *two, const char *input)
{
    const char *command[] = {"sh", "-c", script, "sh", one, two ? two : "", NULL};
    Proc *p = start(e, NULL, command);
    if (!p) { return NULL; }
    if (input) { proc_write(p, input, strlen(input)); }
    proc_close_input(p);
    char *text = proc_read_all(p, NULL);
    int code = 1;
    proc_wait(p, -1, &code);
    proc_free(p);
    if (code) { free(text); return NULL; }
    return text;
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
            SDL_strlcpy(e->keypad, path, sizeof(e->keypad));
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
            SDL_snprintf(child, sizeof(child), "%s/%s", path, name);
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
        SDL_LockMutex(e->lock);
        memcpy(e->pixels, next, sizeof(e->pixels));
        e->serial++;
        SDL_UnlockMutex(e->lock);
        *moved = true;
    }
    cJSON_Delete(display);
    return true;
}
static bool send_keys(Emulator *e, uint32_t down)
{
    char list[512] = "[";
    for (int i = 0; i < KEY_COUNT; i++) {
        if (!(down >> i & 1)) { continue; }
        if (list[1]) { SDL_strlcat(list, ",", sizeof(list)); }
        SDL_strlcat(list, "\"", sizeof(list));
        SDL_strlcat(list, key_info[i].name, sizeof(list));
        SDL_strlcat(list, "\"", sizeof(list));
    }
    SDL_strlcat(list, "]", sizeof(list));
    return qmp_ok(e, qmp(e, "qom-set", "path", e->keypad, "property", "pressed", "value", list, NULL));
}
static bool save_flash(Emulator *e)
{
    char out[512];
    SDL_snprintf(out, sizeof(out), "%s/saves/%s.new", e->config.work, e->config.variant);
    char *made = shell(e, "mkdir -p \"$1\"", out, NULL, NULL);
    if (!made) { return false; }
    free(made);
    if (!qmp_ok(e, qmp(e, "stop", NULL))) { return false; }
    bool written = qmp_ok(e, qmp(e, "qom-set", "path", "/machine", "property", "flash-byte-export", "value", out, NULL));
    if (!qmp_ok(e, qmp(e, "cont", NULL)) || !written) { return false; }
    const char *tool = SDL_getenv("W810_FIRMWARE_PY");
    /* firmware.py пока на Python: перенос на C — следующий шаг. */
    char *done = shell(e,
        "set -e; tool=$2; case $tool in [A-Za-z]:*) tool=$(wslpath -a \"$tool\");; esac; "
        "mv \"saves/$1.new/nor.bin\" \"saves/$1.bin\"; rmdir \"saves/$1.new\"; "
        "W810_WORK=\"$PWD\" python3 \"$tool\" flash \"$1\" \"$PWD/saves/$1.bin\"",
        e->config.variant, tool ? tool : FIRMWARE_PY, NULL);
    free(done);
    return done != NULL;
}

/* ---- звук: длина заголовка (u32 BE), JSON, отсчёты ---- */
static int SDLCALL listen_sound(void *opaque)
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
        SDL_AddAtomicInt(&e->packets, 1);
        for (int i = 0; i < bytes; i++) { if (pcm[i]) { SDL_AddAtomicInt(&e->loud, 1); break; } }
        if (!e->speaker) { continue; }
        int queued = SDL_GetAudioStreamQueued(e->speaker);
        if (queued >= PACKET_BYTES * SOUND_LIMIT) { continue; }
        if (!queued && playing) { SDL_AddAtomicInt(&e->gaps, 1); }
        playing = queued > 0 && !last;
        if (queued > 0) {
            SDL_PutAudioStreamData(e->speaker, pcm, bytes);
            continue;
        }
        memcpy(wait + waiting, pcm, bytes);
        waiting += bytes;
        if (last || waiting > PACKET_BYTES * (SOUND_START - 1)) {
            SDL_PutAudioStreamData(e->speaker, wait, waiting);
            if (last) { SDL_FlushAudioStream(e->speaker); }
            playing = !last;
            waiting = 0;
        }
    }
    free(pcm); free(wait);
    return 0;
}

/* ---- рабочий поток ---- */
static bool boot(Emulator *e)
{
    const EmulatorConfig *c = &e->config;
    char *stored = shell(e, "cat \"input/fw-$1.json\"", c->variant, NULL, NULL);
    if (!stored) { return fail(e, "нет такого варианта прошивки или недоступна папка эмулятора"); }
    char card[400];
    SDL_snprintf(card, sizeof(card), "%s/cards/%s.img", c->work, c->variant);
    char *live = emulator_live_profile(stored, c->shift, c->card_mb ? card : NULL, c->card_mb);
    free(stored);
    if (!live) { return fail(e, "профиль прошивки повреждён"); }
    char *ready = shell(e, "set -e; mkdir -p cards \"live-$1\"; cd \"live-$1\"; rm -f sound.in sound.out; "
                           "mkfifo sound.in sound.out; cat > \"../input/live-$1.json\"", c->variant, NULL, live);
    cJSON_free(live);
    if (!ready) { return fail(e, "не удалось подготовить папку запуска"); }
    free(ready);

    char program[300], machine[400], icount[32], uart[4][300], pipe[300];
    SDL_snprintf(program, sizeof(program), "%s/%s", c->work, c->qemu);
    SDL_snprintf(machine, sizeof(machine), "db2010,state=%s/input/live-%s.json,research-guards=off", c->work, c->variant);
    SDL_snprintf(icount, sizeof(icount), "shift=%d,align=on", c->shift);
    for (int i = 0; i < 4; i++) {
        SDL_snprintf(uart[i], sizeof(uart[i]), "file,id=uart%d,path=live-%s/uart%d.bin", i, c->variant, i);
    }
    SDL_snprintf(pipe, sizeof(pipe), "pipe,id=audio,path=live-%s/sound", c->variant);
    const char *command[] = {
        /* QEMU печатает предупреждения в stdout и рвал бы ими ответы QMP: отдаём их в журнал. */
        "sh", "-c", "exec \"$@\" 3>&1 1>&2", "sh", "env", "W810_ROM_PERMISSIVE=1", "W810_MMIO_LATCH=1",
        "W810_EDSP=1", "W810_KG3_MODE=engine", program, "-machine", machine, "-accel", "tcg,thread=single",
        "-icount", icount, "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "none",
        "-chardev", uart[0], "-chardev", uart[1], "-chardev", uart[2], "-chardev", uart[3], "-chardev", pipe,
        "-chardev", "file,id=qmp,path=/dev/fd/3,input-path=/dev/fd/0", "-mon", "chardev=qmp,mode=control", NULL};
    if (!(e->qemu = start(e, c->log, command))) { return fail(e, "не удалось запустить эмулятор"); }
    char out[300];
    SDL_snprintf(out, sizeof(out), "live-%s/sound.out", c->variant);
    const char *cat[] = {"cat", out, NULL};
    if (!(e->sound = start(e, NULL, cat)) || !(e->listener = SDL_CreateThread(listen_sound, "sound", e))) {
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
    SDL_snprintf(text, sizeof(text), "ОСТАНОВ: %s", why ? why : "причина неизвестна");
    set_status(e, text);
    cJSON_Delete(summary);
    return true;
}
static int SDLCALL work(void *opaque)
{
    Emulator *e = opaque;
    uint32_t *next = malloc(sizeof(e->pixels));
    uint64_t moved = 0, checked = 0;
    bool ok = boot(e), stopped = false;
    if (ok) { set_status(e, ""); }
    while (ok) {
        SDL_LockMutex(e->lock);
        if (!e->key_count && !e->save && !e->quit) { /* пока картинка меняется, опрашиваем чаще */
            SDL_WaitConditionTimeout(e->wake, e->lock, SDL_GetTicks() - moved < 1000 ? 5 : 30);
        }
        bool quit = e->quit, save = !e->key_count && e->save, press = e->key_count > 0;
        uint32_t down = e->keys[0];
        if (press) { memmove(e->keys, e->keys + 1, --e->key_count * sizeof(e->keys[0])); }
        if (save) { e->save = false; }
        SDL_UnlockMutex(e->lock);
        if (quit) { break; }
        if (press) { ok = send_keys(e, down); }
        if (ok && save) {
            set_status(e, "сохраняю флеш…");
            set_status(e, save_flash(e) ? "флеш сохранён" : "флеш НЕ сохранён");
            ok = !e->error[0];
        }
        bool changed = false;
        ok = ok && take_frame(e, next, &changed);
        uint64_t now = SDL_GetTicks();
        if (changed) { moved = now; }
        if (ok && now - checked >= 500) {
            checked = now;
            ok = check_running(e, &stopped);
        }
    }
    if (ok) {
        qmp_ok(e, qmp(e, "quit", NULL));
    } else {
        char text[300];
        SDL_snprintf(text, sizeof(text), "ошибка: %s", e->error);
        set_status(e, text);
    }
    SDL_LockMutex(e->lock);
    e->alive = false;
    SDL_UnlockMutex(e->lock);
    free(next);
    return 0;
}

/* ---- снаружи ---- */
Emulator *emulator_start(const EmulatorConfig *config)
{
    Emulator *e = calloc(1, sizeof(*e));
    e->config = *config;
    e->alive = true;
    e->lock = SDL_CreateMutex();
    e->wake = SDL_CreateCondition();
    set_status(e, "включается…");
    if (!config->mute) {
        SDL_AudioSpec spec = {SDL_AUDIO_S16LE, 2, 48000};
        e->speaker = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (e->speaker) { SDL_ResumeAudioStreamDevice(e->speaker); }
    }
    e->worker = SDL_CreateThread(work, "phone", e);
    if (!e->worker) { e->alive = false; }
    return e;
}
void emulator_keys(Emulator *e, uint32_t down)
{
    SDL_LockMutex(e->lock);
    if (e->key_count == SDL_arraysize(e->keys)) { e->key_count--; } /* последнее состояние важнее */
    e->keys[e->key_count++] = down;
    SDL_SignalCondition(e->wake);
    SDL_UnlockMutex(e->lock);
}
void emulator_save(Emulator *e)
{
    SDL_LockMutex(e->lock);
    e->save = true;
    SDL_SignalCondition(e->wake);
    SDL_UnlockMutex(e->lock);
}
bool emulator_frame(Emulator *e, uint32_t *pixels, unsigned *serial)
{
    SDL_LockMutex(e->lock);
    bool fresh = e->serial != *serial;
    if (fresh) {
        memcpy(pixels, e->pixels, sizeof(e->pixels));
        *serial = e->serial;
    }
    SDL_UnlockMutex(e->lock);
    return fresh;
}
void emulator_status(Emulator *e, char *text, size_t size)
{
    SDL_LockMutex(e->lock);
    SDL_strlcpy(text, e->status, size);
    SDL_UnlockMutex(e->lock);
}
void emulator_sound_stats(Emulator *e, unsigned *packets, unsigned *loud, unsigned *gaps)
{
    *packets = SDL_GetAtomicInt(&e->packets);
    *loud = SDL_GetAtomicInt(&e->loud);
    *gaps = SDL_GetAtomicInt(&e->gaps);
}
bool emulator_alive(Emulator *e)
{
    SDL_LockMutex(e->lock);
    bool alive = e->alive;
    SDL_UnlockMutex(e->lock);
    return alive;
}
void emulator_stop(Emulator *e)
{
    if (!e) { return; }
    SDL_LockMutex(e->lock);
    e->quit = true;
    SDL_SignalCondition(e->wake);
    SDL_UnlockMutex(e->lock);
    if (e->worker) { SDL_WaitThread(e->worker, NULL); }
    if (e->qemu) { proc_wait(e->qemu, 5000, NULL); }
    if (e->sound) { proc_kill(e->sound); } /* после этого чтение звука кончится */
    if (e->listener) { SDL_WaitThread(e->listener, NULL); }
    proc_free(e->qemu);
    proc_free(e->sound);
    if (e->speaker) { SDL_DestroyAudioStream(e->speaker); }
    SDL_DestroyCondition(e->wake);
    SDL_DestroyMutex(e->lock);
    free(e);
}
