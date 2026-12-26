#include "w810i/card.h"
#include <stdio.h>
#include <stdlib.h>

struct Card {
    Proc *mount, *viewer;
};

void card_folder(const Host *h, const char *variant, char *out, size_t size)
{
#ifdef _WIN32
    snprintf(out, size, "\\\\wsl.localhost\\%s%s\\files\\%s\\Memory Stick", h->distro, h->work, variant);
    for (char *c = out; *c; c++) { if (*c == '/') { *c = '\\'; } }
#else
    snprintf(out, size, "%s/files/%s/Memory Stick", h->work, variant);
#endif
}
Card *card_open(const Host *h, const char *variant)
{
    /* Процесс живёт, пока карта подключена: WSL не заснёт, а если окно пропадёт, карта отключится сама.
     * Каждая строка на входе — просьба отключить. */
    static const char script[] =
        "dir=\"files/$1/Memory Stick\"; mkdir -p \"$dir\" || exit 1; umount \"$dir\" 2>/dev/null; "
        "mount -o loop,offset=65536,umask=000,utf8,shortname=mixed \"cards/$1.img\" \"$dir\" || exit 1; echo ready; "
        "while read -r ask; do sync; for i in 1 2 3 4 5; do umount \"$dir\" 2>/dev/null && { echo done; exit 0; }; "
        "sleep 0.2; done; echo busy; done; sync; umount \"$dir\" || umount -l \"$dir\"";
    const char *command[] = {"sh", "-c", script, "sh", variant, NULL};
    Card *card = calloc(1, sizeof(*card));
    card->mount = host_start(h, NULL, command);
    char *ready = card->mount ? proc_read_line(card->mount) : NULL;
    if (!ready) { card_free(card); return NULL; }
    free(ready);
    char folder[600];
    card_folder(h, variant, folder, sizeof(folder));
#ifdef _WIN32
    const char *viewer[] = {"explorer.exe", folder, NULL};
#else
    const char *viewer[] = {"xdg-open", folder, NULL};
#endif
    card->viewer = proc_start(viewer, NULL, NULL);
    return card;
}
bool card_close(Card *card)
{
    if (!proc_write(card->mount, "\n", 1)) { return true; }
    char *answer = proc_read_line(card->mount);
    bool closed = !answer || answer[0] == 'd';
    free(answer);
    return closed;
}
void card_free(Card *card)
{
    if (!card) { return; }
    if (card->mount) {
        proc_close_input(card->mount);
        proc_wait(card->mount, 5000, NULL);
        proc_free(card->mount);
    }
    if (card->viewer) { proc_free(card->viewer); }
    free(card);
}
