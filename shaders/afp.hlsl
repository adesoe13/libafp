struct Vertex {
    float4 position : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 color : TEXCOORD2;
};

struct Fragment {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
};

Fragment vs_main(Vertex input) {
    Fragment output;
    output.position = input.position;
    output.uv = input.uv;
    output.color = input.color;
    return output;
}

#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> tex : register(t0, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState tex_sampler : register(s0, space2);

cbuffer Effects : register(b0, space3) {
    float4 add_color;
    float4 hsv;
    float4 matrix_r;
    float4 matrix_g;
    float4 matrix_b;
    float4 matrix_a;
    float4 matrix_bias;
    float4 adjustment;
    uint4 lut[64];
};

float3 shift_hsv(float3 rgb) {
    float value = max(rgb.r, max(rgb.g, rgb.b));
    float chroma = value - min(rgb.r, min(rgb.g, rgb.b));
    float hue = 0;
    if (chroma > 0) {
        if (value == rgb.r) hue = (rgb.g - rgb.b) / chroma;
        else if (value == rgb.g) hue = 2 + (rgb.b - rgb.r) / chroma;
        else hue = 4 + (rgb.r - rgb.g) / chroma;
    }
    hue = frac(hue / 6 + hsv.x / 360);
    float saturation = value > 0 ? saturate(chroma / value * hsv.y) : 0;
    if (hsv.w != 0) saturation = 0;
    value = saturate(value * hsv.z);
    float3 ramp = saturate(abs(frac(hue + float3(0, 2.0 / 3.0, 1.0 / 3.0)) * 6 - 3) - 1);
    return value * lerp(1, ramp, saturation);
}

float map_lut(float value, uint channel) {
    uint index = uint(round(saturate(value) * 255));
    return float((lut[index / 4][index % 4] >> (channel * 8)) & 255u) / 255;
}

float4 ps_main(Fragment input) : SV_Target0 {
    float4 result = tex.Sample(tex_sampler, input.uv) * input.color + add_color;
    if (hsv.x != 360 || hsv.y != 1 || hsv.z != 1 || hsv.w != 0) {
        result.rgb = shift_hsv(result.rgb);
    }
    result = float4(dot(matrix_r, result), dot(matrix_g, result),
                    dot(matrix_b, result), dot(matrix_a, result)) + matrix_bias;
    result.rgb = (result.rgb - 0.5) * adjustment.y + (0.5 + adjustment.x);
    if (adjustment.w != 0) {
        result = float4(map_lut(result.r, 0), map_lut(result.g, 1),
                        map_lut(result.b, 2), map_lut(result.a, 3));
    }
    result = saturate(result);
    if (adjustment.z == 1) result.rgb = lerp(1, result.rgb, result.a);
    if (adjustment.z == 2) result.rgb *= result.a;
    return result;
}
