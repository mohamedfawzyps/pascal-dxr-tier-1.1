// 0.102.0: ds_fold.hlsl with an output no pixel shader here reads, NORMAL0,
// for stream output naming it (pstest --soextra): the pass-through geometry
// shader the shim adds behind tessellation has to carry it.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[3] : SV_TessFactor; float i : SV_InsideTessFactor; };
struct DO { float4 p : SV_Position; float2 uv : TEXCOORD0; float3 n : NORMAL0; };
[domain("tri")]
DO main(PC pc, float3 b : SV_DomainLocation, const OutputPatch<VI, 3> cp) {
    DO o;
    o.p = cp[0].p * b.x + cp[1].p * b.y + cp[2].p * b.z;
    o.p.x = o.p.x * 0.5 - 0.5 + 2.0 * min(b.x, 0.5);
    o.p.z = saturate(o.p.z + 0.125 * b.x + 0.0625 * b.y);
    o.uv = b.xy;
    o.n = float3(b.z, cp[1].p.x, 0.25 + b.x * b.y);
    return o;
}
