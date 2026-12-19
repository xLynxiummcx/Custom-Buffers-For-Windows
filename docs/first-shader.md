[Custom Buffers v6](README.md) / Tutorials

# Display scene color on transparent terrain

Read the scene behind a transparent surface and tint it cyan. This makes it easy to check that the texture is bound and that the image lines up with the world.

## Prerequisites

- [Install the DX11 tester](../README.md#install-the-tester) and open a world with water near a recognizable landmark.
- Use an editable RenderChunk material and a working shader compiler. The release ZIP includes compiled materials. The native source ZIP contains the DLL project. For the exact steps below, use the full shader workspace with `CB/src`, `base`, `include`, the project Python environment, and `shaderc.exe`.
- Save a copy of your fragment shader. Close Minecraft before replacing materials.

## 1. Declare the texture

Open `CB/src/RenderChunk/fragment.sc`. Find this declaration in the transparent pass. If you're adapting your own material, add it after the bgfx include and add the matching [ScreenBuffer material record](examples/ScreenBuffer.json) under `RenderChunk/buffers/`. Check that slot 3 is free.

```glsl
#ifdef TRANSPARENT
SAMPLER2D_AUTOREG(s_ScreenBuffer);
#endif
```

The v6 workspace already includes the declaration and the record. Keep one copy of each.

## 2. Sample the pixel behind the surface

In `main()`, insert this block immediately before `gl_FragColor = diffuse;`. Keep the existing output line. The sample uses the fragment's pixel coordinates and mip level 0. It assumes a full-size target with native orientation.

```glsl
#ifdef TRANSPARENT
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec3 scene = texelFetch(s_ScreenBuffer, pixel, 0).rgb;
    diffuse = vec4(scene * vec3(0.3, 1.0, 1.0), 1.0);
#endif
```

Setting alpha to 1 isolates the sample from the usual transparent blend. This diagnostic affects every fragment that reaches this line in the transparent pass, including glass.

## 3. Build and check the result

1. Set [FlipY](buffers.md#screen-orientation) to `0` for this test. Record your previous setting.
2. From the full workspace root, run the following command in PowerShell. If necessary, set the `SHADERC` environment variable to the path of your compiler first.

   ```powershell
   .\Build-and-Install-Shaders.cmd check
   ```

3. After the check succeeds, run `.\Build-and-Install-Shaders.cmd` without arguments to install the rebuilt RenderChunk and Sky materials. This replaces the installed copies. Keep backups of both.
4. Launch Minecraft in DX11 Fancy. Look through water at a block edge. The submerged part should have a cyan tint and line up with the edge above water. Move the camera to check alignment.

If the surface is a flat color, see [Troubleshooting](buffers.md#troubleshooting). Remove the diagnostic block, restore your orientation setting, and rebuild before adding another effect.

## Next step

[Add shoreline foam and sky reflections](water.md)
