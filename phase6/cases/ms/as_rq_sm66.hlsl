// 0.110.0 (Shader Model 6.6): a RayQuery AMPLIFICATION shader (pstest --as, its own
// DispatchMesh of 16 x 16 groups from 4 x 4 of its own): each thread one cell,
// its query's result in the payload the mesh shader reads.
RaytracingAccelerationStructure scene : register(t0);
struct Pay { float h[16]; uint base; };
groupshared Pay pay;
[numthreads(16, 1, 1)]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID) {
    const uint2 cell = uint2(g.x * 4 + (t & 3), g.y * 4 + (t >> 2));
    RayDesc r;
    r.Origin = float3((cell.x + 0.5) / 16.0 * 3.2 - 1.6, (cell.y + 0.5) / 16.0 * 3.2 - 1.6, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    pay.h[t] = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : -1.0;
    if (t == 0) pay.base = (g.y * 4 + g.x) * 16;
    DispatchMesh(4, 4, 1, pay);
}
