// 0.91.0: the query on one side of a branch, and a discard before it; the
// alpha-tested query, so the Proceed body becomes an any-hit.
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
float4 main(float4 pos : SV_Position, uint prim : SV_PrimitiveID) : SV_Target {
    if (((uint)pos.x + (uint)pos.y * 3) % 11 == 0) discard;
    float t = -2.0, b = 0.0;
    [branch] if (pos.x > W * 0.3) {
        RayDesc r;
        r.Origin = float3((pos.x / W) * 3.0 - 1.5 - prim * 0.2, (1.0 - pos.y / H) * 3.0 - 1.5, 2.0);
        r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
        RayQuery<RAY_FLAG_NONE> q;
        q.TraceRayInline(scene, 0, 0xFF, r);
        while (q.Proceed()) {
            if (q.CandidateTriangleBarycentrics().x < 0.6) q.CommitNonOpaqueTriangleHit();
        }
        if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) { t = q.CommittedRayT(); b = q.CommittedTriangleBarycentrics().y; }
    }
    return float4(t, (float)prim, pos.z, b);
}
