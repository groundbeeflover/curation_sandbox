// SPDX-License-Identifier: Apache-2.0
//
// Direct light from point luminaires, each in its shadow map: what the Standard tier evaluates at
// every pixel (libs/gpu/include/cs/gpu/standard_tier.hpp; the maps and their lookup are
// libs/gpu/include/cs/gpu/shadows.hpp's).

module lighting;

import luminaire;

// shadows.hpp's shadow_near_m and shadow_normal_offset_texels.
static const float shadow_near_m = 0.01;
static const float shadow_normal_offset_texels = 0.5;

// The light arriving at a surface point from every luminaire.
public struct DirectLight {
    public float3 coloured_lux; // the sum of colour * E: radiance is albedo / pi times this
    public float lux;           // the illuminance E, in lux
};

// A point in the light's fixture coordinates: x and y across the beam, z along it.
float3 to_fixture(LightData light, float3 point_m) {
    const float3 d = point_m - light.position_m;
    return float3(dot(d, light.axis_x), dot(d, light.axis_y), dot(d, light.axis_z));
}

// The fraction of the shadow filter that sees the light from a surface point with a unit normal
// on the light's side: 4 x 4 texels of the light's map around the point's projection, with tent
// weights, each compared with the depth of the point's plane along the texel's own line
// (shadows.hpp). 1 where the map does not answer: no map, outside its extent, behind the light or
// nearer than its near plane.
float shadow_visibility(LightData light, float3 point_m, float3 normal, Texture2D<float> atlas,
                        uint atlas_texels) {
    if (!(light.shadow_scale > 0.0))
        return 1.0;
    const float texels = float(atlas_texels);

    // Off the surface by part of a texel of the map at the point's distance: a texel is
    // 1 / (texels * shadow_scale) in x / z, so z / (texels * shadow_scale) metres across.
    const float distance_m = dot(point_m - light.position_m, light.axis_z);
    const float texel_m = distance_m / (texels * light.shadow_scale);
    const float3 p = to_fixture(light, point_m + normal * (shadow_normal_offset_texels * texel_m));
    if (!(p.z > shadow_near_m))
        return 1.0;
    const float2 st = p.xy / p.z;
    if (!(abs(st.x) <= light.shadow_extent && abs(st.y) <= light.shadow_extent))
        return 1.0;

    // The plane through p with the surface's normal, in fixture coordinates: q . n = p . n. Along
    // the line through (s, t, 1) it lies at z = (p . n) / ((s, t, 1) . n), facing the light, so
    // p . n < 0 and the line meets it at z > 0 while (s, t, 1) . n < 0 too. Its reversed depth
    // there is near * ((s, t, 1) . n) / (p . n).
    const float3 n = float3(dot(normal, light.axis_x), dot(normal, light.axis_y),
                            dot(normal, light.axis_z));
    const float p_dot_n = dot(p, n);
    const float point_depth = shadow_near_m / p.z;
    const float depth_per_along = p_dot_n < 0.0 ? shadow_near_m / p_dot_n : 0.0;

    // The texels around the projection: texel i covers [i, i + 1) of uv * texels, its centre at
    // i + 0.5. With f = uv * texels - 0.5, the 3 x 3 bilinear taps at f - 1, f and f + 1 weigh
    // texels floor(f) - 1 to floor(f) + 2 by (1 - a, 1, 1, a) / 3 along each axis, a = frac(f).
    const float2 f = (light.shadow_centre + light.shadow_scale * st) * texels - 0.5;
    const float2 base = floor(f);
    const float2 a = f - base;
    const float wx[4] = { 1.0 - a.x, 1.0, 1.0, a.x };
    const float wy[4] = { 1.0 - a.y, 1.0, 1.0, a.y };
    // (s, t, 1) . n at the first texel's centre, and its step from one texel to the next: affine
    // in the texel, as (s, t) is.
    const float st_per_texel = 1.0 / (texels * light.shadow_scale);
    const float2 first_st = ((base - 0.5) / texels - light.shadow_centre) / light.shadow_scale;
    const float first_along = dot(float3(first_st, 1.0), n);
    const int2 last = int2(int(atlas_texels) - 1);
    float seen = 0.0;
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i) {
            const float along = first_along + (float(i) * n.x + float(j) * n.y) * st_per_texel;
            // Reversed depth of the plane on the texel's line, or of the point where the line
            // runs along the plane or misses it.
            const float depth = along < 0.0 ? depth_per_along * along : point_depth;
            const int2 texel = clamp(int2(base) + int2(i - 1, j - 1), int2(0), last);
            // Lit where nothing in the map is nearer: its reversed depth is not greater.
            if (atlas.Load(int3(texel, 0)) <= depth)
                seen += wx[i] * wy[j];
        }
    }
    return seen * (1.0 / 9.0);
}

// For each light: E = V * I * cos(theta) / d^2, with theta between the unit normal and the
// direction to the light and V its shadow visibility; a light behind the surface, or at the point
// itself, adds nothing.
public DirectLight direct_light(float3 point_m, float3 normal, LightData* lights,
                                uint light_count, Texture2D<float> shadow_atlas) {
    float* profiles = light_profiles(lights, light_count);
    uint atlas_texels, atlas_height;
    shadow_atlas.GetDimensions(atlas_texels, atlas_height);
    DirectLight result = { float3(0.0), 0.0 };
    for (uint i = 0; i < light_count; ++i) {
        const LightData light = lights[i];
        const float3 to_light = light.position_m - point_m;
        const float d2 = dot(to_light, to_light);
        if (!(d2 > 0.0))
            continue;
        const float3 wi = to_light * rsqrt(d2);
        const float cos_theta = dot(normal, wi);
        if (!(cos_theta > 0.0))
            continue;
        const float intensity = intensity_cd(light, profiles, -wi);
        if (!(intensity > 0.0))
            continue;
        const float lux = intensity * cos_theta / d2 *
                          shadow_visibility(light, point_m, normal, shadow_atlas, atlas_texels);
        result.coloured_lux += light.colour * lux;
        result.lux += lux;
    }
    return result;
}
