// 0.108.0: ps_ms.hlsl with an alpha-tested Proceed loop, so the query is drawn
// in rounds behind a mesh shader (part F writing the outputs).
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
float4 main(float4 pos : SV_Position, float4 v : TEXCOORD0, nointerpolation uint d : PRIMDATA) : SV_Target {
    float acc = 0;
    for (uint k = 0; k < (d & 3) + 1; ++k) {
        RayDesc r;
        r.Origin = float3(v.x * 3.0 - 1.5 + k * 0.15 + (d & 3) * 0.07, v.y * 3.0 - 1.5 + ((d >> 2) % 5) * 0.04, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        q.Proceed();
        acc += q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : -0.5;
    }
    return float4(acc, (float)d, pos.z, v.z);
}
