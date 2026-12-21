[Custom Buffers v6](README.md) / Tutorials

# Add shoreline foam and sky reflections

Use the gap between water and opaque terrain to draw a narrow band of foam. Then reflect the sky on the water surface. These examples use the transparent RenderChunk pass from the [first tutorial](first-shader.md).

## Prepare the water pass

In `CB/src/RenderChunk/fragment.sc`, keep the existing sampler declarations, `waterProjection()`, `sceneDepthLinear()`, and `computeFlatNormal()`. The [buffer reference](buffers.md) lists their texture inputs.

To isolate the examples, remove the two existing effect blocks inside `main()` between the fog blend and `gl_FragColor = diffuse;`. Keep the helper functions above `main()`. Insert the following blocks in their place, in order. The tester uses vertex alpha below 0.95 to identify likely water. Use your own water mask if other transparent materials share that range.

## Reflect the sky

Start with a [Sky material that fills all six faces](skycube.md). The cubemap takes a world-space direction. In this shader, `v_worldPos` points from the camera toward the fragment. Reflect that direction about the surface normal. A low viewing angle gives a stronger reflection.

```glsl
#ifdef TRANSPARENT
    if (v_color0.a < 0.95) {
        vec3 incident = normalize(v_worldPos);
        vec3 normal = computeFlatNormal(v_localPos);
        vec3 ray = reflect(incident, normal);
        vec3 skyRGB = textureCubeLod(s_SkyCube, ray, 0.0).rgb;
        float facing = clamp(abs(dot(normal, incident)), 0.0, 1.0);
        float weight = 0.04 + 0.96 * pow(1.0 - facing, 5.0);
        diffuse.rgb = mix(diffuse.rgb, skyRGB, weight * (1.0 - v_fog.a));
    }
#endif
```

Look down at water, then lower your view toward the horizon. More sky should appear at grazing angles. The cube contains sky only. Nearby buildings require another reflection source.

## Draw the foam band

Read depth at the same pixel as the water fragment. Hardware depth changes nonlinearly with distance. Convert both values with the same projection before subtracting them.

```glsl
#ifdef TRANSPARENT
    if (v_color0.a < 0.95 && textureSize(s_SceneDepthBuffer, 0).x > 7) {
        vec2 ab = waterProjection();
        ivec2 p = ivec2(gl_FragCoord.xy);
        float raw = texelFetch(s_SceneDepthBuffer, p, 0).r;
        float gap = sceneDepthLinear(raw, ab)
                  - sceneDepthLinear(gl_FragCoord.z, ab);
        if (gap >= 0.0) {
            float foam = (1.0 - smoothstep(0.0, 0.9, gap)) * (1.0 - v_fog.a);
            diffuse.rgb = mix(diffuse.rgb, vec3(0.85, 0.96, 1.0), foam);
            diffuse.a = max(diffuse.a, foam);
        }
    }
#endif
```

The size check skips small placeholder textures. The projection helper derives coefficients for `depth = A + B / clip.w`. The linearization helper recovers the magnitude of clip W with `abs(B) / max(abs(depth - A), 1e-8)`. The gap measures separation along the view axis, so the band can change with camera angle.

## Test the effect

[Build and install the shaders](first-shader.md#3-build-and-check-the-result). Look at a stepped shoreline. The band should be brightest where water touches terrain and fade over deeper ground. Change `0.9` to `0.3` for a narrower band. If the whole surface turns white, display the gap as grayscale and check the projection and depth binding.

To tune the original tester instead, restore the original shader and adjust `SCENE_DEPTH_FOAM_WIDTH`, `SCENE_DEPTH_FOAM_SPEED`, or `SCENE_DEPTH_FOAM_SCALE`. These settings control the original animated effect.

## Related content

[Camera and sky uniforms](buffers.md#camera-and-sky-uniforms)
