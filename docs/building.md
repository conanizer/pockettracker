# Building PocketTracker from source

The engine, the sequencer and the whole UI are portable C++17 under `native/`. Each platform adds a
thin shell around them — Android through Gradle and the NDK, everything else through CMake in
`shell/`. There is no platform-specific engine and no platform-specific UI; the same code produces the
same 640×480 design and the same sound everywhere.

The version number lives in exactly one place: `versionName` in `app/build.gradle.kts`.
`shell/CMakeLists.txt` parses it out of that file, so the desktop and handheld builds cannot drift
from the Android one.

---

## Android

A standard Android + NDK project — the native side builds via CMake as part of the normal Gradle
build.

1. Clone the repo and open it in a recent **Android Studio**.
2. Let Gradle sync; it provisions the SDK and the pinned **NDK `27.0.12077973`**.
3. Run the **app** configuration on a device or emulator, or build an APK with `./gradlew assembleDebug`.

Debug builds need no signing setup — release builds fall back to the debug key when
`keystore.properties` is absent.

---

## Linux / Windows desktop

Needs CMake and a C++17 compiler. SDL2 is used from the system if present, and built from the copy in
`native/vendor/SDL2` if not (on Linux without Wayland — install the system's SDL2 for that).

```bash
cmake -S shell -B shell/build -DCMAKE_BUILD_TYPE=Release
cmake --build shell/build
```

### VST3 instruments (Linux desktop, optional)

A desktop Linux build can host VST3 instrument plug-ins in the instrument editor (TYPE = VST3:
LOAD picks a plug-in, PARAMS edits its parameters and arms one for `AUS`/`AUF` automation, GUI opens
the plug-in's own window). It is off by default because it needs the Steinberg VST3 SDK:

```bash
cmake -S shell -B shell/build -DCMAKE_BUILD_TYPE=Release -DPT_VST3=ON \
      -DVST3_SDK_DIR=/path/to/vst3sdk
cmake --build shell/build
```

`VST3_SDK_DIR` defaults to `$VST3_SDK_DIR` or `~/vst3sdk`. The SDK's own sources are compiled into the
app; nothing is linked from a prebuilt archive. Android and handheld builds never enable it, and the
TYPE cell does not offer VST3 there.

### Terminal UI (Linux desktop, optional)

The terminal frontend draws ASCII labels and values using ANSI cursor movement and reverse video.
Use a terminal of at least 80×24, preferably 100×32 or larger. For waveforms and graphics, run
with `PT_TUI_BLOCKS=1` to use truecolor half-blocks instead.

```bash
cmake -S shell -B shell/build-tui-plain -DCMAKE_BUILD_TYPE=Release -DPT_TUI=ON -DPT_VST3=OFF
cmake --build shell/build-tui-plain
./shell/build-tui-plain/pockettracker-sdl
```

Keys come from the desktop `config.json`. Defaults: arrows/WASD move, K/Enter = A, J/Esc = B,
U/I = L/R, Space = START, F10 quits. Tab uses its configured binding or defaults to Left Shift.
For combinations press the modifier first, then the second key within 220 ms. Repeating an arrow
extends the combination. Terminal key releases are approximate. SDL still provides audio
(and a hidden dummy video device), so the two options can be combined: `-DPT_TUI=ON -DPT_VST3=ON`
gives the terminal UI with hosted instruments, whose own editor window still opens on the desktop.

The redistributable packages are built by `shell/build-linux.sh` and `shell/build-windows.ps1`. Those
scripts do more than archive the binary: they verify the artifact and read the finished archive back
out, so a package cannot ship missing a file that no compiler would have complained about.

## HTML5 / WebAssembly

Activate the Emscripten SDK in your shell, then run from the repository root:

```bash
emcmake cmake -S shell -B shell/build-web -DCMAKE_BUILD_TYPE=Release
cmake --build shell/build-web -j4
python3 shell/web/serve.py
```

Open `http://127.0.0.1:8080/` and click **Start tracker** to enable audio. To launch directly
into fullscreen, open `http://127.0.0.1:8080/?fullscreen` and click **Start full screen**.
Double-click the tracker to toggle fullscreen, or press Esc to exit fullscreen.
Both views use the same browser-local folder. Native VST3 plugins are unavailable.
Use arrows, A/S, Q/W, Left Ctrl or Tab, and Space.
Click the canvas to restore keyboard focus. Import puts `.ptp` files in Projects and other files
in Samples. Save in the tracker, then use Download to back up project files and samples separately.
IndexedDB storage belongs to the current browser and origin; clearing site data removes it.

For Web MIDI, click **Enable MIDI** in Chrome or Edge and allow access. You can do this before
starting fullscreen. The tracker’s MIDI screen selects input and output ports; AUTO picks the
first available in each direction. Allow a second for newly connected ports. Use an EXTERNAL
instrument for MIDI output, and enable SYNC OUT in the tracker to transmit clock. SysEx is
disabled. Browser scheduling can affect timing, particularly in background tabs.

With the server running and Playwright for Python and its Chromium installed, run
`python3 shell/web/smoke.py` for startup and file persistence and `python3 shell/web/test_midi.py`
for fullscreen, simulated MIDI input, clock output, hot-plug and disconnect.

To host elsewhere, serve `shell/build-web/site/` over HTTPS with `Cross-Origin-Opener-Policy:
same-origin` and `Cross-Origin-Embedder-Policy: require-corp` for WebAssembly threads. Serve
`.wasm` as `application/wasm`. Opening the page directly as a file won't work.

---

## PortMaster (aarch64 handheld)

Cross-compiled inside a container. The container image is the glibc floor every Tier-1 CFW is at or
above — a host cross compiler produces a binary no handheld can load.

```bash
docker build --target portmaster -t pockettracker-build -f shell/Dockerfile shell/
docker run --rm -v "$PWD:/src" pockettracker-build bash /src/shell/build-portmaster.sh
```

---

## Miyoo Mini / Mini+ (OnionOS)

Cross-compiled with shauninman's device toolchain, which is downloaded and cached on first run. No
container: unlike the PortMaster build, the glibc floor arrives with the compiler rather than with
the image, so any Linux box will do.

```bash
sudo apt install cmake ninja-build zip qemu-user-static
bash shell/build-miyoo.sh
```

The output is `build/miyoo/pockettracker-miyoo.zip`, which extracts at the SD card root. The script
downloads a pinned SDL2 fork alongside the toolchain — the `mmiyoo` build, which this device needs
because it has no system SDL2 — and checks the finished zip by reading every member back out of it.

`shell/miyoo/demo/` is an optional starter song staged into the package; it is gitignored, and a
clone builds a demo-less zip and says so.

---

## Tests

The engine, sequencer, input layer and renderer are covered by a suite of headless tools that compare
them against recorded goldens and hand-written invariants. That suite is developed separately and is
not part of this repository, so `git clone` gives you the application and everything needed to build
it, and no test target.

What CI runs here is the build itself, on every platform: the Android APK (debug and a minified
release, whose DEX is checked for the JNI keep rules), and the SDL shell on both Linux and Windows —
which covers both branches of `shell/CMakeLists.txt`'s SDL2 lookup, the system library and the
built-from-source one.
