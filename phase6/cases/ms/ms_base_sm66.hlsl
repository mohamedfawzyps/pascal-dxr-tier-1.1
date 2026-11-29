// 0.104.0: ms_base.hlsl at Shader Model 6.6 (the name). A RayQuery MESH shader (pstest --ms, DispatchMesh(16, 16, 1)):
// each group one cell of a 16 x 16 grid, a thread a corner, its ray from its
// corner, its group and its thread; the result to the pixel shader as a
// coordinate (pstest's grid pixel shader writes it out), so a thread that
// took another's node draws its cell's triangles in a different colour.
RaytracingAccelerationStructure scene : register(t0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, out vertices VO verts[4], out indices uint3 tris[2]) {
    const float2 c = float2(g.x + (t & 1), g.y + (t >> 1)) / 16.0;
    const float2 xy = -0.9 + 1.8 * c;
    RayDesc r;
    r.Origin = float3(xy.x * 1.6 + t * 0.05, xy.y * 1.6 + (g.x & 1) * 0.1, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    SetMeshOutputCounts(4, 2);
    VO o;
    o.p = float4(xy, 0.5, 1);
    o.v = float4(hit ? q.CommittedRayT() : -1.0, hit ? q.CommittedTriangleBarycentrics().x : 0.0,
                 hit ? q.CommittedTriangleBarycentrics().y : 0.0, t);
    verts[t] = o;
    if (t < 2) tris[t] = t == 0 ? uint3(0, 1, 2) : uint3(1, 3, 2);
}
