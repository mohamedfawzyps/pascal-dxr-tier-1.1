// 0.104.0: a RayQuery mesh shader with groupshared memory and barriers on
// both sides of its query: the group's corners shared before it (each
// thread's ray from its neighbour's corner), and each thread's result shared
// after it (each vertex coloured by its neighbour's hit), so the split saves
// the group's array across the query and B reads what other threads wrote.
RaytracingAccelerationStructure scene : register(t0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
groupshared float2 corner[4];
groupshared float4 res[4];
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, out vertices VO verts[4], out indices uint3 tris[2]) {
    const float2 c = float2(g.x + (t & 1), g.y + (t >> 1)) / 16.0;
    corner[t] = -0.9 + 1.8 * c;
    GroupMemoryBarrierWithGroupSync();
    const float2 n = corner[(t + 1) & 3];
    RayDesc r;
    r.Origin = float3(n.x * 1.6, n.y * 1.6 + (g.y & 1) * 0.1, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    res[t] = float4(hit ? q.CommittedRayT() : -1.0, hit ? q.CommittedTriangleBarycentrics().x : 0.0, t, g.x);
    GroupMemoryBarrierWithGroupSync();
    SetMeshOutputCounts(4, 2);
    VO o;
    o.p = float4(corner[t], 0.5, 1);
    o.v = res[(t + 3) & 3];
    verts[t] = o;
    if (t < 2) tris[t] = t == 0 ? uint3(0, 1, 2) : uint3(1, 3, 2);
}
