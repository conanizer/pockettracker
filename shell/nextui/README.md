# PocketTracker

A music tracker for handhelds — the same tracker as the Android app, built from the same C++.
The sequencer, the sample engine, the DSP and every screen are shared source; only the window,
the audio device and the input come from SDL.

## Controls

| Button | What it does |
|---|---|
| D-pad | Move the cursor |
| A | Edit / confirm / open the thing under the cursor |
| A + D-pad | Change the value under the cursor (left/right = fine, up/down = coarse) |
| B | Back / close |
| A + B | Delete the value under the cursor |
| B + D-pad | Cycle the item under the cursor (chain, phrase, instrument…) |
| A, A | Double-tap to insert a new item |
| R + D-pad | Move between screens — this is how you get everywhere |
| L | Selection and clipboard modifier (L+A cut/paste, L+B+A clone) |
| SELECT | The screen's context action (SELECT+A renames a file in the browser) |
| START | Play / stop |

There is no exit hotkey: quit from **PROJECT → EXIT**. It asks first if the song has unsaved
changes. If the launcher or a flat battery kills the app instead, the work is autosaved and
offered back the next time you start.

## Your files

Everything lives in `PocketTracker/` at the top level of the SD card:

```
PocketTracker/
├── Projects/      your songs (.ptp)
├── Samples/       .wav .mp3 .flac .ogg .opus
├── Soundfonts/    .sf2
├── Themes/        colour themes (.ptt)
├── Presets/       saved instruments, scales, grooves, reverbs and delays
└── Renders/       WAV mixes and stems you bounce
```

The folders are created the first time you launch, so you can pull the card and drop files
straight in. The layout is the same one the Android app uses inside its home folder, so a folder
copied off a phone works as-is.

## If the A and B buttons are swapped

The pak starts with **SETTINGS → ABXY** on **NINTENDO**, which matches the TrimUI's printed labels.
If A and B still act the wrong way round, set it to **XBOX**.

## If something goes wrong

The app's log is `.userdata/tg5040/logs/PocketTracker.txt` on the card, rewritten at every launch.
