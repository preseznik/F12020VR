# Changelog

## 0.0.1 (unreleased)

- Bootstrapped from DiRT3VR: the launcher checks for the supported F1 2020 (Steam build 6711724,
  DirectX 11) and starts the unmodified game. No VR yet.
- Launcher: game folder, VR runtime choice (64-bit OpenXR runtimes) with a runtime check, diagnostic
  logging, collapsible sections that remember their state.
- Native: an x64 pass-through `d3d11.dll` with diagnostics for the supported executable only; it loads
  into F1 2020 and changes nothing in the game.
