/* Botched Sync: posix_spawn for Windows (CreateProcess), just what libzune uses:
 * stdin/stdout/stderr each inherited, sent to /dev/null, or a dup of an fd. */
#ifndef ZUNE_WIN32_SPAWN_H
#define ZUNE_WIN32_SPAWN_H
#include <sys/types.h>

typedef struct {
    int kind[3];   /* 0 = inherit, 1 = /dev/null, 2 = dup of fd[i] */
    int fd[3];
} posix_spawn_file_actions_t;
typedef struct { int unused; } posix_spawnattr_t;

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *actions);
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *actions);
int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *actions, int fd,
                                     const char *path, int oflag, int mode);
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *actions, int fd, int newfd);
int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions,
                const posix_spawnattr_t *attr, char *const argv[], char *const envp[]);
#endif
