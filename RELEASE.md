# Custom Buffers v6

[Choose a download](docs/README.md#choose-a-download) Â· [Shader developer documentation](docs/README.md)

## Setup v1

Download `Custom-Buffers-v1-Setup.exe` for automatic game detection, DX11 and DX12 selection, and uninstall support. Setup leaves shader materials in place. Use `SHA256SUMS.txt` to check release downloads.

## Direct3D 12 preview

Use `Custom-Buffers-v6-DX12-preview.zip` for the DX12 tester. The same DLL also supports DX11.

On DX12, Custom Buffers supplies `s_ScreenBuffer`, `s_SceneDepthBuffer` and `s_SkyCube` independently. Install Dynamic Shadows separately if you want DX12 terrain shadows. The shared renderer API and standalone SunMoon terrain pass apply to DX11.

- The preview handles direct draws with a single, non-MSAA color target and bounded descriptor tables. The depth texture must match the color target dimensions.
- The sky must draw before water on the same command list. The cube has six 128 Ã— 128 faces and one mip level. Without a compatible sky pass the cube samples black.
- Use the projection matrix for depth reconstruction. DX12 does not override `NearFar` or `SkyCubeResolution`. The tester uses DXBC shaders in the Direct3D_SM60 and Direct3D_SM65 material entries. Compatibility with the game is still being evaluated.
- Check `%TEMP%\CustomBuffers11.log` for `D3D12 named texture snapshot bound` after entering a world. The callbacks message alone only confirms initialization.

## Original DX11 release

**Prerelease for Minecraft Bedrock 1.26.71.1 on Windows x64, DX11 Fancy.** Suggested tag `custom-buffers-v6`.

Download **Custom-Buffers-v6.zip** for the tester. The native source ZIP is for developers.

- Run standalone or share Direct3D 11 rendering with Dynamic Shadows using the same DLL. Dynamic Shadows is optional and distributed separately.
- Preserve the bundled shaderâ€™s `NearFar.xy`, `SkyCubeResolution` and `FlipY` settings in both modes.
- Automatically match screen color, scene depth and sky cubemap bindings in compatible shaders.
- Use the included Sky and RenderChunk materials or keep your existing pack.
- Set `FlipY` under `[ScreenBuffer]` in `mods/CustomBuffers11.ini` to 0 for native orientation, 1 for automatic screen-only correction (default), or 2 to flip all screen color. Restart after changes.

Close Minecraft and back up the DLL and both materials before merging the ZIP into Content. A compatible native mod loader is required. See the README for installation and rollback.

The native build passed standalone and shared Direct3D 11 WARP tests for all eight buffer combinations and the bundled RenderChunk material's eight screen stages. In-game validation is pending. Other game versions and graphics backends are unverified.
