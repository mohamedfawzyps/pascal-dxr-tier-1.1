// 0.99.0: ps_gs.hlsl's query as a compute shader, for pstest --replay: every
// pixel ps_gs_ctl.hlsl drew (x past the clear value, -9) gets ps_gs's output
// for the fragment that won it there, in place. The arithmetic is ps_gs's.
RaytracingAccelerationStructure scene : register(t0);
RWStructuredBuffer<float4> img : register(u0);
cbuffer C : register(b0) { uint W; uint H; };
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (id.x >= W * H) return;
    const float4 c = img[id.x];
    if (c.x <= -8.5) return;
    const float2 uv = float2(c.x, c.w);
    RayDesc r;
    r.Origin = float3(uv.x * 3.0 - 1.5, uv.y * 3.0 - 1.5, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    img[id.x] = float4(hit ? q.CommittedRayT() : -1.0, uv.x + uv.y, c.z,
                       hit ? q.CommittedTriangleBarycentrics().x : 0.0);
}
