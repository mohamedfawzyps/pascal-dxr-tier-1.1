// 0.108.0: a RayQuery pixel shader behind a mesh shader (ms_plain.hlsl), its ray
// from its pixel, the interpolated coordinate and the primitive's PRIMDATA.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
float4 main(float4 pos : SV_Position, float4 v : TEXCOORD0, nointerpolation uint d : PRIMDATA) : SV_Target {
    RayDesc r;
    r.Origin = float3(v.x * 3.0 - 1.5 + (d & 3) * 0.2, v.y * 3.0 - 1.5 + ((d >> 2) % 5) * 0.04, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    return float4(hit ? q.CommittedRayT() : -1.0, (float)d, pos.z, hit ? q.CommittedTriangleBarycentrics().x : 0.0);
}
