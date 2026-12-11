# Doodle Synth

A hand-drawn wavetable synth plugin (VST3) for FL Studio and other DAWs, by TYF.

Draw a waveform, build a 16-frame wavetable, warp it, modulate anything with three point-curve mods,
and run it through a metal phaser, jet flanger, chorus, delay and reverb. Tempo-synced LFOs and mods
follow your DAW's tempo and song position.

## Install (Windows)

1. Open the **Releases** section of this repo and download `DoodleSynth-VST3-Windows.zip` from **latest**.
2. Unzip it. You get a folder called `Doodle Synth.vst3`.
3. Move that folder into `C:\Program Files\Common Files\VST3`.
4. In FL Studio: **Options → Manage plugins → Find installed plugins**, then add **Doodle Synth** from the plugin list.

## Sound engine

- Oscillators read band-limited tables with 4-point interpolation; wavetable changes crossfade instead of stepping
- Every knob is smoothed; filter and gain changes ramp per sample (no zipper noise)
- 12 or 24 dB filter; drive stage runs 4x oversampled
- Feedback-delay-network reverb; delay can lock to the DAW tempo
- No compressor on the output: Volume is a plain gain into a soft ceiling at 0 dBFS
- Mono mode plays one voice at a time, so back-to-back notes never smear

## How it's built

- `Source/Engine.h` — the sound engine (oscillators, wavetables, filter, envelopes, mods, FX)
- `tools/audit/` — test program that measures every knob and the engine's sound quality
- `Source/PluginProcessor.*` — the plugin shell: MIDI, host tempo, saving/loading
- `Source/PluginEditor.*` — shows the faceplate (`ui/index.html`) in a WebView and passes events both ways
- `ui/faceplate.html` — the faceplate page; run `python tools/make_ui.py ui/faceplate.html` after editing it
- Every push to `main` builds the Windows VST3 on GitHub Actions and publishes it as the `latest` release.
