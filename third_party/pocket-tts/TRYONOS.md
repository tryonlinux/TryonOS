# TryonOS port provenance

Source: https://github.com/taf2/pocket-tts.c
Upstream commit: `d7c7fe975bb88b8cfa1362719223826e74e97aa0`.
Copyright: PocketTTS C contributors; MIT, retained in LICENSE.

TryonOS modifications:
- `ptts.c`: C-library clock and fixed model filename instead of POSIX directory scan.
- `ptts_safetensors.c`: bounded stdio loading rather than mmap; header, tensor range
  and shape bounds before accessing weight data.
- `ptts_flowlm.c`: optional `TRYONOS_VOICE` cancellation hook between generated frames.
- `ptts.c`, `ptts_internal.h`, `ptts.h`: the FlowLM and Mimi networks and each voice's
  conditioning are built once and kept in the context (freed by `ptts_free`) instead of
  rebuilt for every sentence; `ptts_prepare` builds them ahead of time, one part at a time.
- `ptts_safetensors.c`: with `TRYONOS_VOICE`, takes a file already read into memory by
  TryonOS's voice loader (`voice_take_preloaded`), so the weights can be read in slices
  in the background.
- `src/voice/compat.h` outside this directory supplies missing float math adapters.

The CPU inference architecture, SentencePiece tokenizer, FlowLM and Mimi decoder
come from upstream. No Flite code is used. Model weights are fetched separately;
see docs/voice.md for their attribution and the individual voice source licenses.

## Fast kernels (ptts_kernels.c)
Under `TRYONOS_VOICE`, `ptts_linear_forward`, `ptts_conv1d_forward` and
`ptts_convtr1d_forward` hand their work to `src/voice/fast.c`, which spreads it over every
core (TryonOS's `parallel()`) and uses AVX2/FMA when the CPU has it. Same sums, regrouped
for vectors: output is not byte-identical to upstream but transcribes the same. On a Mac
(x86_64 build under Rosetta) a 7.2 s sentence went from 15.8 s to 3.2 s.
