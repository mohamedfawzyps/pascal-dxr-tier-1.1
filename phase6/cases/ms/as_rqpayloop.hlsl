// 0.119.0: a RayQuery AMPLIFICATION shader with its query in a loop in front
// of a RayQuery mesh shader (pstest --ms phase6/cases/ms/ms_asq.hlsl --as
// phase6/cases/ms/as_rqpayloop.hlsl): as_rqpay's payload and grid, each
// thread's height summed over 1 to 3 queries (so a group's threads leave the
// loop in different rounds), the grid's height from thread 0's last one. The
// base written before the loop, saved across every round.
RaytracingAccelerationStructure scene : register(t0);
struct Pay { float h[16]; uint base; uint w; };
groupshared Pay pay;
groupshared uint gh;
[numthreads(16, 1, 1)]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID) {
    if (t == 0) pay.base = (g.y * 4 + g.x) * 16;
    const uint2 cell = uint2(g.x * 4 + (t & 3), g.y * 4 + (t >> 2));
    float h = 0;
    bool hit = false;
    for (uint k = 0; k < 1 + (t % 3); ++k) {
        RayDesc r;
        r.Origin = float3((cell.x + 0.5) / 16.0 * 3.2 - 1.6 + k * 0.1, (cell.y + 0.5) / 16.0 * 3.2 - 1.6, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        q.Proceed();
        hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
        h += hit ? q.CommittedRayT() * 3.7 + t * 0.1 : (g.x * 5 + g.y * 11 + t * 3 + k) / 17.0;
    }
    pay.h[t] = frac(h);
    if (t == 0) { pay.w = 1 + (g.x + g.y) % 4; gh = hit ? 1 + (g.x * 3 + g.y) % 4 : 2; }
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh(pay.w, gh, 1, pay);
}
