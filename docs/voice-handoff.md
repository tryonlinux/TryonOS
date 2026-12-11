# Handoff: Pocket TTS speech output

The voice-chat work is on `feature/voice-chat`, merged into `main` when requested.
It implements speech output only. Do not duplicate the microphone/transcriber work.
The ignored `TODO.md` has the future voice-input integration task.

## Interface to reuse

- Shell: `say TEXT`, `say -voice NAME TEXT`, `say -list`, `say -default NAME`.
- Shared default: `/home/.voice`, plain text containing a stock voice name.
- `chat` and `gpuchat`: `/say`, `/say on`, `/say off`, `/voices`, `/voice NAME`,
  `/voice default`. The implementation is shared in `src/bin/apps/chat.c`.
- Chat sends its final response to the separate EFI `say` process with
  `run_piped("say", options, reply, slen(reply), 0, 0)`; options end in `-stdin`.
  This avoids reusing the LLM's allocator/cache for TTS. Existing confirmation for
  model-requested file writes and command execution remains in place.
- Speech API: `src/voice/voice.h`; PCM playback, text filtering, and cancellation
  are in `src/voice/voice.c`; stock names/default settings in `settings.h`.
- For eventual input, feed reviewed transcription into the same `turn(text)` path.
  Microphone capture and transcription are intentionally not implemented here.

## Build and assets

`make fetch-voice` optionally downloads pinned, SHA-256-verified Pocket TTS weights,
tokenizer and eight stock voice embeddings to ignored `models/pocket-tts/`.
`make HDA=1` builds speech playback. `gpuchat` additionally needs NVIDIA=1 and its
usual llm.asm dependencies. Speech itself runs on the CPU even in gpuchat.
Normal builds do not fetch anything. USB installation includes downloaded speech
assets and the attribution files; the weights/voices are never committed.

MIT C engine: `third_party/pocket-tts`, with LICENSE and TRYONOS.md identifying the
upstream revision and local changes. Model/voice licenses differ: see docs/voice.md,
help credits, installed /bin/apps/say-credits/, and models/pocket-tts/ATTRIBUTION.md.
Cosette and Jean have non-commercial voice sources. Six other stock choices exist.

## Validation and limits

- Full HDA build and separate NVIDIA gpuchat build passed.
- `python3 tests/voice_host.py`: all eight voices generated distinct, non-silent PCM.
- `python3 tests/voice_qemu.py --speak`: settings/default/override cases passed;
  real neural speech returned to the shell and yielded non-silent HD Audio PCM.
- Physical ThinkPad listening/quality/performance still needs testing.
- Synthesis is chunked and can be slow under QEMU; loading and Mimi decoding are
  not currently interruptible. FlowLM frames and playback check Esc/Ctrl+C.
- The host chat harness has pre-existing unresolved `real_name`/`find_program`
  symbols; `make host` was not validated. Its added `run_piped` stub deliberately
  reports EFI child speech unavailable. The real EFI chat builds passed.

Other agent's in-progress Whisper GPU changes on main were kept uncommitted and
must remain separate from this speech-output change.
