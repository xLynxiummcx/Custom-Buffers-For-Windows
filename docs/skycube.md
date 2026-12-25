[Custom Buffers v6](README.md) / Tutorials

# Capture a custom sky with SkyCube

On Direct3D 11 Fancy, the Sky material renders six views of the sky into a cubemap. RenderChunk samples that cube to reflect the sky on water. Both shaders need to agree on world directions.

This guide uses bgfx shader syntax and Lazurite material records for `Direct3D_SM50`. The [Direct3D 12 preview](dx12.md) uses a different capture path.

## 1. Add the material records

| File | Purpose |
| --- | --- |
| [Sky/uniforms/CB_SkyFace.json](examples/CB_SkyFace.json) | Passes the face index and size to both Sky stages. |
| [RenderChunk/buffers/SkyCube.json](examples/SkyCube.json) | Declares a bilinear, clamped cube texture. |

The example uses slot 9. If your pack uses another free slot, set both `register_slot` and `binding_slot` to that number. The mod discovers the binding by name.

Add the following declaration to both Sky stages.

```glsl
uniform vec4 CB_SkyFace;
```

The visible sky keeps Minecraft’s original camera buffers. Set the default value of `CB_SkyFace` to `(0, 0, 0, 0)`.

| Draw | X | Y |
| --- | --- | --- |
| Visible sky | 0 by default | 0 by default |
| Cubemap capture | Face index 0–5 | 64 |

> [!IMPORTANT]
> If your shader checks only `CB_SkyFace.x >= 0.0`, it can mistake the camera view for the +X face. Check both X and Y in the vertex and fragment shaders. The camera draw no longer relies on X being −1.

## 2. Keep camera and face directions separate

For a fullscreen Sky quad, add a high-precision `vec2` varying named `v_faceUV` to an unused semantic in `varying.def.sc`. Include it in the vertex outputs and fragment inputs alongside `v_worldPos`.

In the vertex shader, use the same clip coordinates for the quad and the face UV. This example assumes the Sky mesh uses X and Z for the quad and a perspective projection. Removing the eye position keeps camera translation out of the visible sky.

```glsl
vec4 pos = vec4(a_position.xzy, 1.0);
pos.xy = 2.0 * clamp(pos.xy, -0.5, 0.5);
bool cube = CB_SkyFace.x >= 0.0 && CB_SkyFace.y > 0.5;
highp vec4 pointWS = mul(u_invViewProj, pos);
highp vec4 eyeWS = mul(u_invViewProj, vec4(0.0, 0.0, 1.0, 0.0));
highp vec3 ray = pointWS.xyz;
if (abs(eyeWS.w) > 1e-6)
    ray -= eyeWS.xyz * (pointWS.w / eyeWS.w);
v_worldPos = cube ? vec3(pos.xy, 1.0) : ray;
v_faceUV = pos.xy;
#if BGFX_SHADER_LANGUAGE_HLSL
    v_faceUV.y = -v_faceUV.y;
#endif
gl_Position = cube ? vec4(pos.xy, 0.0, 1.0) : pos;
```

The Y conversion accounts for Direct3D texture rows starting at the top. Apply it once. Leave the water lookup direction in world space.

## 3. Shade the six faces

In the Sky fragment shader, reconstruct the ray before evaluating the atmosphere or clouds. Normalize after interpolation.

```glsl
highp vec3 skyViewDir(highp vec3 cameraRay, highp vec2 uv) {
    float f = CB_SkyFace.x;
    if (f < 0.0 || CB_SkyFace.y <= 0.5) return normalize(cameraRay);
    float u = uv.x, v = uv.y;
    if (f < 0.5) return normalize(vec3( 1.0, -v, -u)); // +X
    if (f < 1.5) return normalize(vec3(-1.0, -v,  u)); // -X
    if (f < 2.5) return normalize(vec3( u,  1.0,  v)); // +Y
    if (f < 3.5) return normalize(vec3( u, -1.0, -v)); // -Y
    if (f < 4.5) return normalize(vec3( u, -v,  1.0)); // +Z
    return normalize(vec3(-u, -v, -1.0));             // -Z
}
```

Use `skyViewDir(v_worldPos, v_faceUV)` for sky lighting. Output alpha 1 for covered sky pixels. Small sun and moon discs can flicker at 64 pixels per face. You can draw those discs only on the camera pass and calculate highlights separately on water.

## 4. Reflect the sky on water

Declare `SAMPLERCUBE_AUTOREG(s_SkyCube);` in the transparent RenderChunk fragment shader. In the water branch, use a camera-to-surface direction and a normal in the same coordinate system.

```glsl
vec3 incident = normalize(v_worldPos.xyz);
vec3 reflected = reflect(incident, normalize(normal));
vec3 sky = textureCubeLod(s_SkyCube, reflected, 0.35).rgb;
```

If Sky already tone maps its output, blend the reflection after tone mapping the base water color. See [Reflect the sky](water.md#reflect-the-sky) for angle-dependent blending.

## 5. Verify the result

1. Build both materials, including any subpack overrides. [Apply the pack](buffers.md#switch-shader-packs) and enter a world with visible water.
2. Look across the horizon and turn in place. Check the camera sky and the reflection separately. The reflection should cross face boundaries without a sudden change in brightness.
3. Check the current session in `%TEMP%\CustomBuffers11.log`. `PSMod SkyCube frame=` reports capture timing. `Bound` reports the sampler slot. The one-time `SkyCube check` summarizes the captured faces and edge differences. Uniform skies can produce identical faces.

## Backend support

| Feature | Direct3D 11 Fancy | Direct3D 12 preview |
| --- | --- | --- |
| Sky source | Both stages use `CB_SkyFace` | Recognized shader pairs |
| Face size | 64 × 64 | 128 × 128 |
| Timing | First tagged draw, then every eight frames | Sky before water on the same command list |
| Filtering | Trilinear, with mipmaps ready before each captured layer is published | Mip 0 only |

On DX11 the first tagged draw clears each face on a capture frame. Later tagged layers draw into the same faces. The camera sky renders every frame. Each layer draws the camera view first. Only the six capture draws use replacement constant buffers. After all six faces of that layer are complete, the mod generates mipmaps and copies the full cubemap to the texture sampled by water.
