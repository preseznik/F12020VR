// Frame generation's reprojection (frame_reprojection.h, docs/research/frame-generation.md): the last real pair's eye (B),
// with its G-buffer depth, moved to the generated frame's eye (G). Each pixel moves either as part of the world (the
// game's camera moved: the car) or as part of the car (only the head moved: the cockpit, the car's body), whichever
// agrees with the pair before (A). Four passes, each its own entry point (CMakeLists.txt compiles one blob per pass):
//   clear    the splat targets to empty;
//   splat    every B pixel over its footprint in G, the nearest kept (its distance and motion in one key);
//   fill     gaps from the farthest surface found around them (cracks, and what B's foreground uncovered);
//   resolve  every G pixel back into B (or A where B hides it) and its colour sampled there; where neither saw it, the
//            background next to it in B, stretched.
// Colour is read and written as the gamma-encoded bytes the eye images hold (UNORM views of typeless storage).

#define ROOT "RootFlags(0), CBV(b0), DescriptorTable(SRV(t0, numDescriptors=4), UAV(u0, numDescriptors=3)), " \
             "StaticSampler(s0, filter=FILTER_MIN_MAG_MIP_LINEAR, addressU=TEXTURE_ADDRESS_CLAMP, addressV=TEXTURE_ADDRESS_CLAMP)"

cbuffer Constants : register(b0) {
    // Row vectors (v' = v · M), eye space to eye space; [0] the world hypothesis, [1] the car's.
    row_major float4x4 bToG[2];
    row_major float4x4 bToA[2];
    row_major float4x4 gToB[2];
    row_major float4x4 gToA[2];
    float4 fovB, fovA, fovG;  // tangents: left, right, up, down
    float4 planesB, planesA;  // near, far (reversed Z: depth 1 at near, 0 at far)
    uint4 size;               // the eye image's width and height, the depth's width and height
    uint4 flags;              // x: A is there
};

Texture2D<float4> colorB : register(t0);
Texture2D<float> depthB : register(t1);
Texture2D<float4> colorA : register(t2);
Texture2D<float> depthA : register(t3);
RWTexture2D<uint> keys : register(u0);
RWTexture2D<uint> filled : register(u1);
RWTexture2D<float4> output : register(u2);
SamplerState linearClamp : register(s0);

static const float Tolerance = 0.04;   // a depth agrees within 4 % of the distance ...
static const float Slack = 0.03;       // ... plus 3 cm

float Distance(float depth, float4 planes) {
    // d = n (f - D) / ((f - n) D)  =>  D = n f / (d (f - n) + n); the far plane (sky, d 0) stays at f.
    return depth > 0 ? planes.x * planes.y / (depth * (planes.y - planes.x) + planes.x) : planes.y;
}
float3 EyePoint(float2 uv, float4 fov, float distance) {
    return float3(lerp(fov.x, fov.y, uv.x) * distance, lerp(fov.z, fov.w, uv.y) * distance, -distance);
}
float2 Project(float3 p, float4 fov) {
    const float2 t = p.xy / -p.z;
    return float2((t.x - fov.x) / (fov.y - fov.x), (fov.z - t.y) / (fov.z - fov.w));
}
bool Inside(float2 uv) { return all(uv >= 0) && all(uv < 1); }
float DepthAt(Texture2D<float> depth, float2 uv) {
    return depth.Load(int3(min(uint2(uv * size.zw), size.zw - 1), 0));
}
// How a B pixel, moved into A's eye space as p, matches what A saw there, over A's 3x3 pixels around it (the game's TAA
// moves each frame's samples by up to a pixel, and at an edge that alone would put the pixel on the other surface):
//   x  its distance off A's in tolerances, the best of them (at most 1: A saw it there);
//   y  its colour off A's (the channels' mean, 0-1), the best of those whose distance agrees.
// Unseen where A could not have seen it.
static const float Unseen = 1e9;
float2 Match(float3 p, float3 color) {
    float2 best = float2(Unseen, Unseen);
    const float expected = -p.z;
    const float2 uv = Project(p, fovA);
    if (expected > 1e-3 && Inside(uv)) {
        const int2 center = int2(min(uint2(uv * size.zw), size.zw - 1));
        [unroll] for (int dy = -1; dy <= 1; ++dy) [unroll] for (int dx = -1; dx <= 1; ++dx) {
            const int2 at = clamp(center + int2(dx, dy), int2(0, 0), int2(size.zw) - 1);
            const float depth = abs(Distance(depthA.Load(int3(at, 0)), planesA) - expected) / (Tolerance * expected + Slack);
            best.x = min(best.x, depth);
            if (depth <= 1) best.y = min(best.y, dot(abs(colorA.SampleLevel(linearClamp, (at + 0.5) / float2(size.zw), 0).rgb - color), 1.0 / 3));
        }
    }
    return best;
}
// Which motion a B pixel at uv, p in B's eye space, follows: the one under which A saw it at its distance. A near pixel
// (the cockpit, the car in a chase view) has A's distance under its own motion only. Far ones and the road (the same
// depth at a pixel from frame to frame) have it under both: they are the world, unless the colour is clearly the car's
// (by 0.05: the car's shadow on the road). Colour never decides alone, because a thin wire's colour changes from frame
// to frame as TAA blends it with what is behind. Where A saw it under neither (uncovered since, or animated), the motion
// that moves it less from B to G: a wrong world motion throws a near pixel across the picture, a wrong car motion leaves
// a far one a few pixels behind.
uint Motion(float2 uv, float4 p) {
    uint motion = 0;
    if (flags.x) {
        const float3 color = colorB.SampleLevel(linearClamp, uv, 0).rgb;
        const float2 world = Match(mul(p, bToA[0]).xyz, color), car = Match(mul(p, bToA[1]).xyz, color);
        const float3 inWorld = mul(p, bToG[0]).xyz, inCar = mul(p, bToG[1]).xyz;
        if (world.x <= 1 && car.x <= 1) motion = car.y < world.y - 0.05 ? 1 : 0;
        else if (world.x <= 1) motion = 0;
        else if (car.x <= 1) motion = 1;
        else if (inWorld.z > -1e-3) motion = 1;
        else if (inCar.z > -1e-3) motion = 0;
        else motion = length(Project(inCar, fovG) - uv) <= length(Project(inWorld, fovG) - uv) ? 1 : 0;
    }
    return motion;
}
bool Agrees(Texture2D<float> depth, float4 planes, float2 uv, float distance) {
    return abs(Distance(DepthAt(depth, uv), planes) - distance) <= Tolerance * distance + Slack;
}

// What neither pair saw: B's nearest pixel along the row that is at least as far as the point (the background the
// foreground uncovered), stretched; B's own pixel when there is none within 32.
float4 Background(float2 uvB, float expected) {
    const float step = 1.0 / size.x, wanted = expected * (1 - Tolerance) - Slack;
    float found = 0;
    [loop] for (int k = 1; k <= 32 && found == 0; ++k) {
        const float right = uvB.x + k * step, left = uvB.x - k * step;
        if (right < 1 && Distance(DepthAt(depthB, float2(right, uvB.y)), planesB) >= wanted) found = right;
        else if (left >= 0 && Distance(DepthAt(depthB, float2(left, uvB.y)), planesB) >= wanted) found = left;
    }
    return colorB.SampleLevel(linearClamp, float2(found != 0 ? found : uvB.x, uvB.y), 0);
}

[RootSignature(ROOT)] [numthreads(8, 8, 1)]
void clear(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= size.xy)) return;
    keys[id.xy] = 0;
}

[RootSignature(ROOT)] [numthreads(8, 8, 1)]
void splat(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= size.xy)) return;
    const float2 uv = (id.xy + 0.5) / size.xy;
    const float4 p = float4(EyePoint(uv, fovB, Distance(DepthAt(depthB, uv), planesB)), 1);
    const uint motion = Motion(uv, p);
    const float3 q = mul(p, bToG[motion]).xyz;
    if (q.z > -1e-3) return;
    const float2 at = Project(q, fovG);
    if (!Inside(at)) return;
    // The nearest wins: 1 / distance as a positive float orders like its bits; the lowest bit carries the motion.
    const uint key = max(asuint(1.0 / -q.z) & ~1u, 2u) | motion;
    // The pixel's whole footprint in G: its corners moved the same way at its own distance. A surface G sees larger than B
    // did (coming closer, passing by) then has no gaps for what is behind it to show through. At most 5x5 pixels.
    const float distance = -p.z;
    const int2 center = int2(at * size.xy);
    float2 lo = at * size.xy, hi = lo;
    [unroll] for (int c = 0; c < 4; ++c) {
        const float2 corner = (id.xy + float2(c & 1, c >> 1)) / size.xy;
        const float3 r = mul(float4(EyePoint(corner, fovB, distance), 1), bToG[motion]).xyz;
        if (r.z < -1e-3) { const float2 g = Project(r, fovG) * size.xy; lo = min(lo, g); hi = max(hi, g); }
    }
    const int2 first = clamp(min(int2(ceil(lo - 0.5)), center), max(center - 2, 0), center);
    const int2 last = clamp(max(int2(floor(hi - 0.5)), center), center, min(center + 2, int2(size.xy) - 1));
    [loop] for (int y = first.y; y <= last.y; ++y)
        [loop] for (int x = first.x; x <= last.x; ++x) InterlockedMax(keys[uint2(x, y)], key);
}

[RootSignature(ROOT)] [numthreads(8, 8, 1)]
void fill(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= size.xy)) return;
    uint key = keys[id.xy];
    if (key == 0) {
        // The first surface in each of eight directions, and the farthest of those: a crack inside a surface finds only
        // that surface, a hole a foreground uncovered finds the background beyond it too.
        const int2 directions[8] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1), int2(1, 1), int2(-1, -1), int2(1, -1), int2(-1, 1) };
        const int radii[10] = { 1, 2, 3, 4, 6, 8, 12, 16, 24, 32 };
        uint farthest = 0xffffffff;
        [loop] for (int i = 0; i < 8; ++i) {
            [loop] for (int r = 0; r < 10; ++r) {
                const int2 at = int2(id.xy) + directions[i] * radii[r];
                if (any(at < 0) || any(at >= int2(size.xy))) break;
                const uint other = keys[at];
                if (other != 0) { farthest = min(farthest, other); break; }
            }
        }
        if (farthest != 0xffffffff) key = farthest;
    }
    filled[id.xy] = key;
}

[RootSignature(ROOT)] [numthreads(8, 8, 1)]
void resolve(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= size.xy)) return;
    const float2 uv = (id.xy + 0.5) / size.xy;
    const uint key = filled[id.xy];
    // Nothing near landed here: the world at the far plane (only the view's turn).
    const uint motion = key ? (key & 1u) : 0u;
    const float distance = key ? 1.0 / asfloat(key & ~1u) : planesB.y;
    const float4 p = float4(EyePoint(uv, fovG, distance), 1);
    const float3 inB = mul(p, gToB[motion]).xyz;
    const float2 uvB = Project(inB, fovB);
    float4 color;
    if (inB.z < -1e-3 && Inside(uvB) && (!key || Agrees(depthB, planesB, uvB, -inB.z))) {
        color = colorB.SampleLevel(linearClamp, uvB, 0);
    } else {
        // B hides it (or it is outside B): A may have seen it.
        const float3 inA = mul(p, gToA[motion]).xyz;
        const float2 uvA = Project(inA, fovA);
        if (flags.x && inA.z < -1e-3 && Inside(uvA) && Agrees(depthA, planesA, uvA, -inA.z)) color = colorA.SampleLevel(linearClamp, uvA, 0);
        else color = Background(inB.z < -1e-3 ? saturate(uvB) : uv, key ? -inB.z : planesB.y);
    }
    output[id.xy] = float4(color.rgb, 1);
}
