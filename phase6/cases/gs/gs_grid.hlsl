// Plan step 6 c: gs_dup.hlsl for pstest's grid. gs_dup's strips tie in
// depth across the grid's cells (a query-free control drew 103 pixels apart
// on WARP and the 1070), so here each primitive's depth is its own: instanced,
// a triangle and a strip of two from each, the texture coordinate carried.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct GO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
[maxvertexcount(7)]
[instance(2)]
void main(triangle VI v[3], uint gi : SV_GSInstanceID, uint pid : SV_PrimitiveID, inout TriangleStream<GO> s) {
    const float2 d = float2(0.07, 0.05) * gi;
    const float z = 0.25 + pid * (1.0 / 2048.0) + gi * (1.0 / 4096.0);
    for (uint i = 0; i < 3; ++i) {
        GO o; o.p = v[i].p; o.p.xy += d; o.p.z = z; o.uv = v[i].uv + d; s.Append(o);
    }
    s.RestartStrip();
    const float2 c = (v[0].p.xy + v[1].p.xy + v[2].p.xy) / 3.0;
    const float2 q[4] = { float2(-0.03, -0.02), float2(-0.03, 0.02), float2(0.01, -0.02), float2(0.01, 0.025) };
    for (uint k = 0; k < 4; ++k) {
        GO o; o.p = float4(c + q[k] * 1.4 + d, z + (1.0 / 8192.0), 1);
        o.uv = v[0].uv + q[k] + d * 2.0; s.Append(o);
    }
}
