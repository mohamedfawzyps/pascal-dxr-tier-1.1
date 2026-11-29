// 0.98.0: a RayQuery pixel shader behind a geometry shader (pstest --gs,
// phase6/cases/gs/gs_dup.hlsl), its ray from the texture coordinate the
// geometry shader moves per emitted primitive. It cannot read SV_PrimitiveID
// (the geometry shader does not write it), so the split's key comes from the
// geometry shader the shim rewrites.
RaytracingAccelerationStructure scene : register(t0);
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
