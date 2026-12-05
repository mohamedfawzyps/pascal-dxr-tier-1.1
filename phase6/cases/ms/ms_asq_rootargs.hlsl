// 0.124.0: ms_asq.hlsl (behind as_pay.hlsl or as_rqpay_rootargs.hlsl) with root arguments (pstest --rootargs: b0's two constants and
// the root CBV at b1 per command of an indirect DispatchMesh): its query's
// Proceed loop commits by thresholds read from b1, its ray moved by A0, and
// A1 in what it writes after the query.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint A0; uint A1; };
cbuffer T : register(b1) { float4 thr[4]; };
struct Pay { float h[16]; uint base; uint w; };
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, in payload Pay pay, out vertices VO verts[4],
          out indices uint3 tris[2]) {
    const uint cellIdx = pay.base + g.y * 4 + g.x;
    const uint2 cell = uint2(cellIdx % 16, cellIdx / 16);
    const float2 c = (float2(cell) + float2(t & 1, t >> 1)) / 16.0;
    RayDesc r;
    r.Origin = float3(c.x * 3.2 - 1.6 + pay.h[t] * 0.05 + (A0 & 7) * 0.05, c.y * 3.2 - 1.6, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    while (q.Proceed()) {
        const float2 b = q.CandidateTriangleBarycentrics();
        const float4 th = thr[q.CandidatePrimitiveIndex() & 3];
        if (b.x < th.x + th.y * b.y) q.CommitNonOpaqueTriangleHit();
    }
    const float h = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : -1.0;
    SetMeshOutputCounts(4, 2);
    VO o;
    o.p = float4(-0.9 + 1.8 * c, 0.2 + 0.6 * pay.h[(g.y * pay.w + g.x) & 15], 1);
    o.v = float4(c, h, t + A1);
    verts[t] = o;
    if (t < 2) tris[t] = t == 0 ? uint3(0, 1, 2) : uint3(1, 3, 2);
}
