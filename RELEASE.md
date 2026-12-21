# Custom Buffers v6.0.1

For Minecraft Bedrock 1.26.71.1 on Windows x64. Direct3D 11 Fancy supports standalone rendering and shared rendering with Dynamic Shadows. Direct3D 12 remains a preview.

## Changes

- Fixed a visible boundary between reflected sky faces on DX11 by binding the face constants directly when the pixel shader only needs `CB_SkyFace`.
- Capture all tagged Sky layers into one 64 × 64 cubemap every eight frames and generate mipmaps at frame end. The camera sky renders every frame.
- Rescan global and world pack selections, subpacks and loose shader materials in the background. Previously loaded shaders can pick up updated bindings without restarting Minecraft.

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
