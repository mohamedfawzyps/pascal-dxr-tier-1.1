// Plan step 6 c: a RayQuery vertex shader with its query in a loop of a trip
// count that varies by vertex (rounds of A, Q and B over the draw, part F
// writing the outputs), its rays moved each iteration.
RaytracingAccelerationStructure scene : register(t0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
VO main(float4 p : POSITION, uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    VO o;
    o.p = p;
    o.p.x += iid * 0.1;
    o.p.z = 0.5 - 0.2 * iid;
    float acc = 0;
    const uint n = 1 + vid % 3;
    for (uint k = 0; k < n; ++k) {
        RayDesc r;
        r.Origin = float3(p.x * 1.5 + k * 0.2, p.y * 1.5 + iid * 0.3, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        q.Proceed();
        acc += q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedTriangleBarycentrics().x * (k + 1) : -0.25;
    }
    o.v = float4(acc, (float)n, iid, 1);
    return o;
}
