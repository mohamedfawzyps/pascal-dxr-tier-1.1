// 0.91.0: a RayQuery pixel shader that reads no SV_PrimitiveID (the split adds
// it for its key) and goes on after the query with what it read before: a
// texture coordinate, made again in the part after the query, and a value
// it computed, carried.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    const float k = frac(uv.x * 7.0) + uv.y;
    RayDesc r;
    r.Origin = float3(uv.x * 3.0 - 1.5, uv.y * 3.0 - 1.5, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    const float t = hit ? q.CommittedRayT() : -1.0;
    return float4(t * k, uv.x + uv.y, pos.z, ddx(uv.x) * 128.0);
}
