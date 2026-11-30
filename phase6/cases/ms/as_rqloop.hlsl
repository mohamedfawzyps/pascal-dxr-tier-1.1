// 0.110.0: an amplification shader with its query in a loop, refused by name
// (the rounds would need its DispatchMesh logged for a part F, as 0.106.0
// does for a mesh shader's outputs).
RaytracingAccelerationStructure scene : register(t0);
struct Pay { float h[16]; uint base; };
groupshared Pay pay;
[numthreads(16, 1, 1)]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID) {
    float h = 0;
    for (uint k = 0; k < 1 + (t % 3); ++k) {
        RayDesc r;
        r.Origin = float3((g.x * 4 + (t & 3) + 0.5) / 16.0 * 3.2 - 1.6 + k * 0.1, (g.y * 4 + (t >> 2) + 0.5) / 16.0 * 3.2 - 1.6, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        q.Proceed();
        h += q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : -0.5;
    }
    pay.h[t] = h;
    if (t == 0) pay.base = (g.y * 4 + g.x) * 16;
    DispatchMesh(4, 4, 1, pay);
}
