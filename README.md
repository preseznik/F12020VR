# F12020VR

[**Download**](https://github.com/preseznik/F12020VR/releases) · [Changelog](https://github.com/preseznik/F12020VR/blob/main/CHANGELOG.md)

Open **Assets** on the release page and choose the Setup EXE (or the ZIP).
Releases marked **Pre-release** are Experimental builds with the newest
features.

A launcher for **F1 2020** (Steam) with native stereoscopic VR and head
tracking: races in head-tracked 3D at your headset's resolution, menus and
loading screens on a virtual screen in front of you, and straight-to-the-grid
**Practice** and **Race** starts with your choice of track, car, AI difficulty
and assists, on the monitor and in VR. It is in the same family as DiRT2VR,
GRID2VR, DiRT3VR and GRID Autosport VR.

**Status: Experimental.** Expect rough edges, and please report problems with
the session's log folder (see below).

**For offline play.** F12020VR is made for F1 2020's single-player modes and
its own Practice and Race starts. Launch and Launch VR put F12020VR's
`dxgi.dll` in the game folder while the game runs, and neither has been tested
in F1 2020's online modes: to race online, start F1 2020 from Steam instead.

## Requirements

- Windows 10 or 11 (64-bit).
- **F1 2020 on Steam**, the current version (Steam build 6711724). F12020VR
  runs the game's DirectX 12 version (`F1_2020_dx12.exe`) by itself; nothing
  needs changing in Steam.
- For VR: a headset with a 64-bit OpenXR runtime, such as Virtual Desktop
  (VDXR) or SteamVR.

## Install

Run `F12020VR-<version>-Setup.exe` and keep the detected F1 2020 folder (the one
with `F1_2020.exe`), or browse to it. Setup puts F12020VR in an `F12020VR`
subfolder there and changes no game files. The launcher updates itself from
GitHub Releases.

F12020VR requires your own copy of F1 2020. No game files or saves are included.

## Play on the monitor

- **Launch** starts F1 2020 with its own menus.
- **Launcher → Session → Launch mode → Practice** or **Race** starts straight
  on the track: choose the track, weather, car, laps, opponents, grid position
  and camera. **Launcher → Difficulty and assists** sets the AI difficulty,
  gearbox, braking assist, ABS, traction control, racing line, damage and
  flashbacks for that session only; your F1 2020 settings stay as they are.
- **Controls → Driving** binds your keys, controller, wheel, pedals and
  shifter, calibrates them and sets force feedback, instead of F1 2020's menus.
  A device F1 2020 has no preset for gets one with your bindings for the
  session. Launching names a bound device that isn't connected, and follows a
  wheel Windows gave a new identity (another USB port, a driver update).
- **Controls → Driving → Controller rumble** makes F1 2020's Xbox controller
  rumble stronger and adds engine and braking rumble made from the game's UDP
  telemetry. Sessions turn the telemetry on for themselves and put your setting
  back after; your own telemetry for SimHub or a dashboard keeps working.
- **Graphics → Desktop** and **Desktop quality** set the resolution and F1
  2020's graphics options for the monitor.

## Play in VR

1. Start your headset software and connect the headset. In Virtual Desktop,
   choose **VDXR** as the OpenXR runtime.
2. In F12020VR, choose the runtime under **Settings → Paths and runtime** (the
   system default follows your headset software). **Settings → Headset check**
   tests it without the game.
3. Click **Launch VR** and sit as you drive. Menus and loading screens appear
   on a flat screen in front of you (**Graphics → VR screen** sets its distance
   and size); races are in head-tracked 3D.
4. In the game:
   - **F11** recentres the view (**Controls → VR**; a controller or wheel
     button can do it too).
   - **F12** switches between 3D and the flat screen, for a view that looks
     wrong.
   - **Tab** (or the left-stick click) opens the seat and HUD menu in 3D: the
     arrow keys move your seat, **H** goes to the next page, **Enter** saves.
5. When F1 2020 closes, F12020VR puts back the game files it changed for the
   session. **End session** (Launch VR's button while the game runs) closes
   it; **Stop VR** turns the headset off and keeps the game on the monitor.
   Closing the launcher meanwhile leaves its icon in the notification area.

The game keeps running when its window isn't in front, with your wheel and
force feedback working. Picture options are under **Graphics**: **Graphics
preset** (VR Ultra to VR Potato, and **Recommend for this PC** from your last
3D session's frame rate), **VR rendering** (render scale, field of view, helmet
view, anti-aliasing), **Quality settings** and **VR HUD**. **Settings →
Diagnostics → FPS, GPU + CPU usage** shows the frame rate and the graphics card's
and processor's load in the headset while you try them.

## If something goes wrong

- If F12020VR says your `F1_2020.exe` is not supported, the game isn't the
  current Steam version. In Steam, open F1 2020 → **Properties → Installed
  Files → Verify integrity of game files**, then try again.
- After a crash or a Windows restart during play, click **Restore original
  files** before launching again (the launcher also does this when it opens).
- If an OpenXR add-on such as ReShade or an overlay stops VR from starting,
  Launch VR names it and offers **Disable and retry**, for F1 2020 only.
- To report a problem, turn on **Settings → Diagnostics → Logging**, play until
  it happens, then click **Open logs** and attach the newest session folder.
  Session logs older than 30 days are removed when the launcher opens; the
  newest 20 always stay. **Settings → Diagnostics → Clean up…** lists older
  logs, installed update downloads and anything a crashed session left in the
  game folder, and moves the ones you tick to the Recycle Bin. Uninstalling
  asks whether to do the same with all logs and downloads.

Every option is explained in the launcher itself: **?** → **Instructions**, or
the **Instructions** link on each tab.

## Building

`tools/build.ps1` builds the native files, the controller-input DLL and the
launcher; `tools/package.ps1` makes the ZIP and the Inno Setup 7 installer.
