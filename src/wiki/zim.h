// ZIM files: Kiwix's offline Wikipedia (and other sites) in one file (src/wiki/zim.c).
//
// A ZIM file is a header, a sorted directory of entries (each a namespace letter and a path:
// "C/Ray_Charles"), and clusters of blobs, mostly zstd-compressed. An entry is an article, a
// picture ... or a redirect to another entry. "X/listing/titleOrdered/v1" lists the articles
// in title order, for searching. Format: https://wiki.openzim.org/wiki/ZIM_file_format
#ifndef ZIM_H
#define ZIM_H
#include "../lib.h"

typedef struct {
    u32 index;
    char ns;                    // 'C' content, 'M' metadata, 'W' well-known, 'X' indexes
    int redirect;               // the entry this one points to, or -1
    u32 cluster, blob;
    char mime[64];
    char path[300], title[300]; // title is the path when the file gives none
} ZimEntry;

typedef struct Zim Zim;
Zim *zim_open(const char *path);         // a full path ("/data/wikipedia/x.zim"); 0 if it isn't one
void zim_close(Zim *z);
const char *zim_error(void);             // why the last zim_open or zim_get failed
u32 zim_entries(Zim *z);
int zim_entry(Zim *z, u32 i, ZimEntry *e);          // 1 if read
int zim_find(Zim *z, char ns, const char *path);    // the entry's index, or -1
int zim_resolve(Zim *z, int i);                     // after any redirects, or -1
int zim_main_page(Zim *z);                          // -1 if none
// An entry's bytes (redirects followed): valid until the next zim_get. 0 if it can't be read.
const u8 *zim_get(Zim *z, int i, u32 *len, ZimEntry *e);
// A metadata value ("Title", "Description" ...) into out; 1 if there.
int zim_meta(Zim *z, const char *name, char *out, int max);
// Articles in title order
u32 zim_titles(Zim *z);
int zim_title_entry(Zim *z, u32 k);                 // the k-th article's entry index
u32 zim_title_find(Zim *z, const char *prefix);     // the first k whose title is >= prefix

#endif
