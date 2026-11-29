// 0.98.0: a geometry shader before a RayQuery pixel shader, run twice per
// primitive ([instance(2)]). Each invocation emits its triangle, cuts, then
// emits a strip of two triangles moved by the invocation and the emit, so
// primitives from one input triangle overlap at a pixel: SV_PrimitiveID
// cannot tell them apart, the key has to. The texture coordinate is moved
// with them, so overlapping primitives trace different rays.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct GO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
[maxvertexcount(7)]
[instance(2)]
void main(triangle VI v[3], uint gi : SV_GSInstanceID, inout TriangleStream<GO> s) {
    const float2 d = float2(0.07, 0.05) * gi;
    for (uint i = 0; i < 3; ++i) {
        GO o; o.p = v[i].p; o.p.xy += d; o.p.z = saturate(o.p.z + 0.02 * gi); o.uv = v[i].uv + d; s.Append(o);
    }
    s.RestartStrip();
    const float2 c = (v[0].p.xy + v[1].p.xy + v[2].p.xy) / 3.0;
    const float2 q[4] = { float2(-0.3, -0.2), float2(-0.3, 0.2), float2(0.1, -0.2), float2(0.1, 0.25) };
    for (uint k = 0; k < 4; ++k) {
        GO o; o.p = float4(c + q[k] * 1.4 + d, saturate(v[0].p.z - 0.05 + 0.01 * k), 1);
        o.uv = v[0].uv + q[k] + d * 2.0; s.Append(o);
    }
}
