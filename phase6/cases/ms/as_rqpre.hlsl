// 0.110.0: as_rq.hlsl writing its payload before its query too (the base and
// each thread's default), so the payload, a groupshared struct, is saved
// across the split a field at a time; a barrier so every thread's default is
// in before any thread's query result.
RaytracingAccelerationStructure scene : register(t0);
struct Pay { float h[16]; uint base; };
groupshared Pay pay;
[numthreads(16, 1, 1)]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID) {
    const uint2 cell = uint2(g.x * 4 + (t & 3), g.y * 4 + (t >> 2));
    if (t == 0) pay.base = (g.y * 4 + g.x) * 16;
    pay.h[t] = -0.25 * (t & 3);
    GroupMemoryBarrierWithGroupSync();
    RayDesc r;
    r.Origin = float3((cell.x + 0.5) / 16.0 * 3.2 - 1.6, (cell.y + 0.5) / 16.0 * 3.2 - 1.6, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const float h = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : 0.0;
    pay.h[t] += h;
    DispatchMesh(4, 4, 1, pay);
}
