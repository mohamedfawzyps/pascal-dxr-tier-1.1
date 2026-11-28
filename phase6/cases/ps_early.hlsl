// 0.96.0: a RayQuery pixel shader returning before its query on one path.
// DXC merges the two returns into one exit after the query (every output is
// written there, in part B), so this is the path-around shape of 0.87.0;
// an output written BEFORE the query is phase6/cases/hand/ps_out.ll.
RaytracingAccelerationStructure scene : register(t0);
float4 main(float4 pos : SV_Position, uint prim : SV_PrimitiveID) : SV_Target {
    if (prim == 1 && pos.x < 40.0)
        return float4(-2.0, (float)prim, pos.z, pos.y / 128.0);
    RayDesc r;
    r.Origin = float3(pos.x / 64.0 - 1.0 + prim * 0.25, pos.y / 64.0 - 1.0, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    return float4(hit ? q.CommittedRayT() : -1.0, (float)prim, pos.z, hit ? q.CommittedTriangleBarycentrics().x : 0.0);
}
