// 0.124.0: ms_rq_loop.hlsl with root arguments (pstest --rootargs: b0's two constants and
// the root CBV at b1 per command of an indirect DispatchMesh): its query's
// Proceed loop commits by thresholds read from b1, its ray moved by A0, and
// A1 in what it writes after the query.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint A0; uint A1; };
cbuffer T : register(b1) { float4 thr[4]; };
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
        r.Origin = float3(c.x * 3.2 - 1.6 + k * 0.1 + (A0 & 7) * 0.05, c.y * 3.2 - 1.6, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_NON_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        while (q.Proceed()) {
            const float2 b = q.CandidateTriangleBarycentrics();
            const float4 th = thr[q.CandidatePrimitiveIndex() & 3];
            if (b.x < th.x + th.y * b.y) q.CommitNonOpaqueTriangleHit();
        }
        h += q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : -0.5;
    }
    SetMeshOutputCounts(4, 3);
    VO o;
    o.p = float4(-0.9 + 1.8 * c, 0.2 + 0.6 * frac((g.x * 7 + g.y * 3) / 16.0), 1);
    o.v = float4(c, h, t + A1);
    verts[t] = o;
    if (t < 3) {
        tris[t] = t == 0 ? uint3(0, 1, 2) : t == 1 ? uint3(1, 3, 2) : uint3(0, 1, 2);
        prims[t].d = (g.y * 16 + g.x) * 4 + t;
    }
}
