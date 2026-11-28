// 0.92.0: a RayQuery pixel shader for an instanced draw: its ray from a
// texture coordinate the vertex shader moves per instance, so two instances
// at one pixel with one primitive id trace different rays. Reads no
// SV_PrimitiveID (the split adds it). Not ps_noprim: its frac(uv.x * 7)
// amplifies how WARP and NVIDIA differ in interpolating a moved coordinate
// (measured: 162 pixels apart with no query at all).
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    RayDesc r;
    r.Origin = float3(uv.x * 3.0 - 1.5, uv.y * 3.0 - 1.5, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    return float4(hit ? q.CommittedRayT() : -1.0, uv.x + uv.y, pos.z, hit ? q.CommittedTriangleBarycentrics().x : 0.0);
}
