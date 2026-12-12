/* TryonOS C library: maths (double). */
#ifndef _MATH_H
#define _MATH_H
#define M_PI 3.14159265358979323846
#define M_E 2.7182818284590452354
#define M_SQRT2 1.41421356237309504880
#define HUGE_VAL (1e300 * 1e300)
#define INFINITY (1e300f * 1e300f)
#define NAN (0.0f / 0.0f)
double sqrt(double x); double pow(double x, double y); double exp(double x); double log(double x);
double log10(double x); double log2(double x); double sin(double x); double cos(double x);
double tan(double x); double asin(double x); double acos(double x); double atan(double x);
double atan2(double y, double x); double sinh(double x); double cosh(double x); double tanh(double x);
double floor(double x); double ceil(double x); double round(double x); double trunc(double x);
double fabs(double x); double fmod(double x, double y); double ldexp(double x, int e);
double frexp(double x, int *e); double modf(double x, double *ip); double hypot(double x, double y);
float sqrtf(float x); float sinf(float x); float cosf(float x); float fabsf(float x); float floorf(float x);
int isnan(double x); int isinf(double x);
#define signbit(x) (__builtin_signbit_tryonos((double)(x)))
static inline int __builtin_signbit_tryonos(double x) { union { double d; unsigned long long u; } v; v.d = x; return (int)(v.u >> 63); }
#define isfinite(x) (!isnan(x) && !isinf(x))
#endif
