#include "w810i/firmware.h"
#include "w810i/json.h"
#include "w810i/mbn.h"
#include <lh/os/env.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAIN_FILE "firmware/W810_R4EA031_MAIN_GENERIC_HN_RED50.mbn"
#define FS_FILE "firmware/W810_R4EA031_FS_EUROPE_2_RED49.fbn" /* одной версии с MAIN */
#define GDFS_FILE "firmware/gdfs.bin"
#define PROFILE_FILE "profiles/w810-r4ea031.json"
#define GDFS_ADDRESS 0x47e00000u
#define PATCHES_MAX 64

typedef struct Patch { char *name, *text; size_t size; } Patch;
typedef struct Variant { Patch patch[PATCHES_MAX]; int count; char *flash; } Variant;

static bool fail(Firmware *f, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(f->error, sizeof(f->error), format, args);
    va_end(args);
    return false;
}
static char *format(const char *text, ...)
{
    va_list args;
    va_start(args, text);
    int size = vsnprintf(NULL, 0, text, args);
    va_end(args);
    char *out = malloc(size + 1);
    va_start(args, text);
    vsnprintf(out, size + 1, text, args);
    va_end(args);
    return out; /* free */
}
static bool good_name(const char *s)
{
    return *s && s[0] != '-' && !s[strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789_-")];
}
static const char *file_name(const char *path)
{
    for (const char *c = path; *c; c++) { if (*c == '/' || *c == '\\') { path = c + 1; } }
    return path;
}
static void variant_free(Variant *v)
{
    for (int i = 0; i < v->count; i++) { free(v->patch[i].name); free(v->patch[i].text); }
    free(v->flash);
    *v = (Variant){0};
}
static int find_patch(const Variant *v, const char *name)
{
    for (int i = 0; i < v->count; i++) { if (!strcmp(v->patch[i].name, name)) { return i; } }
    return -1;
}

/* ---- исходные файлы на этом компьютере ---- */
static uint8_t *project_file(Firmware *f, const char *name, size_t *size)
{
    const char *root = lh_os_env_get("W810_FILES");
    char *path = format("%s/%s", root && *root ? root : W810_FILES, name);
    uint8_t *data = host_load(path, size);
    if (!data) { fail(f, "нет файла %s, см. firmware/README.md", path); }
    free(path);
    return data;
}
static int load_image(Firmware *f, const char *name, Span **spans)
{
    size_t size;
    const char *why = NULL;
    uint8_t *file = project_file(f, name, &size);
    if (!file) { return 0; }
    int n = mbn_load(file, size, spans, &why);
    free(file);
    if (!n) { fail(f, "%s: %s", name, why); }
    return n;
}
static bool load_main(Firmware *f, Span **image)
{
    int n = load_image(f, MAIN_FILE, image);
    if (n == 1 && (*image)->size > 0x24) { return true; }
    if (n) { spans_free(*image, n); fail(f, MAIN_FILE ": ожидался один сплошной кусок"); }
    return false;
}
static bool add_patch(Firmware *f, Variant *v, const char *path)
{
    const char *name = file_name(path);
    if (v->count == PATCHES_MAX) { return fail(f, "слишком много патчей"); }
    if (find_patch(v, name) >= 0) { return fail(f, "%s уже стоит", name); }
    size_t size;
    char *text = host_load(path, &size);
    if (!text) { return fail(f, "не читается патч %s", path); }
    Patch *p = &v->patch[v->count++];
    *p = (Patch){strdup(name), malloc(size + 1), size};
    memcpy(p->text, text, size + 1);
    free(text);
    return true;
}
static bool apply(Firmware *f, Span *image, const Patch *p)
{
    char why[300];
    return vkp_apply(image, p->text, p->size, why, sizeof(why)) || fail(f, "%s: %s. Ничего не изменено", p->name, why);
}

/* ---- рабочая папка ---- */
bool firmware_exists(Firmware *f, const char *name, bool *exists)
{
    if (!good_name(name)) { return fail(f, "имя: латинские строчные, цифры, - и _"); }
    if (!host_prepare(&f->host)) { return fail(f, "недоступна рабочая папка %s", f->host.work); }
    char *answer = host_shell(&f->host, "[ -e \"firmware/$1\" ] && echo yes || echo no", name, NULL, NULL, 0, NULL);
    if (!answer) { return fail(f, "недоступна рабочая папка %s", f->host.work); }
    *exists = answer[0] == 'y';
    free(answer);
    return true;
}
static bool load_variant(Firmware *f, const char *name, Variant *v)
{
    bool exists;
    *v = (Variant){0};
    if (!firmware_exists(f, name, &exists)) { return false; }
    if (!exists) { return !strcmp(name, "native") || fail(f, "нет телефона %s", name); }
    char *text = host_shell(&f->host, "cat \"firmware/$1/variant.json\"", name, NULL, NULL, 0, NULL);
    Json *json = json_parse(text), *list = json_get(json, "patches");
    free(text);
    bool ok = json_is(list, lh_web_json_kind_array) || fail(f, "повреждён firmware/%s/variant.json", name);
    const char *flash = json_text(json_get(json, "flash"));
    if (flash) { v->flash = strdup(flash); }
    for (Json *item = ok ? lh_web_json_node_get_first_mut(list) : NULL; item; item = lh_web_json_node_get_next_mut(list, item)) {
        const char *patch = json_text(item);
        if (!patch || v->count == PATCHES_MAX) { ok = fail(f, "повреждён список патчей %s", name); break; }
        size_t size = 0;
        char *body = host_shell(&f->host, "cat \"firmware/$1/patches/$2\"", name, patch, NULL, 0, &size);
        if (!body) { ok = fail(f, "не читается патч %s телефона %s", patch, name); break; }
        v->patch[v->count++] = (Patch){strdup(patch), body, size};
    }
    json_free(json);
    if (!ok) { variant_free(v); }
    return ok;
}

/* ---- профиль для QEMU ---- */
static bool set_number(Json *object, const char *name, uint64_t value)
{
    Json *item = json_get(object, name);
    if (!json_is(item, lh_web_json_kind_number)) { return false; }
    lh_web_json_node_set_uint(item, value);
    return true;
}
static Json *first_of(Json *list) { return json_is(list, lh_web_json_kind_array) ? lh_web_json_node_get_first_mut(list) : NULL; }
static char *make_profile(Firmware *f, const char *name, const Span *image, const Span *seeds, char *const *files, int count)
{
    size_t size;
    char *text = (char *)project_file(f, PROFILE_FILE, &size), *out = NULL;
    if (!text) { return NULL; }
    Json *json = json_parse(text);
    free(text);
    Json *region = first_of(json_get(json, "regions"));
    Json *code = first_of(json_get(json, "executable_ranges"));
    Json *reset = json_get(json, "dtcm_reset_record");
    Json *words = json_get(json_get(json, "fa_transfer"), "initial_halfwords");
    const uint8_t *e = image->data + 0x20;
    bool ok = json_is(region, lh_web_json_kind_object) && json_is(words, lh_web_json_kind_array) && json_text(json_get(reset, "profile")) &&
        set_number(code, "start", image->address) && set_number(code, "end", (uint64_t)image->address + image->size) &&
        set_number(json, "entry", e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24) &&
        set_number(reset, "address", 0x4200ffcc);
    if (ok) {
        json_put_text(reset, "profile", "cold-zero-w810-r4ea031-reset-record");
        Json *list = json_put(region, "seeds");
        lh_web_json_node_set_array(list);
        for (int i = 0; i < count; i++) {
            Json *seed = json_object();
            char *path = format("%s/firmware/%s/%s", f->host.work, name, files[i]);
            lh_web_json_node_set_uint(json_put(seed, "address"), seeds[i].address);
            json_put_text(seed, "file", path);
            lh_web_json_node_push_back(list, seed);
            free(path);
        }
        /* Слова памяти DSP, которые прошивка читает до записи (неровные края 49 блоков
         * таблицы 0x443f7722; в R4DB005 — 0x443c99f2). Отличается одна пара. */
        for (Json *word = first_of(words); word; word = lh_web_json_node_get_next_mut(words, word)) {
            uint64_t address = lh_web_json_node_get_uint_or(json_get(word, "address"), 0);
            if (address == 46020 || address == 46021) { set_number(word, "address", address - 6); }
        }
        out = json_print(json, 0);
    }
    if (!out) { fail(f, "повреждён " PROFILE_FILE); }
    json_free(json);
    return out;
}
static bool put(Firmware *f, const char *path, const void *data, size_t size)
{
    return host_write(&f->host, path, data, size) || fail(f, "не записался файл %s/%s", f->host.work, path);
}

/* Собирает целиком в памяти, пишет только после успешной проверки всех патчей. */
static bool build(Firmware *f, const char *name, const Variant *v)
{
    Span *image = NULL, *fs = NULL, seeds[16];
    char *files[16] = {0}, *profile = NULL, *flash = NULL;
    uint8_t *gdfs = NULL;
    int fs_count = 0, n = 0;
    size_t size = 0;
    bool ok = load_main(f, &image);
    for (int i = 0; ok && i < v->count; i++) { ok = apply(f, image, &v->patch[i]); }
    if (ok && v->flash) {
        flash = host_shell(&f->host, "cat \"$1\"", v->flash, NULL, NULL, 0, &size);
        ok = (flash && size == NOR_SIZE) || fail(f, "%s: %s", v->flash, flash ? "сохранённая память должна быть 64 МБ" : "не читается");
        if (ok) {
            memcpy(flash + (image->address - NOR_BASE), image->data, image->size);
            seeds[n] = (Span){NOR_BASE, size, (uint8_t *)flash};
            files[n++] = format("nor.bin");
        }
    } else if (ok) {
        seeds[n] = *image;
        files[n++] = format("main.bin");
        fs_count = load_image(f, FS_FILE, &fs);
        ok = fs_count > 0 && fs_count <= 14 && (gdfs = project_file(f, GDFS_FILE, &size));
        for (int i = 0; ok && i < fs_count; i++) {
            seeds[n] = fs[i];
            files[n++] = format("fs-%08x.bin", (unsigned)fs[i].address);
        }
        if (ok) {
            seeds[n] = (Span){GDFS_ADDRESS, size, gdfs};
            files[n++] = format("gdfs.bin");
        }
    }
    ok = ok && (profile = make_profile(f, name, image, seeds, files, n));
    Json *json = json_object(), *list = json_put(json, "patches");
    lh_web_json_node_set_array(list);
    for (int i = 0; ok && i < v->count; i++) {
        char *path = format("firmware/%s/patches/%s", name, v->patch[i].name);
        ok = put(f, path, v->patch[i].text, v->patch[i].size);
        free(path);
        json_push_text(list, v->patch[i].name);
    }
    for (int i = 0; ok && i < n; i++) {
        char *path = format("firmware/%s/%s", name, files[i]);
        ok = put(f, path, seeds[i].data, seeds[i].size);
        free(path);
    }
    if (ok) {
        if (v->flash) { json_put_text(json, "flash", v->flash); } else { lh_web_json_node_set_null(json_put(json, "flash")); }
        char *text = json_print(json, 4), *path = format("firmware/%s/variant.json", name), *live = format("input/fw-%s.json", name);
        ok = put(f, path, text, strlen(text)) && put(f, live, profile, strlen(profile));
        free(text); free(path); free(live);
    }
    json_free(json);
    free(profile);
    for (int i = 0; i < n; i++) { free(files[i]); }
    free(gdfs);
    free(flash);
    spans_free(fs, fs_count);
    if (image) { spans_free(image, 1); }
    return ok;
}

/* ---- команды ---- */
bool firmware_new(Firmware *f, const char *name, const char *from, const char *const *patches, int count)
{
    bool exists;
    Variant v;
    if (!firmware_exists(f, name, &exists)) { return false; }
    if (exists) { return fail(f, "%s уже есть", name); }
    if (!load_variant(f, from ? from : "native", &v)) { return false; }
    bool ok = !count || strcmp(name, "native") || fail(f, "native не патчится");
    for (int i = 0; ok && i < count; i++) { ok = add_patch(f, &v, patches[i]); }
    ok = ok && build(f, name, &v);
    variant_free(&v);
    return ok;
}
bool firmware_add(Firmware *f, const char *name, const char *const *patches, int count)
{
    Variant v;
    if (!strcmp(name, "native")) { return fail(f, "native не патчится: сделайте телефон командой new"); }
    if (!load_variant(f, name, &v)) { return false; }
    bool ok = true;
    for (int i = 0; ok && i < count; i++) { ok = add_patch(f, &v, patches[i]); }
    ok = ok && build(f, name, &v);
    variant_free(&v);
    return ok;
}
bool firmware_remove(Firmware *f, const char *name, const char *const *patches, int count)
{
    Variant v;
    if (!strcmp(name, "native")) { return fail(f, "на native патчей нет"); }
    if (!load_variant(f, name, &v)) { return false; }
    bool ok = true;
    for (int i = 0; ok && i < count; i++) {
        int at = find_patch(&v, file_name(patches[i]));
        if (at < 0) { ok = fail(f, "не стоит: %s", file_name(patches[i])); break; }
        free(v.patch[at].name); free(v.patch[at].text);
        memmove(&v.patch[at], &v.patch[at + 1], (--v.count - at) * sizeof(Patch));
    }
    ok = ok && build(f, name, &v);
    for (int i = 0; ok && i < count; i++) {
        free(host_shell(&f->host, "rm -f \"firmware/$1/patches/$2\"", name, file_name(patches[i]), NULL, 0, NULL));
    }
    variant_free(&v);
    return ok;
}
bool firmware_check(Firmware *f, const char *patch)
{
    Variant v = {0};
    Span *image;
    if (!load_main(f, &image)) { return false; }
    bool ok = add_patch(f, &v, patch) && apply(f, image, &v.patch[0]);
    spans_free(image, 1);
    variant_free(&v);
    return ok;
}
bool firmware_flash(Firmware *f, const char *name, const char *dump)
{
    Variant v;
    if (!strcmp(name, "native")) { return fail(f, "native остаётся заводской: сделайте телефон командой new"); }
    if (!load_variant(f, name, &v)) { return false; }
    free(v.flash);
    v.flash = dump ? strdup(dump) : NULL;
    bool ok = build(f, name, &v);
    variant_free(&v);
    return ok;
}
bool firmware_list(Firmware *f)
{
    if (!host_prepare(&f->host)) { return fail(f, "недоступна рабочая папка %s", f->host.work); }
    char *names = host_shell(&f->host, "for d in firmware/*/variant.json; do [ -f \"$d\" ] && basename \"$(dirname \"$d\")\"; done; true",
                             NULL, NULL, NULL, 0, NULL), *rest = names;
    if (!names) { return fail(f, "недоступна рабочая папка %s", f->host.work); }
    bool ok = true;
    for (char *name; ok && *(name = rest);) {
        rest += strcspn(rest, "\n");
        if (*rest) { *rest++ = 0; }
        Variant v;
        if (!(ok = load_variant(f, name, &v))) { break; }
        printf("%s  (память: %s)\n", name, v.flash ? v.flash : "заводская");
        for (int i = 0; i < v.count; i++) { printf("   + %s\n", v.patch[i].name); }
        variant_free(&v);
    }
    free(names);
    return ok;
}
