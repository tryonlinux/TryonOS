/* TryonOS C library: reading folders. */
#ifndef _DIRENT_H
#define _DIRENT_H
struct dirent { char d_name[256]; unsigned char d_type; long long d_ino; };
typedef struct DIR_ DIR;
#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8
DIR *opendir(const char *name);
struct dirent *readdir(DIR *d);
void rewinddir(DIR *d);
int closedir(DIR *d);
#endif
