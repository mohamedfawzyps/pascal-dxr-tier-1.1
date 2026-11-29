// Plan step 6 c: a RayQuery vertex shader that reads neither SV_VertexID nor
// SV_InstanceID (the split adds both to its inputs for the key), at Shader
// Model 6.5; its query an alpha-tested Proceed loop, its outputs a texture
// coordinate of two components (as hs_tri, ds_fold and gs_dup take).
RaytracingAccelerationStructure scene : register(t0);
struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
VO main(float4 p : POSITION) {
    VO o;
    o.p = p;
    RayDesc r;
    r.Origin = float3(p.x * 1.5, p.y * 1.5, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_NONE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    while (q.Proceed()) {
        if (q.CandidateTriangleBarycentrics().x > 0.2) q.CommitNonOpaqueTriangleHit();
    }
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    o.uv = float2(hit ? q.CommittedTriangleBarycentrics().x : -0.5, hit ? q.CommittedRayT() * 0.25 : p.y);
    return o;
}
