// 0.116.0: ms_asq.hlsl declaring the payload and never reading it: its
// ray from its group id alone (the amplification group is not known to it).
// Was: a RayQuery MESH shader behind an amplification shader
// (pstest --ms phase6/cases/ms/ms_asq.hlsl --as phase6/cases/ms/as_pay.hlsl):
// the payload read before its query (the ray's origin) and after it (the
// vertex's depth), its group id in both. Each mesh group a cell of its
// amplification group's 4 x 4, of a 16 x 16 grid.
RaytracingAccelerationStructure scene : register(t0);
struct Pay { float h[16]; uint base; uint w; };
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, in payload Pay pay, out vertices VO verts[4],
          out indices uint3 tris[2]) {
    const uint cellIdx = (g.y * 4 + g.x) * 5;
    const uint2 cell = uint2(cellIdx % 16, cellIdx / 16);
    const float2 c = (float2(cell) + float2(t & 1, t >> 1)) / 16.0;
    RayDesc r;
    r.Origin = float3(c.x * 3.2 - 1.6 + t * 0.01, c.y * 3.2 - 1.6, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const float h = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : -1.0;
    SetMeshOutputCounts(4, 2);
    VO o;
    o.p = float4(-0.9 + 1.8 * c, 0.2 + 0.6 * frac((g.x + g.y) / 7.0), 1);
    o.v = float4(c, h, t);
    verts[t] = o;
    if (t < 2) tris[t] = t == 0 ? uint3(0, 1, 2) : uint3(1, 3, 2);
}
