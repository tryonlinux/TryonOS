/* TryonOS C library: assert. */
#undef assert
#ifdef NDEBUG
#define assert(x) ((void)0)
#else
void tryonos_assert(const char *what, const char *file, int line) __attribute__((noreturn));
#define assert(x) ((x) ? (void)0 : tryonos_assert(#x, __FILE__, __LINE__))
#endif
