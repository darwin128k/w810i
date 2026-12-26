/* w810fw — собирает телефоны из файлов прошивки и ставит на них патчи. */
#include "w810i/firmware.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

static int usage(void)
{
    fprintf(stderr,
        "w810fw [--work ПАПКА] [--distro WSL] КОМАНДА\n\n"
        "  list                       телефоны и их патчи\n"
        "  setup ИМЯ [ПАТЧ.vkp ...]   создать телефон с патчами; готовый не трогает\n"
        "  new ИМЯ [ОТ_КОГО]          новый телефон, заводской или копия другого\n"
        "  add ИМЯ ПАТЧ.vkp ...       поставить патчи\n"
        "  remove ИМЯ ПАТЧ.vkp ...    снять патчи\n"
        "  check ПАТЧ.vkp ...         подходит ли патч к прошивке, ничего не пишет\n"
        "  flash ИМЯ ФАЙЛ|-           взять сохранённую память (64 МБ); «-» — заводская\n");
    return 2;
}
/* Путь к файлу с этого компьютера — в путь внутри Linux. */
static char *linux_path(const Host *h, const char *path)
{
    if (path[0] == '/') { return strdup(path); }
#ifdef _WIN32
    char *full = _fullpath(NULL, path, 0);
    if (!full) { return NULL; }
    for (char *c = full; *c; c++) { if (*c == '\\') { *c = '/'; } }
    char *out = host_shell(h, "printf %s \"$(wslpath -a \"$1\")\"", full, NULL, NULL, 0, NULL);
    free(full);
#else
    (void)h;
    char *out = realpath(path, NULL);
#endif
    return out;
}
int main(int argc, char **argv)
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    Firmware f = {.host = host_default()};
    int at = 1;
    for (; at + 1 < argc && !strncmp(argv[at], "--", 2); at += 2) {
        if (!strcmp(argv[at], "--work")) { f.host.work = argv[at + 1]; }
        else if (!strcmp(argv[at], "--distro")) { f.host.distro = argv[at + 1]; }
        else { return usage(); }
    }
    const char *command = at < argc ? argv[at++] : "list", *name = at < argc ? argv[at] : NULL;
    const char *const *rest = (const char *const *)argv + at + 1;
    int count = argc - at - 1;
    bool ok;
    if (!strcmp(command, "list") && !name) { return firmware_list(&f) ? 0 : (fprintf(stderr, "%s\n", f.error), 1); }
    if (!name) { return usage(); }
    if (!strcmp(command, "check")) {
        for (; at < argc; at++) {
            if (!firmware_check(&f, argv[at])) { fprintf(stderr, "%s\n", f.error); return 1; }
            printf("подходит: %s\n", argv[at]);
        }
        return 0;
    }
    if (!strcmp(command, "setup")) {
        bool exists;
        ok = firmware_exists(&f, name, &exists);
        if (ok && exists) { printf("%s уже есть, оставляю как есть\n", name); return 0; }
        ok = ok && firmware_new(&f, name, NULL, rest, count);
    }
    else if (!strcmp(command, "new") && count <= 1) { ok = firmware_new(&f, name, count ? rest[0] : NULL, NULL, 0); }
    else if (!strcmp(command, "add") && count) { ok = firmware_add(&f, name, rest, count); }
    else if (!strcmp(command, "remove") && count) { ok = firmware_remove(&f, name, rest, count); }
    else if (!strcmp(command, "flash") && count == 1) {
        char *dump = strcmp(rest[0], "-") ? linux_path(&f.host, rest[0]) : NULL;
        if (!dump && strcmp(rest[0], "-")) { fprintf(stderr, "нет файла %s\n", rest[0]); return 1; }
        ok = firmware_flash(&f, name, dump);
        free(dump);
    }
    else { return usage(); }
    if (!ok) { fprintf(stderr, "%s\n", f.error); return 1; }
    printf("%s готов\n", name);
    return 0;
}
