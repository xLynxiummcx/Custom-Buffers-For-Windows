# Custom Buffers v6.0.2

For Minecraft Bedrock 1.26.71.1 on Windows x64. Direct3D 11 Fancy supports standalone rendering and shared rendering with Dynamic Shadows. Direct3D 12 remains a preview.

## What changed on Direct3D 11

- **Visible sky.** Minecraft draws the sky with its original camera buffers every frame. Custom Buffers changes the face selector only for the six offscreen draws. This addresses the slight sky shift reported when turning.
- **Water reflections.** The mod finishes all six faces and generates mipmaps before water samples the updated cubemap. Each face is 64 × 64 pixels. The sky refreshes every eight frames.
- **Multisampled depth.** With MSAA enabled, `SceneDepthBuffer` uses the nearest depth across all samples. This preserves terrain depth at partially covered edges.

## For shader developers

Set the default value of `CB_SkyFace` to `(0, 0, 0, 0)`. Use the following check in both Sky stages.

```glsl
bool cubePass = CB_SkyFace.x >= 0.0 && CB_SkyFace.y > 0.5;
```

If your shader already uses this check and a zero default, no shader changes are required.

## Downloads

| File | Use |
| --- | --- |
| `Custom-Buffers-v6-Setup.exe` | Setup v1 for either backend. Keeps existing shader materials. |
| `Custom-Buffers-v6.zip` | DX11 tester with compiled Sky and RenderChunk materials. |
| `Custom-Buffers-v6-DX12-preview.zip` | Dual-backend DLL and DX12 tester materials. |
| Native source ZIPs | Renderer source and shader developer guides for each build. |
| `SHA256SUMS.txt` | SHA-256 checksums for the release downloads. |

Close Minecraft before replacing the DLL. If Setup detects a previous installation, uninstall it first, then install the update. For manual updates, back up the existing DLL and replace only `mods/CustomBuffers11.dll` to keep your materials. The tester ZIPs require a compatible loader. Dynamic Shadows is distributed separately.

[Installation](README.md#install-custom-buffers) · [SkyCube tutorial](docs/skycube.md) · [Switch shader packs](docs/buffers.md#switch-shader-packs) · [DX12 limitations](docs/dx12.md)
