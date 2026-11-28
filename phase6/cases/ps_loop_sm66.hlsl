// 0.95.0: ps_loop at Shader Model 6.6 (the parts take their handles in the 6.6 form). A RayQuery pixel shader with its query in a loop. The trip count
// depends on the primitive and on what the queries find (a break), so
// invocations leave the loop in different rounds; a discard after the loop.
// The outputs wait in the node for part F, the draw as made.
RaytracingAccelerationStructure scene : register(t0);
float4 main(float4 pos : SV_Position, uint prim : SV_PrimitiveID) : SV_Target {
    float acc = 0.0;
    uint n = 0;
    const float3 o = float3(pos.x / 64.0 - 1.0, pos.y / 64.0 - 1.0, 2.0);
    [loop] for (uint i = 0; i < 3 + (prim & 1); ++i) {
        RayDesc r;
        r.Origin = o + float3(i * 0.15, i * 0.05, 0.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        q.Proceed();
        const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
        const float t = q.CommittedRayT();
        acc += hit ? t : 0.0;
        n += hit ? 1 : 0;
        if (acc > 4.5) break;
    }
    if (n == 0 && (prim & 2) != 0) discard;
    return float4(acc, (float)n, pos.z, (float)prim);
}
