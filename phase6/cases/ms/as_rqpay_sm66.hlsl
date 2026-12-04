// 0.118.0: a RayQuery AMPLIFICATION shader in front of a RayQuery mesh shader
// (pstest --ms phase6/cases/ms/ms_asq.hlsl --as phase6/cases/ms/as_rqpay.hlsl):
// as_pay's payload and grid, each thread's height from its own query, the
// grid's height from thread 0's (a miss: 2), so the mesh groups the shim
// numbers depend on the queries. The base written before the query, saved
// across it.
RaytracingAccelerationStructure scene : register(t0);
struct Pay { float h[16]; uint base; uint w; };
groupshared Pay pay;
groupshared uint gh;
[numthreads(16, 1, 1)]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID) {
    if (t == 0) pay.base = (g.y * 4 + g.x) * 16;
    const uint2 cell = uint2(g.x * 4 + (t & 3), g.y * 4 + (t >> 2));
    RayDesc r;
    r.Origin = float3((cell.x + 0.5) / 16.0 * 3.2 - 1.6, (cell.y + 0.5) / 16.0 * 3.2 - 1.6, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    pay.h[t] = hit ? frac(q.CommittedRayT() * 3.7 + t * 0.1) : frac((g.x * 5 + g.y * 11 + t * 3) / 17.0);
    if (t == 0) { pay.w = 1 + (g.x + g.y) % 4; gh = hit ? 1 + (g.x * 3 + g.y) % 4 : 2; }
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh(pay.w, gh, 1, pay);
}
