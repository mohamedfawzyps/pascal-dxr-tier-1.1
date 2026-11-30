// 0.106.0: the query in a loop of a mesh shader, its indices written before
// the loop in an if-then, a per-primitive SV_CullPrimitive after it from
// what the loop found: part F writes both, the indices only for the threads
// that wrote them.
RaytracingAccelerationStructure scene : register(t0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
struct PO { bool cull : SV_CullPrimitive; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, out vertices VO verts[4], out indices uint3 tris[2],
          out primitives PO prims[2]) {
    SetMeshOutputCounts(4, 2);
    const float2 c = float2(g.x + (t & 1), g.y + (t >> 1)) / 16.0;
    const float2 xy = -0.9 + 1.8 * c;
    if (t < 2) tris[t] = t == 0 ? uint3(0, 1, 2) : uint3(1, 3, 2);
    uint hits = 0;
    float last = -1;
    const uint n = 1 + (t * 2 + g.x) % 3;
    [loop] for (uint it = 0; it < n; ++it) {
        RayDesc r;
        r.Origin = float3(xy.x * 1.6 + 0.04 * it, xy.y * 1.6 - 0.02 * it, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        q.Proceed();
        if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
            hits++;
            last = q.CommittedRayT();
        }
    }
    VO o;
    o.p = float4(xy, 0.5, 1);
    o.v = float4(last, hits, n, t);
    verts[t] = o;
    if (t < 2) prims[t].cull = hits == 0 && (g.x + g.y) % 2 == 0;
}
