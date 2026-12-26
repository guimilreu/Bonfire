// A small ray-traced scene, so that colour, depth and motion are exact at any resolution and sample position.
cbuffer Frame : register(b0) {
    float4 camera;      // position, yaw
    float4 last_camera;
    float2 size;        // of the view, in pixels
    float2 origin;      // of the view in the target
    float2 jitter;      // how far the image moved, in pixels
    float2 last_jitter;
    float2 lens;        // tangent of half the field of view
    float time;
    float last_time;
    int samples;        // per axis
    int cost;           // shadow rays per light
    float exposure;     // multiplies the colour
    float motion_unit;  // 1: motion in pixels
    int reversed;       // depth 1 is near
    int jittered_motion;
    int ui;
    int encoded;        // 1: colour for a monitor, not linear
};

struct Hit { float t; float3 p; float3 n; float3 last; float3 albedo; };

float hash(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.547); }
float3 ball(int i, float t) { return float3(-3.0 + i * 1.5 + 0.8 * sin(t * 2.1 + i * 1.7), 0.7 + 0.35 * sin(t * 1.7 + i), 7.0 + 1.2 * cos(t * 1.3 + i * 2.3)); }

float3 pattern(float2 p)
{
    float2 cell = floor(p), f = frac(p);
    float3 colour = 0.25 + 0.7 * float3(hash(cell), hash(cell + 17.0), hash(cell + 43.0));
    if (f.x < 0.05 || f.y < 0.05) return float3(0.04, 0.04, 0.05);
    float kind = hash(cell + 5.0);
    if (kind > 0.7) { float2 s = frac(f * 6.0); return (s.x < 0.5) != (s.y < 0.5) ? colour : colour * 0.35; }
    if (kind > 0.4) { float2 g = floor(f * 10.0); return hash(g + cell * 31.0) > 0.55 ? float3(0.9, 0.9, 0.85) : colour * 0.5; }
    return colour;
}

float sphere(float3 o, float3 d, float3 c, float r)
{
    float3 v = o - c;
    float b = dot(v, d), h = b * b - dot(v, v) + r * r;
    if (h < 0.0) return -1.0;
    return -b - sqrt(h);
}

float pole(float3 o, float3 d, float2 c, float r)
{
    float2 v = o.xz - c;
    float a = dot(d.xz, d.xz), b = dot(v, d.xz), h = b * b - a * (dot(v, v) - r * r);
    if (h < 0.0) return -1.0;
    float t = (-b - sqrt(h)) / a;
    return o.y + d.y * t < 2.2 ? t : -1.0;
}

bool shadowed(float3 o, float3 d)
{
    bool hit = false;
    [loop] for (int i = 0; i < 5; i++) if (sphere(o, d, ball(i, time), 0.6) > 0.0) hit = true;
    return hit;
}

Hit trace(float3 o, float3 d)
{
    Hit h;
    h.t = 1000.0; h.p = o + d * 1000.0; h.n = -d; h.last = h.p; h.albedo = lerp(float3(0.75, 0.82, 0.9), float3(0.25, 0.45, 0.8), saturate(d.y * 2.0));
    float t = d.y < -0.0001 ? -o.y / d.y : -1.0;
    if (t > 0.0 && t < h.t) { h.t = t; h.p = o + d * t; h.n = float3(0, 1, 0); h.last = h.p; h.albedo = pattern(h.p.xz * 1.5); }
    t = d.z > 0.0001 ? (14.0 - o.z) / d.z : -1.0;
    if (t > 0.0 && t < h.t) { float3 p = o + d * t; if (p.y < 4.0) { h.t = t; h.p = p; h.n = float3(0, 0, -1); h.last = p; h.albedo = pattern(p.xy * 2.0); } }
    [loop] for (int i = 0; i < 5; i++) {
        float3 c = ball(i, time);
        t = sphere(o, d, c, 0.6);
        if (t > 0.0 && t < h.t) {
            h.t = t; h.p = o + d * t; h.n = (h.p - c) / 0.6; h.last = h.p - c + ball(i, last_time);
            h.albedo = frac(h.n.y * 4.0) < 0.5 ? float3(0.9, 0.25 + 0.15 * i, 0.15) : float3(0.95, 0.95, 0.9);
        }
    }
    [loop] for (int j = 0; j < 9; j++) {
        float2 c = float2(-4.0 + j, 5.0);
        t = pole(o, d, c, 0.012);
        if (t > 0.0 && t < h.t) { h.t = t; h.p = o + d * t; h.n = float3((h.p.xz - c) / 0.012, 0).xzy; h.last = h.p; h.albedo = 0.08; }
    }
    return h;
}

// Position in the view, in pixels.
float2 project(float3 p, float4 c)
{
    float s = sin(c.w), k = cos(c.w);
    float3 v = p - c.xyz;
    float3 e = float3(v.x * k - v.z * s, v.y, v.x * s + v.z * k);
    return (float2(e.x, -e.y) / (e.z * lens) * 0.5 + 0.5) * size;
}

float3 ray(float2 pixel)
{
    float2 q = (pixel / size * 2.0 - 1.0) * float2(lens.x, -lens.y);
    float s = sin(camera.w), k = cos(camera.w);
    return normalize(float3(q.x * k + s, q.y, -q.x * s + k));
}

float3 shade(Hit h)
{
    if (h.t >= 1000.0) return h.albedo;
    float light = 0.0;
    int rays = max(cost, 1);
    [loop] for (int i = 0; i < rays; i++) {
        float2 r = float2(cos(i * 2.4), sin(i * 2.4)) * sqrt((i + 0.5) / rays) * 0.05;
        float3 l = normalize(float3(-0.5 + r.x, 0.9, -0.45 + r.y));
        light += shadowed(h.p + h.n * 0.002, l) ? 0.0 : saturate(dot(h.n, l));
    }
    return h.albedo * (0.22 + 0.85 * light / rays);
}

struct Out { float4 colour : SV_Target0; float2 motion : SV_Target1; float depth : SV_Depth; };

float4 full(uint id : SV_VertexID) : SV_Position { return float4(id == 2 ? 3.0 : -1.0, id == 1 ? 3.0 : -1.0, 0.0, 1.0); }

Out scene(float4 position : SV_Position)
{
    Out o;
    float2 pixel = position.xy - origin;
    float3 colour = 0.0;
    [loop] for (int y = 0; y < samples; y++)
        [loop] for (int x = 0; x < samples; x++)
            colour += shade(trace(camera.xyz, ray(pixel - 0.5 + (float2(x, y) + 0.5) / samples - jitter)));
    colour *= exposure / (samples * samples);
    o.colour = float4(encoded ? pow(saturate(colour), 1.0 / 2.2) : colour, 1.0);
    Hit h = trace(camera.xyz, ray(pixel - jitter));
    float2 motion = project(h.last, last_camera) - project(h.p, camera);
    if (jittered_motion) motion += last_jitter - jitter;
    o.motion = motion * motion_unit;
    float s = sin(camera.w), k = cos(camera.w);
    float z = max((h.p.x - camera.x) * s + (h.p.z - camera.z) * k, 0.1);
    o.depth = reversed ? 0.1 / z : 1.0 - 0.1 / z;
    return o;
}

Texture2D<float4> source : register(t0);
SamplerState smooth : register(s0);

// Shows the result, or stretches a small image as a game without a temporal upscaler does. With `ui`, an interface on top.
float4 show(float4 position : SV_Position) : SV_Target
{
    float2 uv = (position.xy - origin) / size;
    float3 c = pow(saturate(source.SampleLevel(smooth, uv * lens, 0).rgb), 1.0 / 2.2);
    if (ui) {
        float2 p = position.xy;
        if (p.x > 24.0 && p.x < 280.0 && p.y > 24.0 && p.y < 64.0) c = p.x < 28.0 + 248.0 * frac(time * 0.2) ? float3(0.9, 0.8, 0.2) : float3(0.1, 0.1, 0.1);
        float2 g = floor((p - float2(24.0, 80.0)) / 3.0);
        if (g.x >= 0.0 && g.x < 80.0 && g.y >= 0.0 && g.y < 7.0 && hash(g + 3.0) > 0.5) c = 1.0;
        float2 m = abs(p - size * 0.5);
        if (min(m.x, m.y) < 1.0 && max(m.x, m.y) < 12.0) c = float3(0.2, 1.0, 0.3);
    }
    return float4(c, 1.0);
}
