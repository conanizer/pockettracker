# PocketTracker — Feature Overview

Everything you can do with PocketTracker.

---

## Making Music

- Write melodies and rhythms in a 16-step phrase editor, chain phrases into longer patterns, arrange everything in an 8-track song
- Controls built for a D-pad and a few buttons: modifier combos, fast editing with A+direction for value changes, key repeat for scrolling through values quickly
- Transpose phrases per chain slot — sequence the same phrase in different keys
- Select cells, rows, or entire screens and copy, cut, paste, or delete them
- Fill a phrase from one cell: repeat it every 2nd, 3rd, 4th, 6th or 8th row, spread it as an even (Euclidean) rhythm, scatter it at random, roll random notes inside the scale, or ramp a value from one row to another
- Set swing and shuffle per track or globally with groove patterns, written as a tick length per phrase step, counted 24, 48 or 96 to the quarter note. Start from the built-in list — straight, the twelve classic swing settings a drum machine offers, triplets, half and double time — or bend a pair yourself with the quantize aid, which moves one step and its partner the other way so the bar line stays put, and reads back the swing as a percentage. Save your own to `PocketTracker/Presets/Grooves` as files you can rename, edit and carry between devices
- Build up to 16 scales per project by switching each of the twelve notes on or off, and set the song's key. A track using a scale plays only the notes in it: anything out of the scale is moved to the nearest note that is in, both as you type and as the song plays, so a phrase written before you chose the scale falls into it. The scale screen marks the note being heard; sliced instruments are left alone, and any instrument can be taken out of transposition entirely with its TSP switch
- Start from 38 built-in scales — the modes, the pentatonics, the bebop and diminished scales, and a set of Japanese and Indian ones — and save your own to `PocketTracker/Presets/Scales` as files you can rename, edit and carry between devices
- Set the tempo by feel: RIGHT from the tempo value on the PROJECT screen reaches a TAP button — press A in time and the number follows your taps
- Metronome: a click on every beat while the song plays, with its own volume (SETTINGS → METRONOME). It is there to play along to and is never written into an export
- 256 phrases, 256 chains, 8 tracks, 128 grooves
- Use HOP to jump between phrases mid-sequence — create odd time signatures and generative loops
- Every track runs its own column of the song at its own pace: all 8 start together, then each moves on as soon as its own chain ends, so a 2-row chain beside a 16-row one loops eight times instead of waiting. A `>` marker on the song, chain and phrase screens shows where each track has got to
- Keep several sketches in one project: a track plays down its column until it hits an empty cell, then loops the run of cells it is in. A song row left empty on all 8 tracks therefore splits the arrangement into parts that never play into one another — park an idea further down the song and it stays isolated until you start it. Nothing waits for anybody, so parts of different lengths drift apart; a track that should go quiet for a few bars and come back in step needs a chain of empty phrases there rather than a gap
- Queue a jump while the song plays: L+START on a song row moves every track there as its current chain ends (pressed twice, at the end of the phrase), and the song carries on down from it; a blinking marker shows the row waiting
- LIVE mode (B+LEFT/RIGHT on the song screen): the song grid becomes a scene launcher. START queues the chain under the cursor to start when that channel's current chain ends, pressed again to start at the next bar instead; a launched chain repeats until you queue something else. L+START launches the whole row as one scene, R+START silences a single channel, and a blinking marker shows what is waiting

## Sequence Effects

Write these into any phrase step to shape how a note plays:

- **Arpeggio** — cycle through note intervals automatically (up, down, ping-pong, random)
- **Chord** — play a note as a four-note chord: 16 chords, with inversions and drop / spread layouts, played together or strummed; a table can change the chord note by note
- **Volume** — ramp volume within a step
- **Pan** — set a note's stereo position; the next note reverts to the instrument pan
- **Kill** — stop the note, immediately or after a set number of ticks
- **Note off** — an OFF in the note column lets the note go through its envelope's release
- **Retrigger** — stutter the sample with optional volume ramp
- **Playback direction** — play a sampler note backward or forward; flip it live to "scratch"
- **Pitch slide** — glide to the next note (portamento)
- **Legato** — the next note carries on the one still sounding instead of starting over, jumping or gliding to its pitch: the slide of a mono synth, on samples, SoundFonts, synths and external gear alike
- **Pitch bend** — continuous pitch movement up or down
- **Vibrato** — wobble pitch at standard or extreme depth
- **Pitch offset** — transpose a note by a fixed number of semitones (never affects slice index)
- **Slice index** — jump straight to a specific slice (works even when slice mode is off)
- **Latency** — push a note's trigger forward by N ticks
- **Reverb / delay send** — send a single note to the reverb or delay bus, independent of the instrument
- **Filter cutoff / resonance** — move the instrument's own filter from a phrase step, on that note only;
  the same two cells work in a table, so a filter envelope can be written once per instrument
- **Low-pass / high-pass / band-pass** — switch a filter *on* from a phrase step or a table row, at the
  cutoff you name, on any instrument; all three can be swept with the automation pair
- **Overdrive · bit crush · downsample** — the instrument's three dirt controls, written per note
- **Fine tune** — the cents between the semitones, a semitone either way; it retunes a note that is
  already playing, so a sweep of it is a glide
- **Transpose multiplier** — set per step how far the chain and project transposes move a note: as
  usual, further, not at all, or the opposite way, so one phrase can be reused across chains
- **EQ (per note / mixer)** — apply an EQ preset to one note, or automate the master EQ across the song
- **Chance** — probability gate: set odds the note actually plays
- **Nth pass** — play a row only on some repeats of its phrase: every second time, the fourth time
  of four, or once and never again
- **Randomize** — randomize any other FX value on the fly
- **Instrument per note** — play a note on another instrument from an FX cell; with Randomize beside it,
  each note picks an instrument at random
- **Table override** — switch which table an instrument follows
- **Groove assign** — set groove pattern per track from a phrase step
- **Scale (track / global)** — move one track, or all eight, onto one of the project's scales and a key
- **Tick rate** — control how fast the instrument table advances, per FX column
- **Three table playheads** — each of a table's FX columns runs at its own speed and loops on its own,
  so one table can drive cross-rhythms
- **Effect automation** — mark a start and a finish step and the value between them glides, on a
  choice of curve; the span may cross into a later phrase of the same chain. Volume, pan, the two
  sends, both faders, the filter and the vibrato all fade this way — and so do the two EQ effects,
  which slide the *contents* of one EQ preset into another rather than stepping between preset numbers
- **Track and master faders** — move a mixer fader from a phrase step; the move persists as the song
  plays on, and stopping restores what the mixer had

## Instrument Tables

Each instrument has its own 16-row mini-sequencer. It loops continuously while the note plays and lets you automate volume, pitch, and effects row by row — great for programmed arpeggios, tremolo, and rhythmic gating without using up phrase FX slots.

- EQ per note and master EQ from a table row, alongside the filter cells
- Hand a note on to another instrument from a table row — that instrument brings its own table, so one hand-off can lead to another; at one row per trigger a column of them rotates through instruments
- Effect automation in a table too — mark a start and a finish **row** and the value between them glides; HOP steers the fade, so a looped section can restart or continue it

## Instruments

- **Sampler**: load any WAV, MP3, FLAC, OGG, Opus or M4A file (mono or stereo); set root note, detune, volume, pan
- **SoundFont**: load SF2 and SF3 files; edit envelope (attack, decay, sustain, release), filter cutoff and resonance
- Only the chosen sound is loaded out of a SoundFont, not the bank around it — SF2 and SF3 alike, so banks of hundreds of megabytes are usable; the list of sounds inside a file opens instantly
- **MACRO**: a synth with 47 models (analog waves, FM, vowels, strings, drums, noise), based on Braids; TIMBRE and COLOR set per instrument, per note (`TMB`, `CLR`) or by a mod slot
- **External**: plays notes on a MIDI device
- Loop modes: no loop, forward loop, ping-pong loop
- Reverse playback
- Non-destructive start and end point trimming
- **FM synthesizer**: plays DX7 patches (6 operators), DX21 / DX27 / DX100 / TX81Z and OPM / OPN / OPL3 patches (4 operators) and OPL patches (2 operators) from their own files — `.syx`, `.opm`, `.tfi`, `.dmp`, `.sbi`, `.ibk`, `.op2`, `.wopl` — through the instrument's own filter, envelopes, tables and chords; chip patches run on their chip's own envelopes (the OPN's SSG-EG too), the OPM's noise and LFO, the OPL's rhythm-mode drums, and DMX's two-voice instruments; a DX7 patch answers velocity as a DX7 does; BRIGHT and ENV turn any patch brighter or darker, shorter or longer; ready-made patches for each mode: the DX7's factory banks, Furnace's OPM and OPN instruments and DMXOPL's General MIDI set
- Per-instrument real-time effects: low/high/band-pass and notch filter, a raw, growling low-pass and a soft ladder low-pass, 3-band EQ, overdrive, bitcrusher, sample rate reduction (Lo-Fi)
- 4 modulation slots per instrument: envelopes (AHD and ADSR, each linear, gently curved like an analog synth, or sharply curved), LFO (swinging both ways, only up or only down) key tracking and velocity, targeting volume, pitch, filter, pan and more — or the amount or speed of any other slot
- Save and load instruments as preset files (.pti) — bundles all parameters, table, and modulation settings together

## Sample Editor

- Waveform display with zoom and selection
- Stereo source mode: use the left channel, right channel, both stereo, or averaged mono — without modifying the file
- Non-destructive editing: crop, copy, cut, paste within the waveform
- Reverse, normalize, fade in, fade out, silence a selection
- Undo last destructive operation
- Save at the sample's own bit depth or lower — 32, 24, 16 or 8-bit WAV
- Apply effects permanently: overdrive, bitcrusher, 3-band EQ, OTT compressor, dust (vinyl noise/wear)
- Read the sample's own tempo off the header — the BPM it plays at for the bar count on the DURATION row
- Pitch-shift to match a BPM target without changing length (repitch)
- Time-stretch to match a BPM target without changing pitch — Akai SOLA algorithm (same "jungle chop" character as the S950/S1000)
- Hear a repitch or a stretch before applying it; the stretch has its own target tempo, pitch and grain size
- Auto-detect transients to place slice markers, or divide into equal slices
- Place slices by hand — drag any boundary, delete one, or press START and tap A on every hit to chop by ear. A sample that already carries slices opens on them, ready to edit
- Slice markers embedded in the WAV cue chunk — compatible with M8, Blackbox, Reaper, Logic
- Export all slices as separate WAV files (CHOP)
- Assign slice playback mode on the instrument: trigger individual slices by note, play from slice to end, or standard pitch mode

## Resampling

Record what's currently playing in the sequencer into a new sample — capture a phrase or a whole section and resample it into an instrument slot.

## Mixing & Effects

- Mixer screen: volume for each of the 8 tracks and the master, plus send amounts to reverb and delay
- Mute and solo any track from the song or mixer screen, on the cursor or across a selection — the chord latches or stays momentary depending on which button you release first
- The same chord works on the REV and DEL return strips: mute a send to drop it out of the mix, or solo one to hear the reverb or delay on its own while the tracks go on feeding it
- Switch a phrase or table command off without deleting it (R+B), held or latched like a mute; it is saved with the song
- True dBFS peak meters per track
- Two send effects: a reverb and a stereo delay, fed before the instrument's volume and the track fader, so a part can be heard through the reverb alone
- Reverb room size and decay set separately — a small room can ring long, a big one die fast
- Reverb character: pre-delay, stereo width and tail modulation — with built-in presets that set the whole section at once
- Delay character: ping-pong repeats, repeat tone and tape wobble — with built-in presets that set all three at once
- Save a reverb or a delay you have dialled in as a preset file, and load it into any other project
- Every preset row — scales, grooves, reverbs, delays and themes — steps through its folder, the built-in presets and your own together, and offers to save first when a step would lose changes no file holds
- Push the delay's feedback past `E0` and it self-oscillates — the repeats bloom into a steady singing tone that carries on after the input stops
- Write the delay time from a phrase or a table with `TIM`, and fade it with AUS/AUF — the repeats bend in pitch as the time moves, like a tape delay
- Route delay output into the reverb — wet delay signal feeds the reverb input with no extra latency
- Reverb and delay each have their own 3-band EQ
- Master bus: OTT 3-band compressor or DUST (lofi/vinyl texture) — switchable, with wet/dry depth control — followed by a soft peak limiter
- Per-instrument EQ also accessible from the instrument screen
- On Windows, play through an ASIO driver for low-latency sound from an audio interface (SETTINGS → AUDIO OUT)
- On handhelds, a USB sound card plays the sound while it is plugged in, and the built-in output takes over again when it is pulled out

## MIDI

- Sequence outside gear: an EXTERNAL instrument sends its notes to a MIDI device, with its own channel, bank, program, note length and four controller slots
- Send program changes, pitch bends and controller values from a phrase step; the volume and pan commands reach the device as their standard controllers, and slides, bends, vibrato and fine tune as pitch bend
- Send a MIDI clock with start and stop, so other gear follows the tempo, and nudge the timing in milliseconds — or let the app work the offset out
- Follow another device's MIDI clock — its tempo alone, or its start, stop and song position too — with the song's own tempo kept
- Play any instrument from a MIDI keyboard, one note at a time or as chords spread over up to 8 tracks, with or without velocity
- Be played by another sequencer, a second PocketTracker included: the pitch wheel bends the notes as far as the sender says, a program change picks the instrument a channel plays, and each channel keeps its volume, pan, filter and sends
- Play a second PocketTracker like more tracks of the first: a phrase's send, filter, drive, crush and loop commands act on the other copy's notes as on the app's own
- Map a controller's knobs and faders to the mixer, the reverb, the delay, the master effects and instrument settings: hold R on a value and turn the knob, or edit the list by hand
- A device is found by itself and reconnected when it is plugged back in

## Export

- Export the full song mix as a stereo WAV file
- Export each track as a separate stereo WAV stem, with reverb and delay send returns rendered alongside
- Choose which song rows go into the file, and how many times they are played into it — R+UP/DOWN steps the range from one part of the song to the next, so one sketch out of several exports on its own. A repeat is played through again in the same pass, so reverb tails and delay repeats carry across the join
- Offline render: same DSP chain as real-time playback, sample-accurate

## File Management

- Built-in file browser: navigate folders, sort files, preview samples before loading
- Convert video files to samples — extract the audio track (`.mp4`, `.mkv`, `.webm`, `.3gp`, `.mov`) to a WAV right in the file browser, with a preview before converting
- Rename files (SELECT+A to enter rename with on-screen QWERTY)
- Delete files and folders (SELECT+B with confirmation)
- On-screen QWERTY keyboard for naming projects and files
- Collect a song and every file it plays into one folder under `Songs/`, to move it to another device or share it
- Load a project while the sequencer is running — the new song takes over from its first row, so you
  can switch material mid-set
- Slow loads show progress and can be stopped with B — large compressed soundfonts and long samples
  report how far along they are; quick loads show nothing
- Projects saved as .ptp files in `Projects/`, inside PocketTracker's home folder
- Instruments saved as .pti files in `Presets/Instruments/`
- Samples stored wherever you put them; paths stored in the project
- File move — move files and folders to a different location from within the browser

## Look & Feel

- Theme editor: full RGB palette for every UI color; save and load themes as .ptt files
- Random palettes that keep every text readable, by colour scheme (monochrome, complementary, triadic…) and tone (dark, light, OLED black), keeping the colours you hold
- Several built-in themes to start from
- Three interface fonts, and the app's words in capitals, small letters or Title case; a name too long for its field scrolls while the cursor is on it
- The top panel shows an octascope (one scope per active track), a full octascope (all 8 track scopes forced on), a spectrum with peak hold, nothing — or hints

## Controls

- Help on SELECT: a tap opens a page about the cell under the cursor and every control it has
- Hints (SETTINGS → TOP PANEL → HINTS): the top panel names the cell under the cursor and its controls, and while L, R or B is held, what that button does on this screen
- Hold A on a frequency or a time — a filter, an LFO, an envelope, the reverb and delay, TIC, a groove step — to read it in Hz or ms in the top panel; on CRUSH, the bits left, and on DWNSMPL, the rate
- One-handed play (SETTINGS → ONE HAND): a button held alone stays down until pressed again, so every combination can be played one button at a time
- Instrument picker: tap A on a phrase step's instrument to choose from a list of every instrument by name
- Effect picker: hold A on an FX type to browse the commands grouped by what they act on, reading what each one does before you let go
- Song-relative navigation, on by default: B+D-pad walks the arrangement instead of the 00–FF pools, so the chain and phrase on screen are always the ones the song plays (SETTINGS → NAV = POOL restores the old behaviour)
- Full physical button support (tested on Miyoo Flip and Ayaneo Pocket Air Mini)
- Change which key or controller button does what in SETTINGS > BTN REMAP, or by hand in `config.json`, which also sets how fast a held direction repeats
- Touch layout: virtual buttons in portrait orientation
- Virtual button clicks: choose a sound and volume
- Haptic feedback on button press (toggle on/off)
- Auto-detects physical vs touchscreen device on launch
- Android: a playing song keeps playing when you switch apps or turn the screen off, with Stop in the notification
