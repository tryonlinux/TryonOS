/* TryonOS C library: what system() returns is the command's exit status. */
#ifndef _SYS_WAIT_H
#define _SYS_WAIT_H
#define WIFEXITED(s) 1
#define WEXITSTATUS(s) ((s) & 0xff)
#define WIFSIGNALED(s) 0
#define WTERMSIG(s) 0
#endif
