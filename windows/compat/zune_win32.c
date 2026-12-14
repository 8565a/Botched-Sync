/* Botched Sync: Windows stand-ins for libzune (see zune_win32.h).
 * License: GPL-3.0-or-later */
#ifdef _WIN32
#include "zune_win32.h"
#include "spawn.h"
#include "sys/wait.h"
#undef fopen
#include <windows.h>
#include <errno.h>
#include <pthread.h>
#include <sys/stat.h>

FILE *zune_win32_fopen(const char *path, const char *mode)
{
    if (path && strcmp(path, "/dev/null") == 0)
        path = "NUL";
    return fopen(path, mode);
}

int mkstemps(char *tmpl, int suffix_len)
{
    static const char chars[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    size_t len = strlen(tmpl);
    if (suffix_len < 0 || len < (size_t)suffix_len + 6) { errno = EINVAL; return -1; }
    char *x = tmpl + len - suffix_len - 6;
    if (strncmp(x, "XXXXXX", 6) != 0) { errno = EINVAL; return -1; }
    unsigned seed = (unsigned)GetTickCount() ^ (unsigned)GetCurrentProcessId() ^ (unsigned)(uintptr_t)tmpl;
    for (int attempt = 0; attempt < 200; attempt++) {
        for (int i = 0; i < 6; i++) {
            seed = seed * 1103515245u + 12345u;
            x[i] = chars[(seed >> 16) % (sizeof(chars) - 1)];
        }
        int fd = _open(tmpl, _O_CREAT | _O_EXCL | _O_RDWR | _O_BINARY, _S_IREAD | _S_IWRITE);
        if (fd >= 0 || errno != EEXIST) return fd;
    }
    errno = EEXIST;
    return -1;
}

char *strcasestr(const char *haystack, const char *needle)
{
    size_t n = strlen(needle);
    if (n == 0) return (char *)haystack;
    for (; *haystack; haystack++)
        if (_strnicmp(haystack, needle, n) == 0) return (char *)haystack;
    return NULL;
}

/* Read at an offset (libzune reads each song in chunks this way). */
ssize_t pread(int fd, void *buf, size_t count, off_t offset)
{
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    if (h == INVALID_HANDLE_VALUE) { errno = EBADF; return -1; }
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    unsigned long long off = (unsigned long long)offset;
    ov.Offset = (DWORD)(off & 0xffffffffu);
    ov.OffsetHigh = (DWORD)(off >> 32);
    DWORD got = 0;
    if (count > 0x7fffffff) count = 0x7fffffff;
    if (!ReadFile(h, buf, (DWORD)count, &got, &ov)) {
        if (GetLastError() == ERROR_HANDLE_EOF) return 0;
        errno = EIO;
        return -1;
    }
    return (ssize_t)got;
}

/* ---- posix_spawn / waitpid ---- */

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *a)
{
    for (int i = 0; i < 3; i++) { a->kind[i] = 0; a->fd[i] = -1; }
    return 0;
}

int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *a) { (void)a; return 0; }

int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *a, int fd, const char *path, int oflag, int mode)
{
    (void)oflag; (void)mode;
    if (fd < 0 || fd > 2 || !path || strcmp(path, "/dev/null") != 0) return EINVAL;
    a->kind[fd] = 1;
    return 0;
}

int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *a, int fd, int newfd)
{
    if (newfd < 0 || newfd > 2) return EINVAL;
    a->kind[newfd] = 2;
    a->fd[newfd] = fd;
    return 0;
}

/* Quote one argument the way the Windows C runtime splits command lines. */
static void append_arg(wchar_t **out, size_t *len, size_t *cap, const wchar_t *arg)
{
    size_t need = *len + wcslen(arg) * 2 + 4;
    if (need > *cap) {
        *cap = need * 2;
        *out = realloc(*out, *cap * sizeof(wchar_t));
    }
    wchar_t *o = *out + *len;
    if (*len) *o++ = L' ';
    int plain = arg[0] != 0 && !wcspbrk(arg, L" \t\n\v\"");
    if (plain) {
        wcscpy(o, arg);
        o += wcslen(arg);
    } else {
        *o++ = L'"';
        for (const wchar_t *p = arg;; p++) {
            size_t slashes = 0;
            while (*p == L'\\') { p++; slashes++; }
            if (*p == 0) { for (size_t i = 0; i < slashes * 2; i++) *o++ = L'\\'; break; }
            if (*p == L'"') { for (size_t i = 0; i < slashes * 2 + 1; i++) *o++ = L'\\'; *o++ = L'"'; }
            else { for (size_t i = 0; i < slashes; i++) *o++ = L'\\'; *o++ = *p; }
        }
        *o++ = L'"';
    }
    *o = 0;
    *len = (size_t)(o - *out);
}

static wchar_t *widen(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = malloc((size_t)(n > 0 ? n : 1) * sizeof(wchar_t));
    if (n <= 0) { w[0] = 0; return w; }
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

/* Started processes, so waitpid can find their handles. */
#define MAX_CHILDREN 64
static struct { pid_t pid; HANDLE process; } children[MAX_CHILDREN];
static pthread_mutex_t children_lock = PTHREAD_MUTEX_INITIALIZER;

int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *a,
                const posix_spawnattr_t *attr, char *const argv[], char *const envp[])
{
    (void)attr; (void)envp;   /* the child gets this process's environment */
    SECURITY_ATTRIBUTES inherit = { sizeof(inherit), NULL, TRUE };
    HANDLE std[3] = { NULL, NULL, NULL };
    const DWORD which[3] = { STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
    for (int i = 0; i < 3; i++) {
        int kind = a ? a->kind[i] : 0;
        if (kind == 1) {
            std[i] = CreateFileW(L"NUL", i == 0 ? GENERIC_READ : GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &inherit, OPEN_EXISTING, 0, NULL);
        } else {
            HANDLE src = kind == 2 ? (HANDLE)_get_osfhandle(a->fd[i]) : GetStdHandle(which[i]);
            if (src && src != INVALID_HANDLE_VALUE)
                DuplicateHandle(GetCurrentProcess(), src, GetCurrentProcess(), &std[i], 0, TRUE, DUPLICATE_SAME_ACCESS);
        }
    }

    wchar_t *cmd = NULL;
    size_t len = 0, cap = 0;
    for (int i = 0; argv[i]; i++) {
        wchar_t *w = widen(argv[i]);
        append_arg(&cmd, &len, &cap, w);
        free(w);
    }
    if (!cmd) { cmd = malloc(sizeof(wchar_t)); cmd[0] = 0; }
    wchar_t *app = widen(path);

    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = std[0];
    si.hStdOutput = std[1];
    si.hStdError = std[2];
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessW(app, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    DWORD err = ok ? 0 : GetLastError();
    for (int i = 0; i < 3; i++)
        if (std[i] && std[i] != INVALID_HANDLE_VALUE) CloseHandle(std[i]);
    free(cmd);
    free(app);
    if (!ok) return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ? ENOENT : EACCES;

    CloseHandle(pi.hThread);
    pthread_mutex_lock(&children_lock);
    int slot = -1;
    for (int i = 0; i < MAX_CHILDREN; i++)
        if (!children[i].process) { slot = i; break; }
    if (slot >= 0) { children[slot].pid = (pid_t)pi.dwProcessId; children[slot].process = pi.hProcess; }
    pthread_mutex_unlock(&children_lock);
    if (slot < 0) {   /* too many at once: wait for this one here */
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hProcess);
        return EAGAIN;
    }
    *pid = (pid_t)pi.dwProcessId;
    return 0;
}

pid_t waitpid(pid_t pid, int *status, int options)
{
    (void)options;
    HANDLE process = NULL;
    pthread_mutex_lock(&children_lock);
    for (int i = 0; i < MAX_CHILDREN; i++)
        if (children[i].process && children[i].pid == pid) {
            process = children[i].process;
            children[i].process = NULL;
            break;
        }
    pthread_mutex_unlock(&children_lock);
    if (!process) { errno = ECHILD; return -1; }
    WaitForSingleObject(process, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process, &code);
    CloseHandle(process);
    if (status) *status = (int)((code & 0xff) << 8);
    return pid;
}
#endif /* _WIN32 */
