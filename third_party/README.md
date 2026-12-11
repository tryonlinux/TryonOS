# third_party: other people's code

Downloaded by `make fetch` (tools/fetch.sh), unchanged, each file pinned and checked against
tools/fetch.sha256. Only the licences and notes are kept in git; TryonOS's own code that builds
or uses these lives in `src/`.

| Folder | What | Licence | Used by |
| --- | --- | --- | --- |
| `tinycc/` | TinyCC 0.9.27, the Tiny C Compiler | LGPL 2.1 (`tinycc/COPYING`) | `src/tcc` (tcc) |
| `llm.asm/` | llm.asm's GPU code (commit 4329d9d) | MIT (`llm.asm/LICENSE`) | gpuchat, whisper -gpu |
