// 0.123.0 (Shader Model 6.6): ps_rootargs.hlsl, an indirect draw whose signature sets root arguments (pstest
// --rootargs): b0's two constants and the root CBV at b1, each command its
// own. The ray reads b0 before the query (part A); the Proceed body reads b1
// at a row only the candidate gives (the query part); the output reads b0
// after it (part B). So every part needs the command's own values.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint A0; uint A1; };
cbuffer T : register(b1) { float4 thr[4]; };
float4 main(float4 pos : SV_Position, uint prim : SV_PrimitiveID) : SV_Target {
    RayDesc r;
    r.Origin = float3((pos.x / 128.0) * 3.0 - 1.5 + (A0 & 7) * 0.05, (1.0 - pos.y / 128.0) * 3.0 - 1.5, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    while (q.Proceed()) {
        const float2 b = q.CandidateTriangleBarycentrics();
        const float4 t = thr[q.CandidatePrimitiveIndex() & 3];
        if (b.x < t.x + t.y * b.y) q.CommitNonOpaqueTriangleHit();
    }
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    return float4(hit ? q.CommittedRayT() : -1.0, (float)A1 + prim, pos.z, hit ? q.CommittedTriangleBarycentrics().x : 0.0);
}
