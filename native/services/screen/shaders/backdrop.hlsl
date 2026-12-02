// SPDX-License-Identifier: MIT
// kiln.screen's backdrop (chain.cpp): the world behind Kiln's menus, blurred and dimmed like the game's frosted glass, or only dimmed. One
// fragment shader for every step, chosen by `stage` (the same for every pixel of a draw); the vertex shader is screen.hlsl's full-screen
// triangle. The maths is checked against a reference in tests/test_gpu.py, on real GPUs.
//
// The blur (all in linear light, levels in RGBA16F):
//   0 FIRST  the frame's copy, decoded, each pixel's highlights soft-clipped, averaged 2x2 into half size
//   1 HALVE  2x2 average into the next level (a quarter, an eighth)
//   2 BLUR_X a Gaussian of sigma 1.2 texels across, at an eighth
//   3 BLUR_Y the same down, then the look (saturation, gain, vignette) and the swapchain's encoding: the levels up from here hold
//            encoded values, so that the full-size step below is only a filtered read (the cheap part is what runs on every pixel)
//   4 UP     a bilinear read of the level below at twice its size; the last one writes the swapchain image, alpha = weight for the fade
// Dim only:
//   5 DIM    the frame's copy, decoded, the look, mixed with the picture by weight, encoded: one full-size step
// The blur's exposure levelling (exposure.h), between the last halving and the Gaussian:
//   6 MEASURE the eighth (linear, soft-clipped) into a 16x16 grid: each texel the mean log2 luminance of its block of the eighth (r) and
//            how many texels that block has (g), copied back to the host; the look's gain then carries the levelling (chain.cpp)
//
// decode and encode are screen.hlsl's (the same transfer values), with the transfer passed in, and one more: 3, scRGB read with HDR10's
// SDR white (chain.cpp kTransferScrgb), so that the soft clip and the look are the same light on both HDR swapchains.

struct Push
{
    float2 resolution;   // the swapchain's size in pixels
    float2 source;       // the size of the texture read, in texels
    float levelScale;    // swapchain pixels per texel of the image drawn to (1, 2, 4, 8)
    uint stage;
    uint transfer;       // 0 the view already gives linear light, 1 sRGB, 2 PQ with Rec.2020 primaries, 3 scRGB (linear, 1.0 = 80 cd/m2)
    float weight;        // how much shows, 0..1
    float4 gain;         // rgb: multiplies (linear); w: saturation
    float4 vignette;     // rgb: colour (linear); a: how much at the edge
    float4 shape;        // x: where the vignette starts, y: how far to full; z, w: the soft clip's threshold and shoulder
};

[[vk::push_constant]] ConstantBuffer<Push> pc;
[[vk::binding(0, 0)]] Texture2D<float4> src;
[[vk::binding(1, 0)]] SamplerState linearClamp;

static const float3 Luma = float3(0.2126, 0.7152, 0.0722);
static const float PqWhite = 10000.0 / 203.0;  // SDR white, 203 cd/m2 (ITU-R BT.2408), is 1.0 here
static const float ScrgbWhite = 203.0 / 80.0;  // the same white in scRGB, whose 1.0 is 80 cd/m2: HDR10 and scRGB calm alike
static const float3x3 ToRec2020 = float3x3(
    0.6274040, 0.3292820, 0.0433136,
    0.0690970, 0.9195400, 0.0113612,
    0.0163916, 0.0880132, 0.8955950);
static const float3x3 FromRec2020 = float3x3(
    1.6604910, -0.5876411, -0.0728499,
    -0.1245505, 1.1328999, -0.0083494,
    -0.0181508, -0.1005789, 1.1187297);
// exp(-k*k / (2 * 1.2 * 1.2)) for k = 0..4, divided by their sum over -4..4: the game's frosted glass, sigma 1.2
static const float Gauss[5] = { 0.33249028, 0.23495369, 0.08290719, 0.01460860, 0.00128538 };
// the measure step's grid (exposure.h kExposureGrid) and the luminance it floors at before its log2 (kExposureLog2Min)
static const int Grid = 16;
static const float LumFloor = 1.0 / 4096.0;

float3 srgb_decode(float3 v)
{
    return lerp(v / 12.92, pow((v + 0.055) / 1.055, 2.4), step(0.04045, v));
}

float3 srgb_encode(float3 c)
{
    c = saturate(c);
    return lerp(c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055, step(0.0031308, c));
}

float3 pq_decode(float3 v)
{
    const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    float3 p = pow(saturate(v), 1.0 / m2);
    return pow(max(p - c1, 0.0) / (c2 - c3 * p), 1.0 / m1);
}

float3 pq_encode(float3 l)
{
    const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
    float3 y = pow(saturate(l), m1);
    return pow((c1 + c2 * y) / (1.0 + c3 * y), m2);
}

float3 decode(float3 v)
{
    if (pc.transfer == 1) return srgb_decode(v);
    if (pc.transfer == 2) return mul(FromRec2020, pq_decode(v) * PqWhite);
    if (pc.transfer == 3) return v / ScrgbWhite;
    return v;
}

float3 encode(float3 c)
{
    if (pc.transfer == 1) return srgb_encode(c);
    if (pc.transfer == 2) return pq_encode(max(mul(ToRec2020, c), 0.0) / PqWhite);
    if (pc.transfer == 3) return c * ScrgbWhite;
    return c;
}

// Highlights from the threshold up approach threshold + shoulder and never pass it, on the largest channel: a colour keeps its hue.
float3 soft_clip(float3 c)
{
    float m = max(c.r, max(c.g, c.b));
    float over = m - pc.shape.z;
    if (over <= 0.0) return c;
    return c * ((pc.shape.z + pc.shape.w * over / (pc.shape.w + over)) / m);
}

// The look at a point of the swapchain (pixels): less colour, the gain, darker edges.
float3 look(float3 c, float2 at)
{
    float l = dot(c, Luma);
    c = l + (c - l) * pc.gain.w;
    c *= pc.gain.rgb;
    float aspect = pc.resolution.x / pc.resolution.y;
    float2 away = (at / pc.resolution - 0.5) * float2(aspect, 1.0);
    float edge = length(away) / (0.5 * sqrt(aspect * aspect + 1.0));  // 0 at the centre, 1 at a corner
    return lerp(c, pc.vignette.rgb, smoothstep(pc.shape.x, pc.shape.x + pc.shape.y, edge) * pc.vignette.a);
}

float4 fetch(int2 p)
{
    return src.Load(int3(clamp(p, int2(0, 0), int2(pc.source) - 1), 0));
}

float4 vs_main(uint id : SV_VertexID) : SV_Position
{
    return float4(float(id & 1) * 4.0 - 1.0, float(id >> 1) * 4.0 - 1.0, 0.0, 1.0);
}

float4 ps_main(float4 position : SV_Position) : SV_Target0
{
    int2 p = int2(position.xy);
    if (pc.stage == 0 || pc.stage == 1)
    {
        float3 sum = 0.0;
        [unroll] for (int i = 0; i < 4; ++i)
        {
            float3 c = fetch(p * 2 + int2(i & 1, i >> 1)).rgb;
            if (pc.stage == 0) c = soft_clip(decode(c));
            sum += c;
        }
        return float4(sum * 0.25, 1.0);
    }
    if (pc.stage == 2 || pc.stage == 3)
    {
        int2 along = pc.stage == 2 ? int2(1, 0) : int2(0, 1);
        float3 c = fetch(p).rgb * Gauss[0];
        [unroll] for (int k = 1; k <= 4; ++k)
            c += (fetch(p + along * k).rgb + fetch(p - along * k).rgb) * Gauss[k];
        if (pc.stage == 3) c = encode(look(c, (position.xy) * pc.levelScale));
        return float4(c, 1.0);
    }
    if (pc.stage == 4)
    {
        // texel centres line up with the halvings: this texel's centre, in the level below's texels, is half its own
        float2 uv = position.xy * 0.5 / pc.source;
        return float4(src.SampleLevel(linearClamp, uv, 0.0).rgb, pc.weight);
    }
    if (pc.stage == 6)
    {
        // block p of the grid over the source: [p * n / Grid, (p + 1) * n / Grid). A source under 16 leaves some blocks empty:
        // repeating texels there would give them unequal weights when a dimension does not divide Grid.
        int2 n = int2(pc.source);
        int2 lo = p * n / Grid;
        int2 hi = (p + 1) * n / Grid;
        float count = float((hi.x - lo.x) * (hi.y - lo.y));
        if (count == 0.0) return float4(0.0, 0.0, 0.0, 1.0);
        float sum = 0.0;
        for (int y = lo.y; y < hi.y; ++y)
            for (int x = lo.x; x < hi.x; ++x)
                sum += log2(max(dot(fetch(int2(x, y)).rgb, Luma), LumFloor));
        return float4(sum / count, count, 0.0, 1.0);
    }
    // 5: dim only
    float4 s = src.Load(int3(p, 0));
    float3 c = decode(s.rgb);
    return float4(encode(lerp(c, look(c, position.xy), pc.weight)), s.a);
}
