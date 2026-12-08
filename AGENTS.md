# F12020VR agent notes

Native stereo VR with head tracking for **F1 2020** (Steam app 1080110, build 6711724). Work is tracked
in ProJict project **F12020VR**; read its items and notes before starting.

## Target

- **VR target since 2026-12-01: `F1_2020_dx12.exe`** (DX12, x64, SHA-256
  `5fd6ac64158a5ffd2d001a4238365e4ac3749a496f150e42feea236dad1ee89d`), through a `dxgi.dll` proxy in the game folder
  (`src/proxy_dxgi.cpp`, `src/dx12_observer.cpp`). The DX11 renderer loses its device loading any track with current
  NVIDIA drivers, also unmodified (ProJict b7916be0), and the user ruled out driver or settings changes.
- `F1_2020.exe` (DX11, SHA-256 `c3b62b2f256645a3db7e4b1e5c7f384df2f6c86619aa2d1705ba9d4ea9760e97`): only for the
  existing camera research (`--research` sessions, `d3d11.dll` research proxy); its RVAs must be found again in the
  DX12 executable before use there. Nothing else is supported.
- Background play: VR sessions keep the game running without focus (`src/background_play.*`,
  docs/research/background-play.md). Lab runs use `--background` so they never need the foreground.

## Rules

- Bootstrapped from DIRT3VR (`docs/source-baseline.md`). When taking more from DIRT3VR, GRID2VR,
  DiRT2VR or GRIDAUTOSPORTVR, `git fetch` and `pull --ff-only` there first (a cloud agent pushes to
  DIRT3VR), copy only game-independent code, and record the source commit and file in
  `docs/source-baseline.md`. Never carry another game's RVAs, offsets, shader hashes or exe hashes.
- Game knowledge is RVAs pinned to the exe SHA-256, with the original bytes checked before every hook or
  patch. Static findings go in `docs/research` with reproducible evidence.
- Native code is x64: one calling convention, no inline asm (the d3d11 export forwarders are generated
  MASM, `tools/generate_exports.py`), `uintptr_t` for pointers, 64-bit OpenXR runtimes.
- Diagnostics must never change the result of a game API call; failures keep pass-through.
- Hooks on F1 2020's own functions must be register-transparent: whole-program optimisation lets callers keep
  live values in volatile registers (r10 at 148a6a7 crashed a plain C++ detour). Enter through a MASM thunk
  that saves and restores every register and tail-jumps into the original (`src/research_observer_x64.asm`);
  see docs/research/render-boundary.md.
- Every game file a session changes is journaled and restored (DIRT3VR's Recovery design).
- Launcher sections are created with `LauncherLayout.Section` (collapsible, remembered).
- The launcher follows GRID Autosport VR's look and layout (the user's choice, docs/source-baseline.md): tabs Launcher,
  Graphics, Controls (VR, Driving, Seat) and Settings, two-column pages, and Simple view's Quick start, which borrows
  Advanced's controls (`launcher/SimpleView.vb`; new installs open in Simple).

## Running the game

- Before any game or benchmark run, claim the ProJict resource **"PC4080S game + GPU"** and release it after.
- Never ask the user to put on the headset. Test with xr-sim (x64) or the SteamVR null driver; ask a
  person only for what needs one (driving, comfort).
- Run sessions through the launcher, not scripts: `F12020VR.exe --launch --quiet --background` from
  `launcher/bin/Release/net10.0-windows/win-x64` (tools/build.ps1 stages its payload). Lab options:
  `--stop-after <s>`, `--window 1280x720` (the flat screen's size), `--stereo` / `--flat` (head-tracked 3D or the
  virtual screen, whatever the saved 3D setting; 3D renders at the headset's per-eye size times the render scale),
  `--diagnostics` (with `XR timing` every 5 s), `--vr-screen <distance>,<size>` (Graphics > VR screen for this session only:
1.5-6 m in 0.5 m steps, 50-200 % in 10 % steps, e.g. `4.5,120`), `--render-scale <50-150>`, `--fov <70-100>` / `--helmet-view --fov <50-100>` (the 3D field of view: the game
  renders that share of the eye size and the eyes' views are cropped to match), `--quality game|vrultra|vrhigh|vrbalanced|vrperformance|vrpotato`
  (Graphics > Quality for this session only), `--flat-views none|car|cinematic|car,cinematic` (per-part 3D for this session only: nose and chase cameras, replays'
  TV cameras), `--steady-camera on|off` (the game's own G-force camera movement and shakes off in VR, for this session
  only; docs/research/camera-modifiers.md), `--no-background-play` (focus loss pauses the game: a background lab race opens the pause menu),
  `--benchmark cockpit|chase|chase_far|nose|pod|replay|cycle --track melbourne` (a journaled
  benchmark file: straight into a race, AI-driven; the launcher writes the game's own camera names, docs/research/benchmark.md;
  also `--weather light_rain --driver lewis_hamilton --grid 1 --cars 3 --laps 2 --once`), `--launch-mode normal|practice|race`
  (Launcher > Session's direct start for this session only, the player driving: docs/research/direct-start.md),
  `--assists ai=85,gearbox=automatic,braking=off,abs=on,tc=off,line=corners,damage=full,flashbacks=off` (Launcher >
  Difficulty and assists for this session only, any of them; "Difficulty and assists" in docs/research/direct-start.md),
  `--driving-controls <json>` (an absolute path: a driving-controls.json used instead of the saved Controls > Driving for
  this session; docs/research/driving-controls.md), `--cockpit-wheel game|follow --wheel-rotation <180-2520>` (Controls >
  Driving > Cockpit steering wheel for this session only; docs/research/cockpit-wheel.md), `--lab-dx12` (the stock DX12 executable, no proxy), `--graphics
  element|attribute|value`, `--lab-capture` (the headset's D3D12 screen image as BMPs in the log folder; xr-sim
  can't capture D3D12 images), `--lab-recenter-at <s>` (a recenter request as a bound controller or wheel button makes,
  that long after the start; `session.txt` records whether the renderer took it), `--lab-toggle-vr-at <s>` (the same for
  Toggle VR: the headset switches to the virtual screen), `--runtime-manifest <json>` (xr-sim x64:
  `build/xr-sim-x64/xrsim-x64.json`), `--research-env F12020VR_RESEARCH_CAMERAS=1` (camera survey), `F12020VR_RESEARCH_CAMERA_SHAKE=1`
  (camera-shake.csv: the main camera relative to the car's mirror camera) or `F12020VR_RESEARCH_DRAWS=<s>` (back-buffer draws), `--research --research-env F12020VR_RESEARCH_PROJECTIONS=1`,
  `--research-env F12020VR_RESEARCH_ONE_FRAME_STEREO=1` (both eyes from one game frame, lab only: needs
  `--graphics async_compute|enabled|false`, slower than alternate-eye, docs/research/one-frame-stereo.md),
  `--research-env F12020VR_RESEARCH_TAA_EYES=mono|symmetric` (TAA in 3D: both eyes render one camera, or each eye's
  field of view centred; the headset picture is wrong, only `--lab-capture` counts; `F12020VR_RESEARCH_CAPTURE_AT=25,32,40`
  sets the capture times) or `F12020VR_RESEARCH_PREV_CAMERA=1` (prev-camera.csv: the main view's current and previous
  camera before each command; docs/research/each-eye.md),
  `--research-env F12020VR_RESEARCH_MENU_KEYS=4:TAB,5:UP,7:H,10:ENTER` (the in-game seat and HUD menu driven by key
  taps at seconds of 3D; its saves stay in the session's log folder, never the player's settings),
  `--research-env F12020VR_RESEARCH_GAME_KEYS=15:Q/60` (keys for the game itself through Raw Input, at seconds since the
  first frame; `/s` holds a key that long, e.g. throttle for a driving test with `F12020VR_RESEARCH_CAMERA_SHAKE=1`
  recording the car's position: docs/research/driving-controls.md; `LEFT`/`RIGHT` and `COMMA`/`PERIOD` steer in the
  two stock keyboard schemes), `--research-env F12020VR_RESEARCH_WHEEL=1` (wheel-state.csv and wheel-nodes.csv: the
  cockpit's steering clip and every node's local matrix, docs/research/cockpit-wheel.md),
  `F12020VR_RESEARCH_CONTROLLERS=1` (controllers.csv: every car's controller flags, HUMAN / AI and participant state),
  `F12020VR_RESEARCH_GAME_LOG=INPUT,ER_INPUT,WINDOW` (game-log.txt: the game's own log channels, e.g. CONTROLLER_SET,
  AUDIO_STATE, FFB_DEBUG; lab only, it turns them on) or `F12020VR_RESEARCH_FOCUS=15:KILL,31:SET` (WM_KILLFOCUS /
  WM_SETFOCUS posted to the game's window on the game key clock; docs/research/background-play.md). Outcome
  in `%LOCALAPPDATA%\F12020VR\<id>\session.json`, logs in its `logs\<session>` folder. To see what the
  headset shows, set `XRSIM_DIR` to a fresh folder for the launcher process and capture with
  `GRIDAUTOSPORTVR/.deps/xr-sim/tools/xrsim-shot.ps1 -Dir <that folder>` while the session runs.

## Building

```powershell
pwsh tools/build.ps1          # bootstrap deps, native + tests, controller DLL, launcher
pwsh tools/package.ps1 -Channel Experimental   # ZIP + Inno Setup 7 Setup.exe + SHA256SUMS
```

`docs/` and `tests/` are kept in the local checkout only, as in DIRT3VR.

## Releases and updates

GitHub repository `preseznik/F12020VR`. The launcher updates from its GitHub Releases like DIRT3VR, DiRT2VR and
GRID2VR (`launcher/Updates.vb`): tag `vX.Y.Z`, asset `F12020VR-<version>-Setup.exe` (GitHub's SHA-256 digest is
checked), Experimental releases marked as prereleases. F12020VR starts in the Experimental ring (`tools/package.ps1`
defaults to `-Channel Experimental`); Stable builds only see Stable releases, and Experimental builds can return to the
newest Stable one. The update check reads the releases without signing in, so they must be in a public repository:
the repository is private until the first release and goes public with it (the user's decision, 2026-12-02).

## Commits

No `Co-Authored-By` lines and no added contributors (the user's standing instruction).
