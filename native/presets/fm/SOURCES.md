# The ready-made FM patches

The folders here are what the app shows as the read-only FACTORY folder of each FM mode; nothing is
written to the user's folders. The build packs every file here into the app (`embed.cmake`, run by
`native/CMakeLists.txt`): add, remove or rename a file and re-run CMake.

| Folder | What | From | Terms |
|---|---|---|---|
| `6OP/DX7 Factory/` `ROM1A.syx` … `ROM4B.syx` | The DX7's original factory banks, 256 voices | Dave Benson's DX7 page, `sysex.tar` (`rom1a.syx` … `rom4b.syx`), unchanged but for the names | Yamaha's factory sounds, freely shared since the 1980s; no licence is stated |
| `4OP/Arcade YM2151/<kind>/`, `4OP/Genesis YM2612/<kind>/` | Furnace's ready-made OPM (YM2151) and OPN (YM2612 and family) instruments, the `.dmp`, `.opm` and `.tfi` files | Furnace (github.com/tildearrow/furnace, `instruments/` at `5728c5b`), unchanged. Furnace's kinds are merged into six, so no folder is tiny: Bass; Drums (Drums, Percussion); Keys; Strings (Guitar, Strings); Synth (Synth, Effect); Winds (Horn, Wind, Accordion). Furnace keeps the OPM in one folder: its files are sorted into those kinds by name here. Its `tfilib`, TFM Music Maker's library, is `TFM Library`. The OPN's `Drums/Timpani.dmp` is `Timpani 3.dmp` here, beside Percussion's own `Timpani`. Left out: Furnace's `.fui` and `.opni` files (not read here), two files whose names are profanity, and the 25 "(CH3)" and "[2OP…]" files: halves of the OPN's channel-3 trick, where the song gives each operator its own note. The four OPM hi-hats (`Hi-Hat …`, `Perfect Square Wave + Hi-Hat …`) are converted from `.dmp` to `.opm` with the chip's noise switched on at NFRQ 31: a `.dmp` cannot carry the noise, which DefleMask and Furnace switch on from the song | Contributed under Furnace's rule that an instrument be "free of restrictions (may be used in any project)" |
| `2OP/DMXOPL.op2` | DMXOPL's General MIDI set for the OPL3, 175 instruments (128 + drums) | DMXOPL by sneakernets (github.com/sneakernets/DMXOPL, `GENMIDI.op2` at `e83c144`), unchanged | MIT, `LICENSE-DMXOPL.txt` |
