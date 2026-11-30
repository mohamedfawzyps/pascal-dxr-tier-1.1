// 0.106.0: ms_loop at Shader Model 6.6. A RayQuery mesh shader with its query in a loop, each thread
// going round 1 to 3 times, so threads of one group leave the loop in
// different rounds. Its output count and positions before the loop, its
// colour after it: the parts run in compute in rounds, and part F, a mesh
// shader, writes every output once from what the rounds logged.
RaytracingAccelerationStructure scene : register(t0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, out vertices VO verts[4], out indices uint3 tris[2]) {
    SetMeshOutputCounts(4, 2);
    const float2 c = float2(g.x + (t & 1), g.y + (t >> 1)) / 16.0;
    const float2 xy = -0.9 + 1.8 * c;
    verts[t].p = float4(xy, 0.5, 1);
    float acc = 0, off = 0;
    uint hits = 0;
    const uint n = 1 + (t + g.x + g.y) % 3;
    [loop] for (uint it = 0; it < n; ++it) {
        RayDesc r;
        r.Origin = float3(xy.x * 1.6 + off, xy.y * 1.6, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_NONE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        while (q.Proceed()) {
            const float2 b = q.CandidateTriangleBarycentrics();
            if (b.x + b.y > 0.25) q.CommitNonOpaqueTriangleHit();
        }
        const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
        acc += (hit ? q.CommittedRayT() : -1.0) * (it + 1);
        hits += hit ? 1u : 0u;
        off += 0.03;
    }
    verts[t].v = float4(acc, hits, n, t);
    if (t < 2) tris[t] = t == 0 ? uint3(0, 1, 2) : uint3(1, 3, 2);
}
