# Changes to MSFA in this copy

From google/music-synthesizer-for-android `f67d41d`, `app/src/main/jni/` — the DX7 voice's parts only (no
synth unit, no filters, no Android glue). Apache-2.0, `COPYING`. The voice itself is ours, in
`synths/fm.cpp`.

Changed, each marked in the file:

- Every file is in `namespace msfa`, and the NEON kernel is file-local rather than `extern "C"`, so a
  second copy can be linked beside this one.
- `synth.h` — `std::min` / `std::max` in place of the file's own, which a modern standard library makes
  ambiguous under `using namespace std`; no memory barrier (unused; its `#warning` stops MSVC).
- `fm_core` — no state of its own (the two buses are the caller's), 50 algorithms in place of 32 (the
  four- and two-operator chips' after the DX7's), a waveform per operator, `carrier()`, and a second
  feedback loop (two OPL voices in one patch).
- `fm_op_kernel` — `compute_wave`: the OPL's and the TX81Z's other waveforms, with or without an input
  and feedback.
- `fm_op_kernel`, `fm_core` — `compute_noise`: the OPM's noise (a shift register stepped once a cycle),
  with its state in `FmOpParams::noise`.
- `fm_op_kernel`, `fm_core` — `compute_gains`: an operator with a gain per sample and phase restarts
  (`FmOpParams::gains`, `phase_resets`), for a chip's SSG-EG; `wave_at`, one waveform's value.
- `env.h` — `level()` and `settled()`, so the voice can tell when a note has ended; `env`, `pitchenv` —
  a speed that multiplies every rate (the instrument's ENV knob).
- `lfo`, `pitchenv` — the sample rate per instance instead of one static for the program; the LFO starts
  from a known phase and random state, so a render repeats.
- `dx7_scaling.{h,cc}` — the scaling functions of `dx7note.cc`, without the voice class.
- Not copied: `dx7note.h`, `patch.{h,cc}`, `freqlut`, `controllers.h`, `module.h`, `aligned_buf.h`.
