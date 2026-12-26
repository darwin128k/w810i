#include "w810i/proc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
typedef HANDLE Fd;
#define NO_FD NULL
#else
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
typedef int Fd;
#define NO_FD (-1)
#endif

struct Proc {
    Fd in, out;
#ifdef _WIN32
    HANDLE process;
#else
    pid_t pid;
    bool done;
    int code;
#endif
    char buffer[65536];
    size_t at, have;
};

#ifdef _WIN32
static void add(char **text, size_t *size, char c, size_t times)
{
    *text = realloc(*text, *size + times + 1);
    if (!*text) { abort(); }
    memset(*text + *size, c, times);
    *size += times;
    (*text)[*size] = 0;
}
/* Правила CommandLineToArgvW: обратные черты удваиваются только перед кавычкой.
 * Лишних кавычек не ставим: wsl.exe не узнаёт свои ключи в кавычках. */
static wchar_t *command_line(const char *const *argv)
{
    char *text = NULL;
    size_t size = 0;
    add(&text, &size, 0, 0);
    for (int i = 0; argv[i]; i++) {
        if (i) { add(&text, &size, ' ', 1); }
        bool quote = !argv[i][0] || strpbrk(argv[i], " \t");
        if (quote) { add(&text, &size, '"', 1); }
        size_t slashes = 0;
        for (const char *c = argv[i]; *c; c++) {
            if (*c == '\\') { slashes++; continue; }
            add(&text, &size, '\\', *c == '"' ? slashes * 2 + 1 : slashes);
            add(&text, &size, *c, 1);
            slashes = 0;
        }
        add(&text, &size, '\\', quote ? slashes * 2 : slashes);
        if (quote) { add(&text, &size, '"', 1); }
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    wchar_t *wide = calloc(n, sizeof(*wide));
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, n);
    free(text);
    return wide;
}
static wchar_t *widen(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *wide = calloc(n, sizeof(*wide));
    MultiByteToWideChar(CP_UTF8, 0, s, -1, wide, n);
    return wide;
}

/* Вызывать из одного потока за раз: унаследовать можно и чужой, ещё открытый канал. */
Proc *proc_start(const char *const *argv, const char *dir, const char *log)
{
    Proc *p = calloc(1, sizeof(*p));
    SECURITY_ATTRIBUTES inherit = {.nLength = sizeof(inherit), .bInheritHandle = TRUE};
    HANDLE child_in = NULL, child_out = NULL, err = INVALID_HANDLE_VALUE;
    wchar_t *path = widen(log ? log : "NUL"), *line = command_line(argv), *where = dir ? widen(dir) : NULL;
    bool ok = CreatePipe(&child_in, &p->in, &inherit, 1 << 16) && CreatePipe(&p->out, &child_out, &inherit, 1 << 20);
    if (ok) {
        SetHandleInformation(p->in, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(p->out, HANDLE_FLAG_INHERIT, 0);
        err = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, &inherit, log ? CREATE_ALWAYS : OPEN_EXISTING, 0, NULL);
        STARTUPINFOW si = {.cb = sizeof(si), .dwFlags = STARTF_USESTDHANDLES,
                           .hStdInput = child_in, .hStdOutput = child_out, .hStdError = err};
        PROCESS_INFORMATION pi;
        ok = CreateProcessW(NULL, line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, where, &si, &pi);
        if (ok) { CloseHandle(pi.hThread); p->process = pi.hProcess; }
    }
    if (child_in) { CloseHandle(child_in); }
    if (child_out) { CloseHandle(child_out); }
    if (err != INVALID_HANDLE_VALUE) { CloseHandle(err); }
    free(path); free(line); free(where);
    if (!ok) { proc_free(p); return NULL; }
    return p;
}
static size_t raw_read(Proc *p, void *data, size_t size)
{
    DWORD n = 0;
    return ReadFile(p->out, data, (DWORD)size, &n, NULL) ? n : 0;
}
static size_t raw_write(Proc *p, const void *data, size_t size)
{
    DWORD n = 0;
    return WriteFile(p->in, data, (DWORD)size, &n, NULL) ? n : 0;
}
static void raw_close(Fd *fd) { if (*fd) { CloseHandle(*fd); *fd = NULL; } }
bool proc_wait(Proc *p, int timeout_ms, int *code)
{
    if (WaitForSingleObject(p->process, timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms) != WAIT_OBJECT_0) { return false; }
    DWORD value = 0;
    GetExitCodeProcess(p->process, &value);
    if (code) { *code = (int)value; }
    return true;
}
void proc_kill(Proc *p) { if (p->process) { TerminateProcess(p->process, 1); } }
#else
Proc *proc_start(const char *const *argv, const char *dir, const char *log)
{
    int in[2] = {-1, -1}, out[2] = {-1, -1};
    Proc *p = calloc(1, sizeof(*p));
    p->in = p->out = NO_FD;
    signal(SIGPIPE, SIG_IGN); /* закрытый канал — обычная ошибка записи */
    if (pipe(in) || pipe(out) || (p->pid = fork()) < 0) {
        for (int i = 0; i < 2; i++) { if (in[i] >= 0) { close(in[i]); } if (out[i] >= 0) { close(out[i]); } }
        free(p);
        return NULL;
    }
    if (!p->pid) {
        int err = open(log ? log : "/dev/null", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        dup2(in[0], 0); dup2(out[1], 1);
        if (err >= 0) { dup2(err, 2); }
        for (int fd = 3; fd < 256; fd++) { close(fd); }
        signal(SIGPIPE, SIG_DFL);
        if (!dir || !chdir(dir)) { execvp(argv[0], (char *const *)argv); }
        _exit(127);
    }
    close(in[0]); close(out[1]);
    p->in = in[1]; p->out = out[0];
    return p;
}
static size_t raw_read(Proc *p, void *data, size_t size)
{
    ssize_t n;
    do { n = read(p->out, data, size); } while (n < 0 && errno == EINTR);
    return n > 0 ? (size_t)n : 0;
}
static size_t raw_write(Proc *p, const void *data, size_t size)
{
    ssize_t n;
    do { n = write(p->in, data, size); } while (n < 0 && errno == EINTR);
    return n > 0 ? (size_t)n : 0;
}
static void raw_close(Fd *fd) { if (*fd >= 0) { close(*fd); *fd = NO_FD; } }
bool proc_wait(Proc *p, int timeout_ms, int *code)
{
    for (int waited = 0; !p->done; waited += 5) {
        int status;
        pid_t got = waitpid(p->pid, &status, timeout_ms < 0 ? 0 : WNOHANG);
        if (got == p->pid) {
            p->done = true;
            p->code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        } else if (got < 0 && errno != EINTR) {
            return false;
        } else if (timeout_ms >= 0) {
            if (waited >= timeout_ms) { return false; }
            nanosleep(&(struct timespec){.tv_nsec = 5000000}, NULL);
        }
    }
    if (code) { *code = p->code; }
    return true;
}
void proc_kill(Proc *p) { if (p->pid > 0 && !p->done) { kill(p->pid, SIGKILL); } }
#endif

bool proc_write(Proc *p, const void *data, size_t size)
{
    for (const char *c = data; size;) {
        size_t n = raw_write(p, c, size);
        if (!n) { return false; }
        c += n; size -= n;
    }
    return true;
}
void proc_close_input(Proc *p) { raw_close(&p->in); }

static bool fill(Proc *p)
{
    if (p->at < p->have) { return true; }
    p->at = 0;
    p->have = raw_read(p, p->buffer, sizeof(p->buffer));
    return p->have > 0;
}
bool proc_read(Proc *p, void *data, size_t size)
{
    for (char *c = data; size;) {
        if (!fill(p)) { return false; }
        size_t n = p->have - p->at < size ? p->have - p->at : size;
        memcpy(c, p->buffer + p->at, n);
        p->at += n; c += n; size -= n;
    }
    return true;
}
char *proc_read_line(Proc *p)
{
    char *line = NULL;
    size_t size = 0;
    while (fill(p)) {
        char *from = p->buffer + p->at, *end = memchr(from, '\n', p->have - p->at);
        size_t n = end ? (size_t)(end - from) : p->have - p->at;
        line = realloc(line, size + n + 1);
        if (!line) { abort(); }
        memcpy(line + size, from, n);
        size += n;
        line[size] = 0;
        p->at += n + (end != NULL);
        if (end) { return line; }
    }
    free(line);
    return NULL;
}
char *proc_read_all(Proc *p, size_t *size)
{
    size_t total = 0, room = 1 << 16;
    char *data = malloc(room);
    while (fill(p)) {
        size_t n = p->have - p->at;
        while (total + n >= room) { room *= 2; } /* образ флеш-памяти — 64 МБ */
        data = realloc(data, room);
        if (!data) { abort(); }
        memcpy(data + total, p->buffer + p->at, n);
        total += n; p->at = p->have;
    }
    data[total] = 0;
    if (size) { *size = total; }
    return data;
}
void proc_free(Proc *p)
{
    if (!p) { return; }
    raw_close(&p->in);
#ifdef _WIN32
    if (p->process) {
        if (!proc_wait(p, 0, NULL)) { proc_kill(p); }
        CloseHandle(p->process);
    }
#else
    if (!proc_wait(p, 0, NULL)) { proc_kill(p); proc_wait(p, -1, NULL); }
#endif
    raw_close(&p->out);
    free(p);
}
