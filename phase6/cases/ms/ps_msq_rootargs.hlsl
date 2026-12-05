// 0.123.0: ps_rootargs.hlsl behind a mesh shader (pstest --ms ms_plain.hlsl
// --rootargs): an indirect DispatchMesh whose signature sets b0's two
// constants and the root CBV at b1 per command.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint A0; uint A1; };
cbuffer T : register(b1) { float4 thr[4]; };
float4 main(float4 pos : SV_Position, float4 v : TEXCOORD0, nointerpolation uint d : PRIMDATA) : SV_Target {
    RayDesc r;
    r.Origin = float3(v.x * 3.0 - 1.5 + (A0 & 7) * 0.05, v.y * 3.0 - 1.5 + (d & 3) * 0.04, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    while (q.Proceed()) {
        const float2 b = q.CandidateTriangleBarycentrics();
        const float4 t = thr[q.CandidatePrimitiveIndex() & 3];
        if (b.x < t.x + t.y * b.y) q.CommitNonOpaqueTriangleHit();
    }
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    return float4(hit ? q.CommittedRayT() : -1.0, (float)A1 + (d & 1), pos.z, hit ? q.CommittedTriangleBarycentrics().x : 0.0);
}
