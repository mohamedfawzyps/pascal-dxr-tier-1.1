// 0.104.0: a RayQuery mesh shader with an alpha-tested Proceed loop (a
// generated any-hit), its output count set first.
RaytracingAccelerationStructure scene : register(t0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, out vertices VO verts[4], out indices uint3 tris[2]) {
    SetMeshOutputCounts(4, 2);
    const float2 c = float2(g.x + (t & 1), g.y + (t >> 1)) / 16.0;
    const float2 xy = -0.9 + 1.8 * c;
    RayDesc r;
    r.Origin = float3(xy.x * 1.6 + t * 0.05, xy.y * 1.6, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    while (q.Proceed()) {
        const float2 b = q.CandidateTriangleBarycentrics();
        if (b.x > 0.2 + 0.1 * (g.x & 3))
            q.CommitNonOpaqueTriangleHit();
    }
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    VO o;
    o.p = float4(xy, 0.5, 1);
    o.v = float4(hit ? q.CommittedRayT() : -1.0, hit ? q.CommittedTriangleBarycentrics().x : 0.0,
                 hit ? q.CommittedTriangleBarycentrics().y : 0.0, t);
    verts[t] = o;
    if (t < 2) tris[t] = t == 0 ? uint3(0, 1, 2) : uint3(1, 3, 2);
}
