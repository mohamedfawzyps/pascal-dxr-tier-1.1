// 0.106.0: a mesh output written inside its query's loop, refused by name:
// each round would write it again, and part F replays one write a site.
RaytracingAccelerationStructure scene : register(t0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, out vertices VO verts[4], out indices uint3 tris[2]) {
    SetMeshOutputCounts(4, 2);
    const float2 c = float2(g.x + (t & 1), g.y + (t >> 1)) / 16.0;
    const float2 xy = -0.9 + 1.8 * c;
    verts[t].p = float4(xy, 0.5, 1);
    const uint n = 1 + (t + g.x) % 3;
    [loop] for (uint it = 0; it < n; ++it) {
        RayDesc r;
        r.Origin = float3(xy.x * 1.6 + 0.04 * it, xy.y * 1.6, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        q.Proceed();
        verts[t].v = float4(q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : -1.0, it, 0, t);
    }
    if (t < 2) tris[t] = t == 0 ? uint3(0, 1, 2) : uint3(1, 3, 2);
}
