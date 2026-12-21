# Custom Buffers v6

Custom Buffers v6 gives Minecraft Bedrock shaders access to screen color, scene depth, and a sky cubemap on **Direct3D 11 Fancy** and **Direct3D 12 (preview)**.

## Get started

### Choose your graphics backend

| Backend | Start here | Material entries |
| --- | --- | --- |
| Direct3D 12 (preview) | [Install and verify the DX12 preview](dx12.md) | `Direct3D_SM60` and `Direct3D_SM65` |
| Direct3D 11 Fancy | [Build your first shader](first-shader.md) | `Direct3D_SM50` |

The preview DLL supports both backends. The build script in the tutorials targets DX11. For DX12, start with the materials included in the preview ZIP.

### Choose a download

For installation without sample shaders, use [Custom Buffers Setup v1](../README.md#install-custom-buffers).

| Backend | Tester with compiled shaders | Native C++ source |
| --- | --- | --- |
| DX11 Fancy | `Custom-Buffers-v6.zip` | `Custom-Buffers-v6-native-source.zip` |
| DX12 preview and DX11 | `Custom-Buffers-v6-DX12-preview.zip` | `Custom-Buffers-v6-DX12-preview-native-source.zip` |

Use the tester to try a shader. The source archives include the native renderer and these guides. The editable shader workspace is separate. Both testers use `mods/CustomBuffers11.dll` and read `mods/CustomBuffers11.ini`. Install one tester at a time.

### Tutorials

- [Display scene color on transparent terrain](first-shader.md)
- [Capture a custom sky with SkyCube](skycube.md)
- [Switch shader packs](buffers.md#switch-shader-packs)
- [Add shoreline foam and sky reflections](water.md)

### Setup

- [Install the tester](../README.md#install-the-tester)
- [Choose a DX11 shadow configuration](../README.md#standalone-and-dynamic-shadows-on-dx11)

## Work with scene textures

### Reference

- [Texture names, slots, and sampler settings](buffers.md#texture-bindings)
- [Screen orientation](buffers.md#screen-orientation)
- [Camera distances and sky capture](buffers.md#camera-and-sky-uniforms)
- [Direct3D 12 preview](buffers.md#direct3d-12-preview)

> [!NOTE]
> This unofficial project targets **Bedrock 1.26.71.1 on Windows x64**. The examples use bgfx shader syntax and Lazurite material records. You need the native DLL and a compatible loader.
