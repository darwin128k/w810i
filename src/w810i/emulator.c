#include "w810i/emulator.h"
#include "w810i/firmware.h"
#include "w810i/host.h"
#include "w810i/json.h"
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
#define STATIONS 64
#define SOUND_START 4          /* пакетов в запасе перед началом */
#define SOUND_LIMIT 15         /* дальше лучше пропустить, чем копить задержку */
/* Память прошивки R4EA031: код языка и признак, что телефон перезагружается ради дисков */
#define LANGUAGE_ADDRESS "0x4c04559c"
#define FILES_FLAG 0x4c2e66e8
#define RAM_START 0x4c000000
#define WARM_FILE "input/warm.bin" /* этот признак для нового запуска */

const Restart restart_for_files = {"52455345545f43415553455f52455155000000000100000000000000", true, false};

struct Emulator {
    EmulatorConfig config;
    Host host;
    char keypad[256];
    Status error; /* первая причина отказа */
    Proc *qemu, *sound;
    lh_os_thread_t worker, listener;
    bool working, listening;
    lh_os_audio_t speaker;
    int stations[STATIONS], station_count; /* пишет рабочий поток до первого кадра */
    lh_atomic_uint_t packets, loud, gaps;

    lh_os_mutex_t lock; /* всё ниже */
    lh_os_condition_t wake;
    uint32_t keys[64];
    unsigned key_count;
    bool save, quit, unplug, alive, powered_off;
    Restart restart; /* record пуст, пока телефон работает */
    int usb_port, radio;
    SaveState saving;
    Status status;
    char language[3];
    uint32_t pixels[SCREEN_W * SCREEN_H];
    unsigned serial;
};

static void set_status(Emulator *e, Message text, const char *detail)
{
    lh_os_mutex_lock(&e->lock);
    e->status.text = text;
    snprintf(e->status.detail, sizeof(e->status.detail), "%s", detail ? detail : "");
    lh_os_mutex_unlock(&e->lock);
}
static char *shell(Emulator *e, const char *script, const char *one, const char *two, const char *input)
{
    return host_shell(&e->host, script, one, two, input, input ? strlen(input) : 0, NULL);
}
static bool fail(Emulator *e, Message text, const char *detail)
{
    if (!e->error.text) {
        e->error.text = text;
        snprintf(e->error.detail, sizeof(e->error.detail), "%s", detail ? detail : "");
    }
    return false;
}

/* ---- профиль ---- */
#define BOOTROM_BASE UINT64_C(0xffff0000)
#define BOOTROM_SIZE UINT64_C(0x4000)
/* Hash of the independently supplied, tested 16 KiB dump; no ROM bytes in the repository. */
#define BOOTROM_SHA256 "0e7576685c4e08e3d0904b67f2ceec32c7fa5acc191f417ba40fd317bdf39b7b"

static bool add_bootrom(Json *prof, const char *path)
{
    Json *regions = json_get(prof, "regions"), *ranges = json_get(prof, "executable_ranges");
    if (*path != '/' || !json_is(regions, lh_web_json_kind_array) || !json_is(ranges, lh_web_json_kind_array) ||
        lh_web_json_node_get_size(regions) >= 16 || lh_web_json_node_get_size(ranges) >= 16) { return false; }
    /* Do not silently replace memory or extend existing executable ranges. */
    for (Json *r = lh_web_json_node_get_first_mut(regions); r; r = lh_web_json_node_get_next_mut(regions, r)) {
        uint64_t base = lh_web_json_node_get_uint_or(json_get(r, "address"), UINT64_MAX);
        uint64_t size = lh_web_json_node_get_uint_or(json_get(r, "size"), 0);
        if (base > UINT32_MAX || !size || size > (UINT64_C(1) << 32) - base ||
            (base < BOOTROM_BASE + BOOTROM_SIZE && base + size > BOOTROM_BASE)) { return false; }
    }
    for (Json *r = lh_web_json_node_get_first_mut(ranges); r; r = lh_web_json_node_get_next_mut(ranges, r)) {
        uint64_t base = lh_web_json_node_get_uint_or(json_get(r, "start"), UINT64_MAX);
        uint64_t end = lh_web_json_node_get_uint_or(json_get(r, "end"), 0);
        if (base > UINT32_MAX || end <= base || end > (UINT64_C(1) << 32) ||
            (base < BOOTROM_BASE + BOOTROM_SIZE && end > BOOTROM_BASE)) { return false; }
    }
    Json *region = json_object(), *seed = json_object(), *range = json_object();
    json_put_text(region, "name", "db2010.bootrom");
    lh_web_json_node_set_uint(json_put(region, "address"), BOOTROM_BASE);
    lh_web_json_node_set_uint(json_put(region, "size"), BOOTROM_SIZE);
    lh_web_json_node_set_bool(json_put(region, "readonly"), true);
    Json *seeds = json_put(region, "seeds");
    lh_web_json_node_set_array(seeds);
    lh_web_json_node_set_uint(json_put(seed, "address"), BOOTROM_BASE);
    json_put_text(seed, "file", path);
    lh_web_json_node_push_back(seeds, seed);
    lh_web_json_node_push_back(regions, region);
    lh_web_json_node_set_uint(json_put(range, "start"), BOOTROM_BASE);
    lh_web_json_node_set_uint(json_put(range, "end"), BOOTROM_BASE + BOOTROM_SIZE);
    lh_web_json_node_push_back(ranges, range);
    /* Native ARM reads the real code; do not intercept these three entry points. */
    json_remove(prof, "synthetic_kgen");
    return true;
}

char *emulator_live_profile(const char *json, int shift, const char *card, int card_mb, const Restart *start, const char *bootrom)
{
    Json *prof = json_parse(json), *timebase = json_get(prof, "timebase");
    if (!json_is(timebase, lh_web_json_kind_object)) { json_free(prof); return NULL; }
    lh_web_json_node_set_bool(json_put(prof, "record_diagnostics"), false); /* в разы быстрее */
    lh_web_json_node_set_bool(json_put(prof, "research_guards"), false);
    json_remove(prof, "instruction_limit"); /* предел для опытов */
    lh_web_json_node_set_sint(json_put(timebase, "icount_shift"), shift);
    /* Условные задержки «две команды» идут вместе с процессором. */
    for (Json *part = lh_web_json_node_get_first_mut(prof); part; part = lh_web_json_node_get_next_mut(prof, part)) {
        Json *latency = json_get(part, "latency_ns");
        if (lh_web_json_node_get_uint_or(latency, 0) == 128) { lh_web_json_node_set_sint(latency, 2 << shift); }
    }
    Json *slot = json_put(prof, "memorystick_slot");
    lh_web_json_node_set_object(slot);
    json_put_text(slot, "profile", card ? "pro-card" : "gpio42-empty-slot");
    if (card) {
        json_put_text(slot, "image", card);
        lh_web_json_node_set_sint(json_put(slot, "size_mb"), card_mb);
    }
    if (start->record[0]) { json_put_text(json_get(prof, "dtcm_reset_record"), "kept_hex", start->record); }
    if (start->unplugged) { json_put_text(prof, "usb_cable", "none"); }
    if (start->files) {
        json_put_text(prof, "usb_cable", "linux-vhci");
        Json *regions = json_get(prof, "regions");
        for (Json *r = regions ? lh_web_json_node_get_first_mut(regions) : NULL; r; r = lh_web_json_node_get_next_mut(regions, r)) {
            if (lh_web_json_node_get_uint_or(json_get(r, "address"), 0) != RAM_START) { continue; }
            Json *seed = json_object();
            json_put_text(seed, "file", WARM_FILE);
            lh_web_json_node_set_sint(json_put(seed, "address"), FILES_FLAG);
            lh_web_json_node_push_back(json_get(r, "seeds"), seed);
        }
    }
    if (bootrom && !add_bootrom(prof, bootrom)) { json_free(prof); return NULL; }
    char *text = json_print(prof, 0);
    json_free(prof);
    return text;
}

/* ---- QMP ---- */
/* Пары имя-строка после команды, конец — NULL. Возвращает поле return (json_free) или NULL. */
static Json *qmp(Emulator *e, const char *command, ...)
{
    Json *request = json_object();
    json_put_text(request, "execute", command);
    Json *arguments = json_put(request, "arguments");
    lh_web_json_node_set_object(arguments);
    json_put_text(request, "id", command);
    va_list args;
    va_start(args, command);
    for (const char *name; (name = va_arg(args, const char *));) { json_put_text(arguments, name, va_arg(args, const char *)); }
    va_end(args);
    char *text = json_print(request, 0);
    json_free(request);
    bool sent = proc_write(e->qemu, text, strlen(text)) && proc_write(e->qemu, "\n", 1);
    free(text);
    while (sent) {
        char *line = proc_read_line(e->qemu);
        if (!line) { break; }
        Json *reply = json_parse(line);
        free(line);
        const char *id = json_text(json_get(reply, "id"));
        if (!id || strcmp(id, command)) { json_free(reply); continue; } /* приветствие и события */
        Json *result = json_get(reply, "return");
        if (result) {
            lh_web_json_node_detach(result);
        } else {
            const char *why = json_text(json_get(json_get(reply, "error"), "desc"));
            fail(e, MSG_BAD_REPLY, why);
        }
        json_free(reply);
        return result;
    }
    fail(e, MSG_EXITED, NULL);
    return NULL;
}
static bool qmp_ok(Emulator *e, Json *result)
{
    (void)e;
    json_free(result);
    return result != NULL;
}
/* Свойство модели, внутри которого строка с JSON. */
static Json *property(Emulator *e, const char *path, const char *name)
{
    Json *result = qmp(e, "qom-get", "path", path, "property", name, NULL);
    Json *inner = json_parse(json_text(result));
    if (result && !inner) { fail(e, MSG_BAD_REPLY, NULL); }
    json_free(result);
    return inner;
}
static bool find_keypad(Emulator *e, const char *path, int depth)
{
    Json *list = qmp(e, "qom-list", "path", path, NULL), *first = list ? lh_web_json_node_get_first_mut(list) : NULL;
    bool found = false;
    for (Json *x = first; x; x = lh_web_json_node_get_next_mut(list, x)) {
        const char *name = json_text(json_get(x, "name"));
        if (name && !strcmp(name, "pressed")) {
            snprintf(e->keypad, sizeof(e->keypad), "%s", path);
            found = true;
            break;
        }
    }
    if (!found && depth < 6) {
        for (Json *x = first; x; x = lh_web_json_node_get_next_mut(list, x)) {
            const char *name = json_text(json_get(x, "name"));
            const char *type = json_text(json_get(x, "type"));
            char child[256];
            if (!name || !type || strncmp(type, "child<", 6)) { continue; }
            if (snprintf(child, sizeof(child), "%s/%s", path, name) >= (int)sizeof(child)) { continue; }
            if (find_keypad(e, child, depth + 1)) { found = true; break; }
        }
    }
    json_free(list);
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
/* Число из ответа команды xp: «адрес: 0x00000001». */
static uint32_t read_word(Emulator *e, uint32_t address)
{
    char command[32];
    unsigned value = 0;
    snprintf(command, sizeof(command), "xp /1xw 0x%x", address);
    Json *result = qmp(e, "human-monitor-command", "command-line", command, NULL);
    const char *dump = json_text(result);
    if (!dump || sscanf(dump, "%*x: %x", &value) != 1) { value = 0; }
    json_free(result);
    return value;
}
static void take_restart(Emulator *e, const char *record)
{
    Restart next = {0};
    if (!record || strlen(record) != sizeof(next.record) - 1 || e->restart.record[0]) { return; }
    memcpy(next.record, record, sizeof(next.record));
    next.files = read_word(e, FILES_FLAG) == 1;
    lh_os_mutex_lock(&e->lock);
    e->restart = next;
    lh_os_mutex_unlock(&e->lock);
}
static bool take_frame(Emulator *e, uint32_t *next, bool *moved)
{
    Json *display = property(e, "/machine", "display");
    if (!display) { return false; }
    lh_os_mutex_lock(&e->lock);
    e->powered_off = lh_web_json_node_get_bool_or(json_get(display, "power_off"), false);
    e->usb_port = (int)lh_web_json_node_get_sint_or(json_get(display, "usb_port"), -1);
    e->radio = (int)lh_web_json_node_get_uint_or(json_get(display, "radio_khz"), 0);
    lh_os_mutex_unlock(&e->lock);
    take_restart(e, json_text(json_get(display, "restart_record")));
    const char *hex = json_text(json_get(display, "pixels_hex"));
    if (emulator_decode_frame(hex, next) && memcmp(next, e->pixels, sizeof(e->pixels))) {
        lh_os_mutex_lock(&e->lock);
        memcpy(e->pixels, next, sizeof(e->pixels));
        e->serial++;
        lh_os_mutex_unlock(&e->lock);
        *moved = true;
    }
    json_free(display);
    return true;
}
/* Ответ команды xp: «адрес: 0x65 0x6e 0x00». */
bool emulator_decode_language(const char *dump, char code[3])
{
    unsigned a, b, c;
    if (!dump || sscanf(dump, "%*x: %x %x %x", &a, &b, &c) != 3) { return false; }
    if (a < 'a' || a > 'z' || b < 'a' || b > 'z' || c) { return false; }
    code[0] = (char)a; code[1] = (char)b; code[2] = 0;
    return true;
}
static bool take_language(Emulator *e)
{
    Json *result = qmp(e, "human-monitor-command", "command-line", "xp /3xb " LANGUAGE_ADDRESS, NULL);
    char code[3];
    if (emulator_decode_language(json_text(result), code)) {
        lh_os_mutex_lock(&e->lock);
        memcpy(e->language, code, sizeof(code));
        lh_os_mutex_unlock(&e->lock);
    }
    return qmp_ok(e, result);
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
        Json *h = json_parse(header);
        uint64_t count = lh_web_json_node_get_uint_or(json_get(h, "frame_count"), UINT64_MAX);
        bool last = lh_web_json_node_get_bool_or(json_get(h, "eos"), false);
        int bytes = count <= 960 ? (int)count * 4 : -1;
        json_free(h);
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
/* Строки «МГц | название | адрес», решётка — примечание. */
int emulator_read_stations(const char *text, int *khz, int limit)
{
    int count = 0;
    while (text && count < limit) {
        double mhz = strtod(text, NULL);
        if (mhz >= 87.5 && mhz <= 108) { khz[count++] = (int)(mhz * 10 + 0.5) * 100; }
        text = strchr(text, '\n');
        if (text) { text++; }
    }
    return count;
}
static bool boot(Emulator *e)
{
    const EmulatorConfig *c = &e->config;
    char *stored = shell(e, "cat \"input/fw-$1.json\"", c->variant, NULL, NULL);
    if (!stored) { return fail(e, MSG_NO_PHONE, NULL); }
    char card[400];
    snprintf(card, sizeof(card), "%s/cards/%s.img", c->work, c->variant);
    if (c->bootrom) {
        char *valid = c->bootrom[0] == '/' ? shell(e,
            "[ -f \"$1\" ] && [ \"$(wc -c < \"$1\")\" -eq 16384 ] && "
            "[ \"$(sha256sum < \"$1\" | cut -d' ' -f1)\" = \"$2\" ] && printf ok",
            c->bootrom, BOOTROM_SHA256, NULL) : NULL;
        if (!valid || strcmp(valid, "ok")) {
            free(valid); free(stored);
            return fail(e, MSG_BAD_PROFILE, "Boot ROM: expected tested 16 KiB DB2010 dump (absolute Linux/WSL path)");
        }
        free(valid);
    }
    char *live = emulator_live_profile(stored, c->shift, c->card_mb ? card : NULL, c->card_mb, &c->start, c->bootrom);
    free(stored);
    if (!live) { return fail(e, MSG_BAD_PROFILE, NULL); }
    char *port = shell(e, "[ -z \"$1\" ] || { printf '\\1\\0\\0\\0' > " WARM_FILE "; modprobe -a vhci-hcd usb-storage 2>/dev/null; "
                          "[ -w /sys/devices/platform/vhci_hcd.0/attach ]; }", c->start.files ? "1" : "", NULL, NULL);
    if (!port) { free(live); return fail(e, MSG_NO_USB, NULL); }
    free(port);
    char *ready = shell(e, "set -e; mkdir -p cards \"live-$1\"; cd \"live-$1\"; rm -f sound.in sound.out; "
                           "mkfifo sound.in sound.out; cat > \"../input/live-$1.json\"", c->variant, NULL, live);
    free(live);
    if (!ready) { return fail(e, MSG_NO_FOLDER, NULL); }
    free(ready);

    char *radio = shell(e, "cat radio.txt 2>/dev/null || :", NULL, NULL, NULL);
    e->station_count = emulator_read_stations(radio, e->stations, STATIONS);
    free(radio);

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
    if (!(e->qemu = host_start(&e->host, c->log, command))) { return fail(e, MSG_NO_EMULATOR, NULL); }
    char out[300];
    snprintf(out, sizeof(out), "live-%s/sound.out", c->variant);
    const char *cat[] = {"cat", out, NULL};
    e->sound = host_start(&e->host, NULL, cat);
    e->listening = e->sound && lh_os_thread_start(&e->listener, listen_sound, e, -1, 0);
    if (!e->listening) {
        return fail(e, MSG_NO_SOUND, NULL);
    }
    if (!qmp_ok(e, qmp(e, "qmp_capabilities", NULL))) { return false; }
    return find_keypad(e, "/machine", 0) || fail(e, MSG_NO_KEYPAD, NULL);
}
static bool check_running(Emulator *e, bool *stopped)
{
    Json *state = qmp(e, "query-status", NULL);
    if (!state) { return false; }
    bool running = lh_web_json_node_get_bool_or(json_get(state, "running"), false);
    json_free(state);
    if (running || *stopped) { return true; }
    *stopped = true;
    Json *summary = property(e, "/machine", "summary");
    if (!summary) { return false; }
    const char *why = json_text(json_get(json_get(summary, "stop"), "reason"));
    set_status(e, MSG_STOPPED, why);
    json_free(summary);
    return true;
}
static lh_void work(void *opaque)
{
    Emulator *e = opaque;
    uint32_t *next = malloc(sizeof(e->pixels));
    uint64_t moved = 0, checked = 0;
    bool ok = boot(e), stopped = false;
    if (ok) { set_status(e, MSG_NONE, NULL); }
    while (ok) {
        lh_os_mutex_lock(&e->lock);
        if (!e->key_count && !e->save && !e->quit && !e->unplug) { /* пока картинка меняется, опрашиваем чаще */
            lh_os_condition_wait_for(&e->wake, &e->lock, lh_os_tick_ms64() - moved < 1000 ? 5 : 30);
        }
        bool quit = e->quit && !e->save, save = !e->key_count && e->save, press = e->key_count > 0;
        uint32_t down = e->keys[0];
        if (press) { memmove(e->keys, e->keys + 1, --e->key_count * sizeof(e->keys[0])); }
        if (save) { e->save = false; }
        bool unplug = e->unplug;
        e->unplug = false;
        lh_os_mutex_unlock(&e->lock);
        if (quit) { break; }
        if (press) { ok = send_keys(e, down); }
        if (ok && unplug) { ok = qmp_ok(e, qmp(e, "qom-set", "path", "/machine", "property", "usb-cable", "value", "out", NULL)); }
        if (ok && save) {
            set_status(e, MSG_SAVING, NULL);
            bool saved = save_flash(e);
            set_status(e, saved ? MSG_SAVED : MSG_SAVE_FAILED, NULL);
            lh_os_mutex_lock(&e->lock);
            if (!e->save) { e->saving = saved ? SAVE_DONE : SAVE_FAILED; }
            lh_os_mutex_unlock(&e->lock);
            ok = !e->error.text;
        }
        bool changed = false;
        ok = ok && take_frame(e, next, &changed);
        uint64_t now = lh_os_tick_ms64();
        if (changed) { moved = now; }
        if (ok && now - checked >= 500) {
            checked = now;
            ok = check_running(e, &stopped) && take_language(e);
        }
    }
    if (ok) {
        qmp_ok(e, qmp(e, "quit", NULL));
    } else {
        set_status(e, e->error.text, e->error.detail);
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
    e->usb_port = -1;
    lh_os_mutex_init(&e->lock);
    lh_os_condition_init(&e->wake);
    lh_os_thread_init(&e->worker);
    lh_os_thread_init(&e->listener);
    lh_os_audio_init(&e->speaker);
    bool ready = lh_os_mutex_open(&e->lock) && lh_os_condition_open(&e->wake);
    e->status.text = MSG_STARTING;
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
void emulator_status(Emulator *e, Status *status)
{
    lh_os_mutex_lock(&e->lock);
    *status = e->status;
    lh_os_mutex_unlock(&e->lock);
}
bool emulator_language(Emulator *e, char code[3])
{
    lh_os_mutex_lock(&e->lock);
    memcpy(code, e->language, sizeof(e->language));
    lh_os_mutex_unlock(&e->lock);
    return code[0] != 0;
}
void emulator_sound_stats(Emulator *e, unsigned *packets, unsigned *loud, unsigned *gaps)
{
    *packets = lh_atomic_uint_get_relaxed(&e->packets);
    *loud = lh_atomic_uint_get_relaxed(&e->loud);
    *gaps = lh_atomic_uint_get_relaxed(&e->gaps);
}
static bool ask(Emulator *e, const bool *flag)
{
    lh_os_mutex_lock(&e->lock);
    bool value = *flag;
    lh_os_mutex_unlock(&e->lock);
    return value;
}
bool emulator_alive(Emulator *e) { return ask(e, &e->alive); }
bool emulator_powered_off(Emulator *e) { return ask(e, &e->powered_off); }
bool emulator_restart(Emulator *e, Restart *next)
{
    lh_os_mutex_lock(&e->lock);
    *next = e->restart;
    lh_os_mutex_unlock(&e->lock);
    return next->record[0] != 0;
}
int emulator_radio(Emulator *e)
{
    lh_os_mutex_lock(&e->lock);
    int khz = e->radio;
    lh_os_mutex_unlock(&e->lock);
    return khz;
}
int emulator_station_near(const Emulator *e, int khz)
{
    int best = khz, distance = 501;
    for (int i = 0; i < e->station_count; i++) {
        int d = abs(e->stations[i] - khz);
        if (d < distance) { distance = d; best = e->stations[i]; }
    }
    return best;
}
int emulator_usb_port(Emulator *e)
{
    lh_os_mutex_lock(&e->lock);
    int port = e->usb_port;
    lh_os_mutex_unlock(&e->lock);
    return port;
}
void emulator_unplug(Emulator *e)
{
    lh_os_mutex_lock(&e->lock);
    e->unplug = true;
    lh_os_condition_signal(&e->wake);
    lh_os_mutex_unlock(&e->lock);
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
