// Plan step 6 (0.91.0): a RayQuery pixel shader, its ray from its pixel and
// primitive, as phase6/pstest.cpp's probe.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
float4 main(float4 pos : SV_Position, uint prim : SV_PrimitiveID) : SV_Target {
    RayDesc r;
    r.Origin = float3((pos.x / W) * 3.0 - 1.5 + prim * 0.25, (1.0 - pos.y / H) * 3.0 - 1.5, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    return float4(hit ? q.CommittedRayT() : -1.0, (float)prim, pos.z, hit ? q.CommittedTriangleBarycentrics().x : 0.0);
}
