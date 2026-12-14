/* Botched Sync: waitpid for processes started by the Windows posix_spawn. */
#ifndef ZUNE_WIN32_SYS_WAIT_H
#define ZUNE_WIN32_SYS_WAIT_H
#include <sys/types.h>
pid_t waitpid(pid_t pid, int *status, int options);
#define WIFEXITED(s)   1
#define WEXITSTATUS(s) (((s) >> 8) & 0xff)
#define WIFSIGNALED(s) 0
#define WTERMSIG(s)    0
#endif
