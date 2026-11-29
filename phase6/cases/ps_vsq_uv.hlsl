// 0.101.0: a RayQuery pixel shader behind a RayQuery vertex shader writing a
// two-component texture coordinate (vsq_plain), before tessellation or a
// geometry shader. Its ray from its pixel and that coordinate.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    RayDesc r;
    r.Origin = float3((pos.x / W) * 3.0 - 1.5 + uv.x * 0.5, (1.0 - pos.y / H) * 3.0 - 1.5 + uv.y * 0.3, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    return float4(hit ? q.CommittedRayT() : -1.0, uv.x, pos.z, hit ? q.CommittedTriangleBarycentrics().x : uv.y);
}
