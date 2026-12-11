/bin/tcc: the C compiler (type "help tcc")

tcc.efi is TinyCC, the Tiny C Compiler, by Fabrice Bellard and others, built
for TryonOS. TinyCC is free software under the GNU Lesser General Public
License 2.1: LICENSE.txt, next to this file. That licence gives you the right
to its source code, and to change it and rebuild tcc.efi with your changes:

  TinyCC's source:   version 0.9.27, used unchanged, from
                     https://download.savannah.gnu.org/releases/tinycc/tcc-0.9.27.tar.bz2
                     (also bellard.org/tcc and repo.or.cz/tinycc.git)
  How it's built:    TryonOS's source, src/tcc: the C library (libc.c), the
                     headers (include/), the settings (host.h, config.h) and
                     main.c. "make fetch" downloads TinyCC, "make" builds tcc.efi.

TryonOS's own parts of tcc (everything in src/tcc but TinyCC) are under
TryonOS's MIT licence.

lib/      what tcc -o puts into the programs it makes: start.o (where they
          begin) and tryonos.a (the C library and TryonOS's library,
          compiled by TinyCC)
include/  the headers C programs use: stdio.h, stdlib.h, tryonos.h ...
          (stdarg.h, stddef.h, float.h, stdbool.h and varargs.h are
          TinyCC's own)
