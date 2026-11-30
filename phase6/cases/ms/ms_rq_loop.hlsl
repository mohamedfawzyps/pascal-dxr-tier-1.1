// 0.109.0: ms_rq.hlsl with its query in a loop (1 to 3 rounds a thread), so
// the mesh stage runs in rounds and part F writes its outputs, under a
// RayQuery pixel shader.
RaytracingAccelerationStructure scene : register(t0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
struct PO { nointerpolation uint d : PRIMDATA; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, out vertices VO verts[4], out indices uint3 tris[3],
          out primitives PO prims[3]) {
    const float2 c = (float2(g.xy) + 0.5 + (float2(t & 1, t >> 1) - 0.5) * 1.6) / 16.0;
    float h = 0;
    for (uint k = 0; k < 1 + ((g.x + t) % 3); ++k) {
        RayDesc r;
        r.Origin = float3(c.x * 3.2 - 1.6 + k * 0.1, c.y * 3.2 - 1.6, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        q.Proceed();
        h += q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : -0.5;
    }
    SetMeshOutputCounts(4, 3);
    VO o;
    o.p = float4(-0.9 + 1.8 * c, 0.2 + 0.6 * frac((g.x * 7 + g.y * 3) / 16.0), 1);
    o.v = float4(c, h, t);
    verts[t] = o;
    if (t < 3) {
        tris[t] = t == 0 ? uint3(0, 1, 2) : t == 1 ? uint3(1, 3, 2) : uint3(0, 1, 2);
        prims[t].d = (g.y * 16 + g.x) * 4 + t;
    }
}
