#include "w810i/disks.h"
#include <lh/core/atomic/uint.h>
#include <lh/os/thread.h>
#include <stdio.h>
#include <stdlib.h>

struct Disks {
    Proc *mount, *viewer;
    lh_os_thread_t listener;
    bool listening;
    lh_atomic_uint_t state;
    char folder[600];
};

/* $1 — вариант, $2 — порт USB, $3 — есть ли карта. Имена дискам даёт прошивка.
 * Процесс живёт, пока диски подключены: WSL не заснёт, а если окно пропадёт, они отключатся сами.
 * Каждая строка на входе — просьба отключить. */
static const char script[] =
    "root=\"files/$1\"; phone=\"$root/Phone memory\"; card=\"$root/Memory Stick\"\n"
    "disk() {\n" /* имя устройства, когда носитель готов */
    "  for d in /sys/devices/platform/vhci_hcd.0/usb*/*-\"$1\"/*/host*/target*/*/block/*; do\n"
    "    [ -e \"$d/size\" ] || continue\n"
    "    read -r model < \"$d/../../model\"; read -r size < \"$d/size\"\n"
    "    [ \"$model\" = \"$2\" ] && [ \"$size\" -gt 0 ] && { echo \"${d##*/}\"; return 0; }\n"
    "  done; return 1\n"
    "}\n"
    "attach() {\n" /* порт, имя диска, папка, сколько ждать: пятые доли секунды */
    "  i=0; until name=$(disk \"$1\" \"$2\"); do i=$((i+1)); [ $i -gt \"$4\" ] && return 1; sleep 0.2; done\n"
    "  i=0; until [ -b \"/dev/${name}1\" ]; do i=$((i+1)); [ $i -gt 50 ] && return 1; sleep 0.2; done\n"
    "  mkdir -p \"$3\" && mount -o umask=000,utf8,shortname=mixed \"/dev/${name}1\" \"$3\"\n"
    "}\n"
    "detach() {\n"
    "  mountpoint -q \"$1\" || return 0\n"
    "  sync -f \"$1\"; for i in 1 2 3 4 5; do umount \"$1\" 2>/dev/null && { rmdir \"$1\"; return 0; }; sleep 0.2; done; return 1\n"
    "}\n"
    "umount \"$phone\" \"$card\" 2>/dev/null\n" /* остались от прошлого раза */
    "port=$(($2+1)); found=\n"
    "attach $port Int.Memory \"$phone\" 200 && found=1\n"
    "[ \"$3\" = 1 ] && attach $port Mem-Stick \"$card\" 75 && found=1\n"
    "[ \"$found\" ] || { echo failed; exit 1; }\n"
    "echo ready\n"
    "while read -r ask; do busy=\n"
    "  detach \"$phone\" || busy=1; detach \"$card\" || busy=1\n"
    "  [ \"$busy\" ] && { echo busy; continue; }; echo done; exit 0\n"
    "done\n"
    "for d in \"$phone\" \"$card\"; do detach \"$d\" || umount -l \"$d\"; done\n";

void disks_folder(const Host *h, const char *variant, char *out, size_t size)
{
#ifdef _WIN32
    snprintf(out, size, "\\\\wsl.localhost\\%s%s\\files\\%s", h->distro, h->work, variant);
    for (char *c = out; *c; c++) { if (*c == '/') { *c = '\\'; } }
#else
    snprintf(out, size, "%s/files/%s", h->work, variant);
#endif
}
static void show_folder(Disks *d)
{
#ifdef _WIN32
    const char *viewer[] = {"explorer.exe", d->folder, NULL};
#else
    const char *viewer[] = {"xdg-open", d->folder, NULL};
#endif
    d->viewer = proc_start(viewer, NULL, NULL);
}
static lh_void listen(void *opaque)
{
    Disks *d = opaque;
    bool closed = false;
    for (char *line; (line = proc_read_line(d->mount)); free(line)) {
        if (line[0] == 'd') { closed = true; }
        if (line[0] == 'b') { lh_atomic_uint_set_release(&d->state, DISKS_BUSY); }
        if (line[0] == 'r' && disks_state(d) == DISKS_WAITING) { /* уже попросили отключить — не показываем */
            show_folder(d);
            lh_atomic_uint_set_release(&d->state, DISKS_READY);
        }
    }
    closed = closed || disks_state(d) == DISKS_CLOSING;
    lh_atomic_uint_set_release(&d->state, closed ? DISKS_CLOSED : DISKS_FAILED);
}
Disks *disks_open(const Host *h, const char *variant, int port, bool card)
{
    char number[16];
    snprintf(number, sizeof(number), "%d", port);
    const char *command[] = {"sh", "-c", script, "sh", variant, number, card ? "1" : "0", NULL};
    Disks *d = calloc(1, sizeof(*d));
    disks_folder(h, variant, d->folder, sizeof(d->folder));
    lh_os_thread_init(&d->listener);
    lh_atomic_uint_set_release(&d->state, DISKS_WAITING);
    d->mount = host_start(h, NULL, command);
    d->listening = d->mount && lh_os_thread_start(&d->listener, listen, d, -1, 0);
    if (d->listening) { return d; }
    disks_free(d);
    return NULL;
}
DisksState disks_state(Disks *d) { return (DisksState)lh_atomic_uint_get_acquire(&d->state); }
void disks_close(Disks *d)
{
    DisksState state = disks_state(d);
    if (state == DISKS_FAILED || state == DISKS_CLOSED || state == DISKS_CLOSING) { return; }
    lh_atomic_uint_set_release(&d->state, DISKS_CLOSING);
    proc_write(d->mount, "\n", 1);
}
void disks_free(Disks *d)
{
    if (!d) { return; }
    if (d->mount) {
        proc_close_input(d->mount);
        proc_wait(d->mount, 30000, NULL); /* дописывает файлы */
        proc_kill(d->mount);
    }
    if (d->listening) { lh_os_thread_join(&d->listener); }
    proc_free(d->mount);
    proc_free(d->viewer);
    free(d);
}
