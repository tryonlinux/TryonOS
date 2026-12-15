# Neural speech on TryonOS

`say` runs Kyutai Pocket TTS locally on the CPU. When `voiced` is running (it keeps the
voice loaded; `config` can start it with TryonOS), `chat` and `gpuchat` speak each sentence
of a reply while the next one is still being written. Without it they send the whole reply
to `say` through an in-memory pipe at the end, keeping the conversation model loaded while
the separate speech program owns and frees its inference memory.
`bible`, `texty` and `tvim` read aloud through `voiced` too (starting it if needed), with
`src/readaloud.c`: bible a verse at a time (`r` for the chapter, `R` on and on), the editors
a sentence at a time from the cursor (texty Ctrl+R, tvim F6 or `:say`). What's being heard is
shown (the service's `heard` tells them how far playback has got).
No cloud service, Python runtime, CUDA runtime or Linux subsystem is needed on
TryonOS. The CPU port is experimental; expect pauses during synthesis, especially
under QEMU. GPU acceleration of the speech model is not implemented.

## Setup and controls

```sh
make fetch            # yes to "Say voice" (or make fetch-voice for just the voice)
make PROFILE=thinkpad # HD Audio (HDA=1) and the NVIDIA build; or set it in config.mk
make usb USB=/Volumes/YOUR_STICK
```

Sound needs the HD Audio driver (`HDA=1`, part of `PROFILE=thinkpad`); the plain PC build
only has the PC speaker. For gpuchat, fetch the NVIDIA and llm.asm parts as described in the
main README. The speech weights and eight
voice embeddings live in `models/pocket-tts/`, are pinned and SHA-256 checked, and
are copied by the USB installation recipe. They remain excluded from Git.

```text
say -list
say -default marius
say Hello from TryonOS
say -voice alba Hello in another voice
```

`/home/.voice` stores one stock voice name. An absent setting uses `alba`; an invalid
setting warns and falls back to `alba`. An unavailable voice reports a setup error.
One-off overrides do not change this file.

Inside either `chat` or `gpuchat`:

```text
/say on
/voices
/voice fantine
/voice default
/say off
/say
```

`/say` reads the last reply; `/say on` reads future replies automatically. `/voice`
changes only this chat session; `/voice default` restores the shared saved setting.
Speech is off by default. Thinking, tool markup and fenced code are excluded.
Esc/Space/Ctrl+C cancels during FlowLM frame generation or audio playback; model loading
and Mimi decoding are not yet interruptible. Synthesis uses bounded text chunks,
then plays 24 kHz mono audio through the 48 kHz stereo HD Audio service.

Voice input is the ThinkPad build's built-in microphones (`rec`, `micd`) and hey paddy
(`wake`, `help wake`), which writes down what you say with `whisper` and speaks the answer
through the voice service here, a sentence at a time.

## Voices and attribution

All eight stock embeddings from the pinned model revision are included by the
fetch script. Voice sources and licenses are documented by
[Kyutai](https://huggingface.co/kyutai/tts-voices/blob/main/README.md).

| Voice | Source | Source license |
| --- | --- | --- |
| alba | Alba MacKenna, casual voice | CC BY 4.0 |
| azelma | VCTK, p303 | CC BY 4.0 |
| eponine | VCTK, p262 | CC BY 4.0 |
| fantine | VCTK, p244 | CC BY 4.0 |
| javert | Unmute voice donation, Butter | CC0 |
| marius | Unmute voice donation, Selfie | CC0 |
| cosette | Expresso, ex04 | CC BY-NC 4.0 — non-commercial |
| jean | EARS, p010 | CC BY-NC 4.0 — non-commercial |

Model: [Kyutai Pocket TTS without voice cloning](https://huggingface.co/kyutai/pocket-tts-without-voice-cloning/tree/d4fdd22ae8c8e1cb3634e150ebeff1dab2d16df3),
revision `d4fdd22ae8c8e1cb3634e150ebeff1dab2d16df3`, CC BY 4.0 per its model card.
Weights and voice embeddings are unmodified. The inference code is adapted from
[taf2/pocket-tts.c](https://github.com/taf2/pocket-tts.c), MIT; see the vendored
[license](../third_party/pocket-tts/LICENSE) and [port notes](../third_party/pocket-tts/TRYONOS.md).
The model/voice licenses are separate from the engine's MIT license.

## Validation

```sh
python3 tests/voice_host.py          # generate and check all eight stock voices
python3 tests/voice_qemu.py          # disposable VM: selection and saved settings
python3 tests/voice_qemu.py --speak  # also attempt neural synthesis and capture audio
```

QEMU testing uses a separate disk directory and captures WAV output. Physical
ThinkPad playback, speech quality, and performance still need hardware validation.
