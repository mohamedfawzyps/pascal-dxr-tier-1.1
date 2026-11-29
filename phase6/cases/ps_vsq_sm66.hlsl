// 0.101.0, at Shader Model 6.6: a RayQuery pixel shader behind a RayQuery vertex shader (pstest
// --vs phase6\cases\vsq\vsq_base.hlsl --ps this). Its ray from its pixel and
// from what the vertex shader's query found (TEXCOORD0), so a vertex that
// took another's node, or a pixel another's, draws something else.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
float4 main(VO i, uint prim : SV_PrimitiveID) : SV_Target {
    RayDesc r;
    r.Origin = float3((i.p.x / W) * 3.0 - 1.5 + i.v.y * 0.5, (1.0 - i.p.y / H) * 3.0 - 1.5 + i.v.w * 0.2, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    return float4(hit ? q.CommittedRayT() : -1.0, i.v.x, i.v.z, hit ? q.CommittedTriangleBarycentrics().x : prim * 0.01);
}
