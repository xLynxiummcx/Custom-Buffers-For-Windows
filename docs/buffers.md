[Custom Buffers v6](README.md) / Reference

# Scene buffers and uniforms

## Texture bindings

Choose the textures your fragment shader reads. Custom Buffers identifies bindings through shader reflection or matching material records. If compilation strips the names, install the corresponding loose `.material.bin` files in `Content/data/renderer/materials`.

| Material record | Shader name | Type | Tester slot | Sampling |
| --- | --- | --- | --- | --- |
| [ScreenBuffer](examples/ScreenBuffer.json) | `s_ScreenBuffer` | `texture2D` | 3 | Point, clamp. Read scene RGB at a screen pixel. |
| [SceneDepthBuffer](examples/SceneDepthBuffer.json) | `s_SceneDepthBuffer` | `texture2D` | 4 | Point, clamp. Read hardware depth from red. |
| [SkyCube](examples/SkyCube.json) | `s_SkyCube` | `textureCube` | 9 | Bilinear, clamp. Sample with a world-space direction. |

The linked JSON files are the tester's Lazurite records. Copy the ones you need into `RenderChunk/buffers/`. The record name omits the shader's `s_` prefix. If a slot is occupied, choose an unused slot and update both `register_slot` and `binding_slot` before rebuilding. The numbers in the table are specific to this material.

```glsl
#ifdef TRANSPARENT
SAMPLER2D_AUTOREG(s_ScreenBuffer);
SAMPLER2D_AUTOREG(s_SceneDepthBuffer);
SAMPLERCUBE_AUTOREG(s_SkyCube);
#endif
```

Use each requested texture in the output of the compiled variant. The compiler can remove unused declarations. To sample an offset in normalized screen coordinates, clamp the UV to the image bounds. For depth comparisons, fetch the exact pixel at level 0.

## Screen orientation

Create or edit `mods/CustomBuffers11.ini` beside the DLL. Restart Minecraft after changing the value.

```ini
[ScreenBuffer]
FlipY=1
```

| Value | Effect on screen color |
| --- | --- |
| 0 | Keep native orientation. Use this when the shader corrects Y itself. |
| 1 | Default. Flip only when the shader has no depth, sky cube, or clip plane bindings. |
| 2 | Flip screen color vertically for every shader. |

Depth and sky keep their original orientation. With automatic flipping, adding a depth read can change the orientation of an existing color sample. Check both textures against the same landmark before adding distortion.

## Camera and sky uniforms

| Uniform | Use in the tester |
| --- | --- |
| `NearFar.xy` | Camera near and far distances in blocks on DX11. The water shader uses these as a fallback when projection reconstruction fails. |
| `SkyCubeResolution.x` | Requested cube face size in the DX11 Sky material. The tester defaults to 128. |
| `CB_SkyFace` | Sky shader capture state. X selects the face and Y gives the face size. |

When authoring a Sky material, keep the cube path in both vertex and fragment stages. The tester checks `CB_SkyFace.x >= 0.0 && CB_SkyFace.y > 0.5` to distinguish cube capture from the ordinary camera view. Face indices 0 through 5 correspond to +X, −X, +Y, −Y, +Z, −Z. Evaluate the same sky color function for the camera ray and each cube ray to keep the horizon consistent.

## Direct3D 12 preview

Use the [DX12 preview package](../README.md#direct3d-12-preview). It supplies the three named textures independently. The preview supports direct draws with one non-MSAA color target and bounded descriptor tables. Depth and color dimensions must match.

- Derive depth from the projection matrix. The preview leaves `NearFar` and `SkyCubeResolution` unchanged.
- Draw Sky before water on the same command list. The cube has six 128 × 128 faces and only mip level 0.
- The preview tester uses DXBC in the Direct3D_SM60 and Direct3D_SM65 entries. The DX11 tutorial build targets Direct3D_SM50.
- DX12 terrain shadows require a separate Dynamic Shadows installation.

## Troubleshooting

Check the newest entries in `%TEMP%\CustomBuffers11.log` after entering a world.

| Symptom | What to check |
| --- | --- |
| Flat white or unchanged surface | Temporarily output a solid color to verify the edited variant runs. Then restore the texture read. Check the material name, slot, and installed binary. On DX11, inspect the candidate counts in `Buffer discovery complete`. |
| Color moves opposite to terrain | Set `FlipY=0`, restart, and test with unmodified pixel coordinates. Apply Y correction only once. |
| Foam fills the surface | Compare raw depth and fragment Z at the same pixel. Linearize both with the same projection and reject negative gaps. |
| Sky reflection is black | Test outdoors with the bundled Sky material and mip level 0. Check for `Sky bindings unavailable` on DX11. On DX12 verify the capture order. |
| DX12 initializes but the effect is missing | Look for `D3D12 named texture snapshot bound` after entering a world. Initialization alone doesn't confirm a binding. |

## Related content

[Display scene color](first-shader.md) · [Add shoreline foam and sky reflections](water.md) · [Installation and rollback](../README.md#install-the-tester)
