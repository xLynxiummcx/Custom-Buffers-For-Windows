# Custom Buffers

[Shader developer documentation](docs/README.md) · [First shader](docs/first-shader.md) · [Buffer reference](docs/buffers.md) · [SkyCube guide](docs/skycube.md)

Custom Buffers is an unofficial Windows x64 port of [Custom Buffers](https://github.com/fairytail-s/custombuffer) for Minecraft Bedrock **1.26.71.1**. It supports Direct3D 11 Fancy and Direct3D 12 (preview).

[Choose a tester or native source archive](docs/README.md#choose-a-download). Both testers use the same DLL filename, `CustomBuffers11.dll`.

The DLL supplies screen color, scene depth and a sky cubemap to compatible shaders. It identifies texture slots from shader reflection or installed material records. Shaders with stripped names may need the corresponding loose material files.

## What's new in v6.0.2

Direct3D 11 now keeps Minecraft's original camera buffers for the visible sky. Water receives a complete cubemap with mipmaps after all six faces render. With MSAA enabled, the depth buffer uses the nearest sample at each pixel.

[Read the release notes](RELEASE.md) · [Update your Sky shader](docs/skycube.md) · [Switch shader packs](docs/buffers.md#switch-shader-packs)

## Install Custom Buffers

1. Close Minecraft for Windows. Open **Releases** in this repository and download `Custom-Buffers-v6-Setup.exe`. Setup v1 installs Custom Buffers v6.
2. Confirm the game folder. If needed, select **Browse** and choose `Minecraft.Windows.exe`.
3. Choose **Direct3D 11** for Fancy graphics or **Direct3D 12** for the preview. Select **Install Custom Buffers**.
4. Setup reuses the matching loader. If it asks to install or replace the unsigned `WINHTTP.dll`, continue only if you trust the loader and all DLLs in `mods`. Launch Minecraft after installation.

Setup preserves your shader materials. To try the sample water and sky effects, follow the [tester instructions](#install-the-tester).

![Custom Buffers Setup showing both graphics backends](Installer/Preview.png)

### Uninstall

Close Minecraft and reopen Setup. Select the same game folder, then choose **Uninstall Custom Buffers**. Setup restores backed-up files. If you installed the DLL manually, Setup moves it out of `mods` and saves a disabled copy in the game folder. Restore any manually replaced shader materials from your own backups.

## Direct3D 12 preview

Use `Custom-Buffers-v6-DX12-preview.zip` for the DX12 tester. The same DLL also supports DX11. The table below describes the DX11 path.

On DX12, Custom Buffers supplies `s_ScreenBuffer`, `s_SceneDepthBuffer` and `s_SkyCube` independently. Install Dynamic Shadows separately if you want DX12 terrain shadows. The shared renderer API and standalone SunMoon terrain pass apply to DX11.

- The preview handles direct draws with a single, non-MSAA color target and bounded descriptor tables. The depth texture must match the color target dimensions.
- The sky must draw before water on the same command list. The cube has six 128 × 128 faces and one mip level. Without a compatible sky pass the cube samples black.
- Use the projection matrix for depth reconstruction. DX12 does not override `NearFar` or `SkyCubeResolution`. The tester uses DXBC shaders in the Direct3D_SM60 and Direct3D_SM65 material entries. Compatibility with the game is still being evaluated.
- Check `%TEMP%\CustomBuffers11.log` for `D3D12 named texture snapshot bound` after entering a world. The callbacks message alone only confirms initialization.

## Standalone and Dynamic Shadows on DX11

Use the same `CustomBuffers11.dll` in both configurations. Close Minecraft before switching modes.

| Files in `mods` | What runs |
|---|---|
| `CustomBuffers11.dll` alone | Custom Buffers v6 manages its own Direct3D 11 rendering and SunMoon terrain shadows. |
| `CustomBuffers11.dll` and a compatible `DynamicShadows.dll` | Dynamic Shadows manages terrain shadows. Custom Buffers supplies scene color, depth, sky and camera clipping distances through the shared renderer. |

Dynamic Shadows is optional and distributed separately. Use a build that supports `CB11_SharedRenderer_v2`. The 2.12.0 preview supports this interface on **Direct3D 11**.

After launch, check the newest process entries in `%TEMP%\CustomBuffers11.log` for `Standalone Custom Buffers v6` or `Shared renderer with Dynamic Shadows`. In shared mode, `%LOCALAPPDATA%\DynamicShadows.log` should also show `Shared CustomBuffers11 renderer active`. If the messages are missing, check for duplicate or older DLLs. To return to standalone mode, move Dynamic Shadows outside `mods` and restart the game.

## Install the tester

1. Download the DX12 preview ZIP or `Custom-Buffers-v6.zip` for DX11. You need a Windows setup that loads native DLLs from the game's `mods` directory. No loader is bundled.
2. Close Minecraft. In the Content directory containing `Minecraft.Windows.exe`, back up `mods/CustomBuffers11.dll` and both `Sky.material.bin` and `RenderChunk.material.bin` under `data/renderer/materials`.
3. Merge the ZIP's `mods` and `data` folders into Content. To keep another shader pack's materials, copy only the DLL.
4. Start the game with the graphics backend you want to test. Check water reflections, sky and terrain. The diagnostic log is in `%TEMP%\CustomBuffers11.log`.

To uninstall, close the game, restore all backups and remove files added by this install. Avoid deleting shared folders.

## Screen orientation

Optionally create `mods/CustomBuffers11.ini` beside the DLL and restart Minecraft.

```ini
[ScreenBuffer]
FlipY=1
```

| Value | Screen color |
| --- | --- |
| 0 | Native orientation for shaders that already correct Y |
| 1 | Default. Flip only when depth, sky cube and clip plane bindings are absent |
| 2 | Flip all screen color vertically |

Scene depth and the sky cube keep their original orientation in every mode.

## Build the native DLL

Install CMake 3.22 or newer, Visual Studio with Desktop development with C++ and a Windows SDK. Run in PowerShell from the source root.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The output is `build/Release/CustomBuffers11.dll`. The native source distribution excludes game materials and the tester's embedded pack. Pass `-DCB_PACK=C:/path/to/pack.mcpack` when configuring to embed your own pack for `CB11_GetPack`.

The `buffers12` WARP test checks color, depth, six sky directions, vertical flipping, command list reuse and descriptor restoration. The DX11 WARP test exercises reflected and stripped shaders, bindings and pixel readback. It uses a test INI inside the build directory and scans local material directories. For an additional check pass a compatible RenderChunk material path to `build/Release/screen_test.exe` from the build output directory.

### Test a shared build

The default tests run without a Dynamic Shadows installation. To add the renderer integration and DLL load-order tests, point CMake at a compatible source checkout and compiled DLL.

```powershell
cmake -S . -B build -A x64 -DCB_SHADOWS_SOURCE="C:/path/to/DynamicShadows" -DCB_SHADOWS_DLL="C:/path/to/DynamicShadows.dll"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The shared tests cover regular and single-threaded D3D11 devices. To check the tester material in shared mode, run `screen_test.exe --shared path/to/RenderChunk.material.bin` from the build output directory.

To validate the tester's water bindings and sky pipelines, pass the two loose materials to the DX12 test from the project directory.

```powershell
$materials = "C:/path/to/tester/data/renderer/materials"
./build/Release/buffers12_test.exe "$materials/RenderChunk.material.bin" "$materials/Sky.material.bin"
```

## Build the installer

The [installer project](Installer/Build.ps1) uses the Windows x64 .NET Framework compiler. Copy the two tester ZIPs from Releases into the paths below. Supply the matching unsigned loader separately. The build checks its SHA-256 digest.

- `assets/Custom-Buffers-v6.zip`
- `assets/DX12-preview/Custom-Buffers-v6-DX12-preview.zip`

From the repository root, run the following in PowerShell.

```powershell
.\Installer\Build.ps1 -Loader "C:\path\to\WINHTTP.dll" -Test
```

The build writes `Custom-Buffers-v1-Setup.exe` and its checksum to the repository root. The published installer uses the Custom Buffers release name `Custom-Buffers-v6-Setup.exe`. The tests use temporary game folders.

## License

See [LICENSE](LICENSE) for the native code. Minecraft is a separate product. This project is unofficial.
