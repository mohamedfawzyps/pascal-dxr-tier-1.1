// 0.103.0: a geometry shader whose emitted vertices depend on an atomic's
// result (a slot it takes), so its UAV writes cannot be left out of a split
// pixel shader's passes before the last: refused by name (quiet_stage).
RWByteAddressBuffer counts : register(u0);
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct GO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
[maxvertexcount(3)]
void main(triangle VI v[3], inout TriangleStream<GO> s) {
    uint slot;
    counts.InterlockedAdd(0, 1, slot);
    for (int i = 0; i < 3; ++i) {
        GO o;
        o.p = v[i].p;
        o.uv = v[i].uv + float2((slot & 1) * 0.1, 0);
        s.Append(o);
    }
}
