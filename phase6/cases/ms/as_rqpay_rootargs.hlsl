// 0.124.0: as_rqpay.hlsl (with ms_asq_rootargs.hlsl) with root arguments (pstest --rootargs: b0's two constants and
// the root CBV at b1 per command of an indirect DispatchMesh): its query's
// Proceed loop commits by thresholds read from b1, its ray moved by A0, and
// A1 in what it writes after the query.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint A0; uint A1; };
cbuffer T : register(b1) { float4 thr[4]; };
struct Pay { float h[16]; uint base; uint w; };
groupshared Pay pay;
groupshared uint gh;
[numthreads(16, 1, 1)]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID) {
    if (t == 0) pay.base = (g.y * 4 + g.x) * 16;
    const uint2 cell = uint2(g.x * 4 + (t & 3), g.y * 4 + (t >> 2));
    RayDesc r;
    r.Origin = float3((cell.x + 0.5) / 16.0 * 3.2 - 1.6 + (A0 & 7) * 0.05, (cell.y + 0.5) / 16.0 * 3.2 - 1.6, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    while (q.Proceed()) {
        const float2 b = q.CandidateTriangleBarycentrics();
        const float4 th = thr[q.CandidatePrimitiveIndex() & 3];
        if (b.x < th.x + th.y * b.y) q.CommitNonOpaqueTriangleHit();
    }
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    pay.h[t] = hit ? frac(q.CommittedRayT() * 3.7 + t * 0.1 + A1 * 0.01) : frac((g.x * 5 + g.y * 11 + t * 3) / 17.0);
    if (t == 0) { pay.w = 1 + (g.x + g.y) % 4; gh = hit ? 1 + (g.x * 3 + g.y) % 4 : 2; }
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh(pay.w, gh, 1, pay);
}
