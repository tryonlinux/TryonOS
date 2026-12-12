/* Lua on TryonOS: included before each of Lua's files (see the Makefile). tcc targets PE, so it
   says _WIN32; TryonOS isn't Windows, and Lua's plain C choices suit it. io.popen works through
   the C library's popen (a TryonOS command's output, or its input). */
#undef _WIN32                   /* (not _WIN64: tcc's stdarg.h needs it) */
#include <stdio.h>
#define l_popen(L,c,m)          ((void)(L), fflush(NULL), popen(c,m))
#define l_pclose(L,file)        ((void)(L), pclose(file))
#define l_checkmodep(m)         (((m)[0] == 'r' || (m)[0] == 'w') && (m)[1] == '\0')
#define lua_stdin_is_tty()      1
