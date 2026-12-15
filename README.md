# Schnusky Perfect Pitch

Native OBS Studio voice filter that snaps a singing voice to the notes of a scale in real time, from the hard-snap "retro 1998" stepped sound to gentle correction. Part of SchnuskySoft.

Status: milestone 1 (Retro engine, fixed key and scale) implemented, not released yet. See [`docs/specs.md`](docs/specs.md) (in Spanish).

Sibling of [Schnusky Natural Pitch](https://github.com/hjmeneses/schnusky-natural-pitch), whose pitch detector and voicing detector it reuses.

## Controls

| Control | What it does |
|---|---|
| Preset | Retro 1998 (instant jumps, 10 cents of flicker, fully wet) or Custom |
| Key, Scale | The notes the voice may land on: major, natural and harmonic minor, both pentatonics, chromatic or a custom set of notes |
| Retune speed | 0 ms jumps instantly between notes (the robotic steps); higher values glide |
| Flicker | Hysteresis between neighbouring notes, in cents |
| Mix | Corrected against dry voice |
| Max latency | Read only; about 27 ms with the default lowest pitch of 70 Hz |

Only vowels and nasals are corrected; S, F, T, K, breaths and silence pass untouched (Advanced can turn that off).

## Testing without OBS

```
cmake -S tests -B build_tests && cmake --build build_tests --config Release
ctest --test-dir build_tests -C Release
build_tests/Release/offline-render in.wav out.wav --key A --scale minor
```

`offline-render` prints how far the voiced parts of the input and of the output are from the nearest note of the scale, in cents.

## License

MIT
