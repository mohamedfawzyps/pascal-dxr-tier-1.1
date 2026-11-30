// 0.113.0: ms_asq.hlsl behind as_pay64.hlsl, its payload's 64-bit fields
// read before the query (the base, from a uint64_t) and after it (a double).
RaytracingAccelerationStructure scene : register(t0);
struct Pay { double d[4]; uint64_t q; float h[16]; };
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, in payload Pay pay, out vertices VO verts[4],
          out indices uint3 tris[2]) {
    const uint base = (uint)(pay.q >> 32), w = (uint)(pay.q & 0xFFFFFFFF);
    const uint cellIdx = base + g.y * 4 + g.x;
    const uint2 cell = uint2(cellIdx % 16, cellIdx / 16);
    const float2 c = (float2(cell) + float2(t & 1, t >> 1)) / 16.0;
    RayDesc r;
    r.Origin = float3(c.x * 3.2 - 1.6 + pay.h[t] * 0.05, c.y * 3.2 - 1.6, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const float h = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : -1.0;
    SetMeshOutputCounts(4, 2);
    VO o;
    o.p = float4(-0.9 + 1.8 * c, 0.2 + 0.6 * (float)frac(pay.d[(g.y * w + g.x) & 3]), 1);
    o.v = float4(c, h, t);
    verts[t] = o;
    if (t < 2) tris[t] = t == 0 ? uint3(0, 1, 2) : uint3(1, 3, 2);
}
