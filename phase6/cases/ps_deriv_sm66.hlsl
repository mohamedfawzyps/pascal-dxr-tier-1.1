// 0.94.0: helper nodes at Shader Model 6.6, both derivatives, of the query's
// result and of a product with a value carried from before the query (a
// cbuffer read, which part B does not make again), the ray from the
// primitive too.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
float4 main(float4 pos : SV_Position, uint prim : SV_PrimitiveID) : SV_Target {
    const float w = (float)W * 0.01;
    RayDesc r;
    r.Origin = float3(pos.x / 64.0 - 1.0 + prim * 0.25, pos.y / 64.0 - 1.0, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    const float t = hit ? q.CommittedRayT() : 0.0;
    const float b = hit ? q.CommittedTriangleBarycentrics().x * w : 0.0;
    return float4(t, ddx(t), ddy(b), (float)prim);
}
