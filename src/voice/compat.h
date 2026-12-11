// Float math adapters for the freestanding C library.
#include <math.h>
static inline float expf(float x) { return (float)exp(x); }
static inline float logf(float x) { return (float)log(x); }
static inline float tanhf(float x) { return (float)tanh(x); }
static inline float powf(float x,float y) { return (float)pow(x,y); }
static inline float fmaxf(float x,float y) { return x>y?x:y; }
static inline float fminf(float x,float y) { return x<y?x:y; }
static inline float ceilf(float x) { return (float)ceil(x); }
#define isfinite(x) (!isnan(x) && !isinf(x))
// Abramowitz-Stegun 7.1.26; maximum absolute error about 1.5e-7.
static inline float erff(float x) {
    float sign = x < 0 ? -1 : 1;
    x = fabsf(x);
    float t = 1 / (1 + 0.3275911f*x);
    return sign * (1 - (((((1.061405429f*t - 1.453152027f)*t) + 1.421413741f)*t - 0.284496736f)*t + 0.254829592f)*t*expf(-x*x));
}
