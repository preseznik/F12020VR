# Changelog

## Unreleased

## 0.0.8 (Experimental)

- **Steering wheel force feedback.** Fixed a pull to one side when accelerating or braking in VR
  ([#2](https://github.com/preseznik/F12020VR/issues/2)). If you set **On track effects** to **0** as a workaround,
  restore your usual value. The stock Logitech G25 preset uses **30**. The reporter tested the fix on a G25
  with track effects enabled in both VR and flat mode.
- **Choose game folder…** under **Settings → Paths and runtime** lets you switch between F1 2020 installations.
  The launcher checks the folder, reopens with that folder's settings and remembers your choice.
- **SteamVR desktop theater.** F12020VR turns off the extra theater screen during SteamVR sessions and restores
  your setting when the game closes. If you quit SteamVR first, start it again and choose **Restore original files**.

## 0.0.7 (Experimental)

- **Wheels that are two controllers** (a Fanatec CSL DD): when Windows gives such a wheel a new identity (another USB
  port, a driver update), the launcher now finds the half with your pedals by reading where they rest, instead of
  naming the wheel as not connected. F1 2020 is then shown only that half, as since 0.0.2, so the other half's idle
  axes can't hold the throttle, brake and clutch half pressed.
- **Clean up** (**Settings → Diagnostics → Clean up…**): lists session logs older than the newest five, update
  installers you already installed, unfinished downloads, logs of an F1 2020 folder that is gone, and a proxy or preset
  a crashed session left in the game folder; the ones you tick move to the Recycle Bin. Settings, profiles, driving
  controls and F1 2020's own files are never listed. Uninstalling asks whether to move all logs and downloads too.
- The automatic cleanup also runs while the launcher stays open in the notification area, and removes a downloaded
  installer only while it is exactly as it was downloaded.

## 0.0.6 (Experimental)

- **DLSS mode and sharpening** (**Graphics → DLSS mode**, **DLSS sharpening**, with Anti-aliasing in 3D on DLSS): F1
  2020 only had DLSS Quality, without sharpening. Balanced, Performance and Ultra Performance render smaller for a
  higher frame rate and a softer picture; sharpening, from 10 to 100 %, uses DLSS's own sharpening to win back detail.
- **A quieter launcher**: each option keeps one short line at most. **Settings → Launcher preferences → Tutorial**
  (off by default) shows the full explanations again; Help keeps the full instructions either way.
- **Help / About opens with everything in view**, the update buttons included, without scrolling.

## 0.0.5 (Experimental)

- **Frame generation 2x** (**Graphics → Performance → Frame generation 2x**, experimental, off by default): F1 2020
  renders at half the headset's rate and every other headset frame is made by the mod from the last one, moved to where
  your head and the car are by then. The game gets twice the time for each frame, and the strip shows `45/90 x2`. The
  cockpit and the car stay steady while the track moves on; clouds, mirrors and the car's shadow on the road update at
  half the rate. It costs about 0.5 ms of GPU time for each generated frame on an RTX 4080 SUPER.
- **DLSS in 3D** (**Graphics → Anti-aliasing in 3D → DLSS**, NVIDIA RTX cards, experimental): smooths edges over time,
  so fences and posts no longer crawl as you move, at about the cost of CMAA2. The picture is softer and fast-passing
  trees can smear. Both eyes render the same, wider field of view for it; the first DLSS session learns your
  headset's, so that one is a little softer.

## 0.0.4 (Experimental)

- **CPU in the headset's performance strip** (**Settings → Diagnostics → FPS, GPU + CPU usage**): next to FPS and GPU,
  the processor's load, the higher of the game's busiest thread and all cores together; near 100 % the processor holds
  the frame rate back. The session's performance summary records it too.
- **Change camera works in Practice and Race starts** (**Launcher → Session**): F1 2020's benchmark start, which these
  starts use, blocked every camera control all session. The bound camera button, look behind and look left/right now
  work as in a normal race.
- **Settings in the pause menu of Practice and Race starts**: the pause menu had only Quit. It now has F1 2020's
  Preferences tab as in a normal race (assists, controls and force feedback, audio, graphics, camera and more).

## 0.0.3 (Experimental)

- **Upscaling with AMD FSR 1** (**Graphics → VR rendering → Upscaling**, off by default): below a 3D render scale of
  100 %, each eye's picture is enlarged to the headset's full resolution and sharpened, instead of the headset's plain
  stretch. At 70 % edges look as sharp as at 100 %; it takes about 0.1 ms per eye on an RTX 4080 SUPER.

## 0.0.2 (Experimental)

- **Depth in 3D is right while the car moves.** Both eyes of each picture now show the same moment of the game.
  Before, the right eye was a game frame later than the left, so the world beside the track looked too close on the
  left and inside out on the right, the more the faster the car went.
- **Wheels that Windows lists as two controllers** (a Fanatec CSL DD is "FANATEC Wheel" twice): F1 2020 is shown
  only the one your bindings were made on. Both took the bindings before, which can hold throttle and brake half
  pressed in Practice and Race starts.
- **Trackside video walls show one picture in 3D.** Each eye used to see the other eye's view on them, two pictures
  that would not come together.

## 0.0.1 — first release (Experimental)

VR

- **Head-tracked 3D in races** on F1 2020's DirectX 12 version, through F12020VR's `dxgi.dll` in the game folder
  for the session only. The game renders one eye per frame at the headset's per-eye resolution times the 3D render
  scale; shadows are kept per eye. 64-bit OpenXR runtimes: VDXR, SteamVR, the system default or another
  runtime's `.json` (Browse…).
- **Menus, loading screens, videos and the pause menu on a flat screen** in front of you; the cockpit and T-cam are
  3D, and the nose and chase cameras and replays' TV cameras are 3D or flat as you choose (**Launcher → Session → 3D
  views**). The **Toggle VR** key (F12) or a controller, wheel or button-box button switches between 3D and the flat
  screen at any time.
- **The flat screen's distance and size** (**Graphics → VR screen**): 1.5 to 6 m away and 50 to 200 % (at 100 % as wide
  as it is far away; 3 m by default).
- **Recentering** with F11 or a controller, wheel or button-box button, with a level horizon.
- **The HUD on its own panel** in 3D, placed by distance, size, height and sideways offset.
- **Seat and HUD menu in the headset** (Tab or the left-stick click): keyboard, Xbox controller and wheel buttons.
- **Steady camera**: F1 2020's own G-force, kerb and bump camera movement is off in VR, where your head moves the
  view.
- **Background play**: the game keeps running, reading wheels and controllers and sending force feedback, when its
  window isn't in front.
- **OpenXR add-ons** that stop VR from starting are named at Launch VR and in the headset check, with **Disable and
  retry** for F1 2020 only; remembered choices can be turned back on under **Settings → VR compatibility**.

Graphics

- **VR presets** from VR Ultra to VR Potato and each of F1 2020's own graphics options for VR sessions only, with
  **Recommend for this PC** from the last 3D session's measured frame rate.
- **3D render scale**, **3D field of view** (with **Helmet view**), CMAA2 anti-aliasing in 3D, lighter mirrors and
  reflections, and mirrors drawn once per stereo pair.
- **FPS + GPU usage in the headset** (**Settings → Diagnostics**): a small strip in 3D, below your view or below the
  HUD, with the frame rate against the headset's refresh rate (amber below 95 %) and the graphics card's load.
- **Graphics for the monitor**: display mode, resolution, VSync, anti-aliasing and F1 2020's quality options for
  Launch, put back when the game closes.
- **Skip the intro logos and transition videos**, in VR and with Launch.

Driving

- **Practice and Race straight from the launcher** (**Launcher → Session**): track, weather, car, laps, opponents,
  grid position and the camera from the start, through F1 2020's own benchmark start with the car left to you. The
  results and screenshots the benchmark saves are removed afterwards.
- **Difficulty and assists** for Practice and Race: AI difficulty, gearbox, braking assist, ABS, traction control,
  racing line, damage and flashbacks, for the session only; your F1 2020 profile is never written.
- **Driving controls in the launcher** (**Controls → Driving**): bindings for keys, controllers, wheels, pedals and
  shifters, a binding wizard, presets, calibration, F1 2020's force feedback values per wheel and live input. Sessions
  write them into F1 2020's own presets and put those back afterwards; a wheel, pedal set or shifter F1 2020 has no
  preset for gets one with your bindings for the session.
- **Controllers at launch**: Launch VR and Launch name a bound controller, wheel or pedal set that isn't connected
  (**Launch anyway**, **Cancel launch**, **Don't ask again**), and follow a wheel Windows gave a new identity (another
  USB port, a driver update), bindings and buttons included.
- **Cockpit steering wheel Follow**: the cockpit wheel and hands turn with your wheel, degree for degree, up to F1
  2020's 180°.
- **Controller rumble** (**Controls → Driving**): F1 2020's own Xbox controller rumble up to four times stronger (300% by
  default), and engine and braking rumble made from the game's UDP telemetry, with a pulse at the rev limiter and when a
  wheel locks. Sessions turn the telemetry on for themselves and keep it on this PC; your own format 2020 telemetry is
  read and still sent on.

Launcher

- GRID Autosport VR's look: Launcher, Graphics, Controls and Settings tabs, two columns on wide windows, collapsible
  sections, Simple and Advanced views, Modern and Classic appearance.
- **Settings profiles**, **Restore launcher defaults**, launch progress and the last VR session's performance.
- **End session** and **Stop VR** while F1 2020 runs: close the game, or turn the headset off and keep playing on the
  monitor. Closing the launcher during a session leaves its icon in the notification area, with the same two.
- **Journaled game files**: every file a session changes is recorded first and put back when the game closes, or the
  next time the launcher opens after a crash (**Restore original files** by hand).
- **Updates from GitHub Releases** with Stable and Experimental rings and **Return to stable**.
- **Old logs are removed**: session logs older than 30 days (the newest 20 always stay) and update downloads once
  installed, at most once a day when the launcher opens.
- **Help**: a topic per subject and an **Instructions** link on each tab.
