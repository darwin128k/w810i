#include "w810i/host.h"
#include <lh/core/memory/allocator/initializer.h>
#include <lh/core/runtime/allocator.h>
#include <lh/os/env.h>
#include <lh/os/fs/file.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static lh_ptr take(lh_ptr context, lh_usize_t size) { (void)context; return malloc(size); }
static lh_void give(lh_ptr context, lh_ptr p) { (void)context; free(p); }
static lh_ptr retake(lh_ptr context, lh_ptr p, lh_usize_t old_size, lh_usize_t size)
{
    (void)context; (void)old_size;
    return realloc(p, size);
}
static const lh_memory_allocator_t heap = lh_memory_allocator_initializer_with_realloc(take, give, retake);

Host host_default(void)
{
    lh_memory_allocator_assign(lh_runtime_allocator_get_mut(), &heap); /* память для lh */
    const char *work = lh_os_env_get("W810_WORK");
    return (Host){.work = work && *work ? work : W810_WORK, .distro = W810_DISTRO};
}
Proc *host_start(const Host *h, const char *log, const char *const *command)
{
    const char *argv[80];
    int n = 0;
#ifdef _WIN32
    const char *wsl[] = {"wsl.exe", "-d", h->distro, "-u", "root", "--cd", h->work, "--exec"};
    for (size_t i = 0; i < sizeof(wsl) / sizeof(*wsl); i++) { argv[n++] = wsl[i]; }
    const char *dir = NULL;
#else
    const char *dir = h->work;
#endif
    for (int i = 0; command[i] && n < 79; i++) { argv[n++] = command[i]; }
    argv[n] = NULL;
    return proc_start(argv, dir, log);
}
char *host_shell(const Host *h, const char *script, const char *one, const char *two,
                 const void *input, size_t input_size, size_t *output_size)
{
    const char *command[] = {"sh", "-c", script, "sh", one ? one : "", two ? two : "", NULL};
    Proc *p = host_start(h, NULL, command);
    if (!p) { return NULL; }
    bool sent = !input_size || proc_write(p, input, input_size);
    proc_close_input(p);
    char *text = proc_read_all(p, output_size);
    int code = 1;
    proc_wait(p, -1, &code);
    proc_free(p);
    if (code || !sent) { free(text); return NULL; }
    return text;
}
bool host_prepare(const Host *h)
{
    Host root = {.work = "/", .distro = h->distro};
    char *done = host_shell(&root, "mkdir -p \"$1\"", h->work, NULL, NULL, 0, NULL);
    free(done);
    return done != NULL;
}
bool host_write(const Host *h, const char *path, const void *data, size_t size)
{
    char want[32];
    snprintf(want, sizeof(want), "%lu", (unsigned long)size);
    char *done = host_shell(h, "mkdir -p \"$(dirname \"$1\")\" && cat > \"$1.new\" && "
                               "[ \"$(wc -c < \"$1.new\")\" -eq \"$2\" ] && mv \"$1.new\" \"$1\"",
                            path, want, data, size, NULL);
    free(done);
    return done != NULL;
}
void *host_load(const char *path, size_t *size)
{
    lh_os_fs_file_t file;
    lh_str_t text;
    char *data = NULL;
    lh_os_fs_file_init(&file);
    lh_str_init(&text);
    if (lh_os_fs_file_open_cstr(&file, path, lh_fs_file_mode_read) && lh_os_fs_file_read_all(&file, &text)) {
        *size = lh_str_get_size(&text);
        data = malloc(*size + 1);
        if (*size) { memcpy(data, lh_str_get_data(&text), *size); }
        data[*size] = 0;
    }
    lh_str_deinit(&text);
    lh_os_fs_file_deinit(&file);
    return data;
}
