// 0.103.0: gs_dup.hlsl counting its invocations and emitted vertices in a
// UAV (pstest's u0, read back by --uavout): a geometry shader runs once a
// primitive, so the counts are fixed, and a split pixel shader behind it
// must not make them run again in its passes.
RWByteAddressBuffer counts : register(u0);
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct GO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
[maxvertexcount(7)]
void main(triangle VI v[3], uint gi : SV_GSInstanceID, inout TriangleStream<GO> s) {
    counts.InterlockedAdd(0, 1);
    for (int k = 0; k < 2; ++k) {
        for (int i = 0; i < 3; ++i) {
            GO o;
            o.p = v[i].p;
            o.p.x += 0.1 * k;
            o.p.z = saturate(o.p.z - 0.05 * k);
            o.uv = v[i].uv + float2(0.1 * k, 0.05 * k);
            s.Append(o);
            counts.InterlockedAdd(4, 1);
        }
        s.RestartStrip();
    }
}
