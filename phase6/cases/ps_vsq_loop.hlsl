// 0.101.0: a RayQuery pixel shader with its query in a loop, behind a
// RayQuery vertex shader (pstest --vs ... --ps this): rounds in both stages.
// The trip count from the vertex shader's result, the ray from the pixel.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
float4 main(VO i, uint prim : SV_PrimitiveID) : SV_Target {
    float acc = 0.0;
    const uint n = 1 + ((uint)i.p.x + prim) % 3;
    for (uint k = 0; k < n; ++k) {
        RayDesc r;
        r.Origin = float3((i.p.x / W) * 3.0 - 1.5 + k * 0.2, (1.0 - i.p.y / H) * 3.0 - 1.5 + i.v.w * 0.2, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        q.Proceed();
        if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) acc += q.CommittedRayT() + q.CommittedTriangleBarycentrics().y;
    }
    return float4(acc, i.v.x, i.v.y, (float)n);
}
