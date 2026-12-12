/* Building TinyCC (third_party/tinycc, unchanged) to run on TryonOS: it makes x86-64 code in
   PE format with the Microsoft calling convention, the same as UEFI and as our programs, and
   runs it straight from memory. Given to the compiler before each file (-include). */
#define TCC_TARGET_X86_64 1
#define TCC_TARGET_PE 1
#define TCC_IS_NATIVE 1       /* it runs what it compiles, on this same machine */
#define CONFIG_TCCBOOT 1      /* no crash backtraces or bounds checking (they need Unix signals) */
#define CONFIG_TCC_STATIC 1   /* no shared libraries */
#define ONE_SOURCE 1
/* TinyCC opens Windows DLLs only for .def files, which we never give it */
#define LoadLibrary(name) ((void *)0)
#define GetProcAddress(h, name) ((void *)0)
#define TRYONOS_NO_GETOPT 1     /* see unistd.h */
