# TryonOS port provenance

Source: https://github.com/taf2/pocket-tts.c
Upstream commit: `d7c7fe975bb88b8cfa1362719223826e74e97aa0`.
Copyright: PocketTTS C contributors; MIT, retained in LICENSE.

TryonOS modifications:
- `ptts.c`: C-library clock and fixed model filename instead of POSIX directory scan.
- `ptts_safetensors.c`: bounded stdio loading rather than mmap; header, tensor range
  and shape bounds before accessing weight data.
- `ptts_flowlm.c`: optional `TRYONOS_VOICE` cancellation hook between generated frames.
- `src/voice/compat.h` outside this directory supplies missing float math adapters.

The CPU inference architecture, SentencePiece tokenizer, FlowLM and Mimi decoder
come from upstream. No Flite code is used. Model weights are fetched separately;
see docs/voice.md for their attribution and the individual voice source licenses.
