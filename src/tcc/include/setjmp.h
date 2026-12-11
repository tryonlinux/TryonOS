/* TryonOS C library: setjmp/longjmp (x86-64, Microsoft calling convention). */
#ifndef _SETJMP_H
#define _SETJMP_H
typedef unsigned long long jmp_buf[32] __attribute__((aligned(16)));
#ifdef __clang__
int tryonos_setjmp(jmp_buf env) __attribute__((returns_twice));
#else
int tryonos_setjmp(jmp_buf env);
#endif
void tryonos_longjmp(jmp_buf env, int value) __attribute__((noreturn));
#define setjmp tryonos_setjmp
#define longjmp tryonos_longjmp
#endif
