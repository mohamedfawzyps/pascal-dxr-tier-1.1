// 0.117.0: ms_asqps.hlsl with its query in a loop (1 or 2 rounds a thread),
// beside a RayQuery pixel shader (--ps ps_msq.hlsl): the key written in part F.
RaytracingAccelerationStructure scene : register(t0);
struct Pay { float h[16]; uint base; uint w; };
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
struct PO { nointerpolation uint d : PRIMDATA; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, in payload Pay pay, out vertices VO verts[4],
          out indices uint3 tris[3], out primitives PO prims[3]) {
    const uint cellIdx = pay.base + g.y * 4 + g.x;
    const uint2 cell = uint2(cellIdx % 16, cellIdx / 16);
    const float2 c = (float2(cell) + 0.5 + (float2(t & 1, t >> 1) - 0.5) * 1.6) / 16.0;
    float h = 0;
    for (uint i = 0; i < 1 + (t & 1); ++i) {
        RayDesc r;
        r.Origin = float3(c.x * 3.2 - 1.6 + pay.h[t] * 0.05 + i * 0.01, c.y * 3.2 - 1.6, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        q.Proceed();
        h += q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : -1.0;
    }
    SetMeshOutputCounts(4, 3);
    VO o;
    o.p = float4(-0.9 + 1.8 * c, 0.2 + 0.6 * pay.h[(g.y * pay.w + g.x) & 15], 1);
    o.v = float4(c, h, t);
    verts[t] = o;
    if (t < 3) {
        tris[t] = t == 0 ? uint3(0, 1, 2) : t == 1 ? uint3(1, 3, 2) : uint3(0, 1, 2);
        prims[t].d = cellIdx * 4 + t;
    }
}
