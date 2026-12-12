#!/usr/bin/env python3
# awk_proctab.py maketab.c awkgram.tab.h > proctab.c
# Does what awk's own maketab program does (the tables awk's interpreter runs from: which C
# function handles each token, and each token's name), but reads maketab.c's table as text
# instead of compiling and running it on the Mac.
import re
import sys

maketab, header = open(sys.argv[1]).read(), open(sys.argv[2]).read()
proc = re.search(r'proc\[\]\s*=\s*\{(.*?)\n\};', maketab, re.S).group(1)
funcs = dict(re.findall(r'\{\s*([A-Z0-9_]+),\s*"(\w+)"', proc))

tokens = {}
for name, num in re.findall(r'^\s*([A-Z_][A-Z0-9_]*)\s*=\s*(\d+),?', header, re.M):
    tokens.setdefault(name, int(num))
first, last = tokens['FIRSTTOKEN'], tokens['LASTTOKEN']
size = last - first + 1
names = [''] * size
for name, num in tokens.items():
    if first <= num <= last:
        names[num - first] = name

out = ['#include <stdio.h>', '#include "awk.h"', '#include "awkgram.tab.h"', '',
       'static const char * const printname[%d] = {' % size]
out += ['\t"%s",\t/* %d */' % (n, first + i) for i, n in enumerate(names)]
out += ['};', '', '', 'Cell *(*proctab[%d])(Node **, int) = {' % size]
out += ['\t%s,\t/* %s */' % (funcs.get(n, 'nullproc'), n) for n in names]
out += ['};', '',
        'const char *tokname(int n)', '{', '\tstatic char buf[100];', '',
        '\tif (n < FIRSTTOKEN || n > LASTTOKEN) {',
        '\t\tsnprintf(buf, sizeof(buf), "token %d", n);', '\t\treturn buf;', '\t}',
        '\treturn printname[n-FIRSTTOKEN];', '}']
print('\n'.join(out))
