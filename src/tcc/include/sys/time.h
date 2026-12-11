#ifndef _SYS_TIME_H
#define _SYS_TIME_H
#include <time.h>
struct timeval { long long tv_sec, tv_usec; };
int gettimeofday(struct timeval *tv, void *tz);
#endif
