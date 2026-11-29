// 0.101.0: vsq_base with the instance drawn first in front (pstest --vs),
// so a pixel key without the instance gives the visible fragment the node of
// the instance behind it, written after its own.
// Plan step 6 c: a RayQuery vertex shader (pstest --vs). Its ray from the
// vertex's position, its SV_VertexID and its SV_InstanceID; the result goes
// to the pixel shader as a coordinate, so a vertex that took another's node
// draws a different colour across its triangles.
RaytracingAccelerationStructure scene : register(t0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
VO main(float4 p : POSITION, uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    VO o;
    o.p = p;
    o.p.x += iid * 0.1;
    o.p.z = 0.3 + 0.2 * iid;
    RayDesc r;
    r.Origin = float3(p.x * 1.6 + (vid % 3) * 0.05, p.y * 1.6 + iid * 0.3, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    o.v = float4(hit ? q.CommittedRayT() : -1.0, hit ? q.CommittedTriangleBarycentrics().x : 0.0,
                 hit ? q.CommittedTriangleBarycentrics().y : 0.0, iid);
    return o;
}
