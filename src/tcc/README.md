# src/tcc: tcc, the C compiler on TryonOS

Everything here is TryonOS's own code (MIT, like the rest of TryonOS). It builds TinyCC, the
Tiny C Compiler (Fabrice Bellard and others, LGPL 2.1), into `/bin/tcc/tcc.efi`. TinyCC's own
source isn't here: it's in `third_party/tinycc/`, downloaded unchanged by `make fetch`.

| File | What it is |
| --- | --- |
| `main.c` | the `tcc` program: runs C in memory, or makes `.efi` programs with `-o` |
| `symbols.c` | the functions a program run in memory can call, by name |
| `libc.c`, `include/` | the C library (printf, files, malloc, maths ...) and its headers, plus `tryonos.h` |
| `start.c` | where the `.efi` programs tcc makes begin |
| `host.h`, `config.h` | the settings TinyCC is built with (x86-64 PE code, run on TryonOS) |
| `cross.c` | TinyCC built for the Mac, used by `make` to compile the library `tcc -o` links in, and Lua and awk (`src/lua`, `src/awk`) |
| `README.txt` | goes on the stick as `/bin/tcc/README.txt`: the licence and where the source is |
