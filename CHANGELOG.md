# Changelog

## 0.0.1 (unreleased)

- Bootstrapped from DiRT3VR: the launcher checks for the supported F1 2020 (Steam build 6711724,
  DirectX 11) and starts the unmodified game. No VR yet.
- Launcher: game folder, VR runtime choice (64-bit OpenXR runtimes) with a runtime check, diagnostic
  logging, collapsible sections that remember their state.
- Native: a pass-through `d3d11.dll` with diagnostics for the supported executable only (still DiRT3VR's
  32-bit build until the x64 port, so it cannot load into F1 2020 yet).
