# F12020VR

Native stereo VR with head tracking for **F1 2020**, in the same family as DiRT2VR, GRID2VR, DiRT3VR
and GRID Autosport VR.

**Status: bootstrap.** This build checks your F1 2020 installation and starts the unmodified game.
It does not show anything in a headset yet.

## Requirements

- Windows 10 or 11 (64-bit).
- **F1 2020 on Steam**, current version (1.0.75.9689). VR will use the DirectX 11 executable
  (`F1_2020.exe`); the DirectX 12 one is not supported.
- For VR (later): a headset with a 64-bit OpenXR runtime such as Virtual Desktop (VDXR) or SteamVR.

## Install

Run `F12020VR-<version>-Setup.exe` and keep the detected F1 2020 folder (the one with `F1_2020.exe`), or
browse to it. Setup puts F12020VR in an `F12020VR` subfolder there and changes no game files.

F12020VR requires your own copy of F1 2020. No game files or saves are included.

## Building

`tools/build.ps1` builds the native files, the controller-input DLL and the launcher;
`tools/package.ps1` makes the ZIP and the Inno Setup 7 installer.
