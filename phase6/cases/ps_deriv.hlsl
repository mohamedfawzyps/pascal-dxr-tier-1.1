// 0.94.0: a derivative after the query of what it found. A helper lane has
// no node of its own, so the split writes one for it (helper nodes): every
// lane of a quad writes its neighbours' nodes from QuadReadAcross of their
// words. Refused by name from 0.91.0 to 0.93.0.
RaytracingAccelerationStructure scene : register(t0);
float4 main(float4 pos : SV_Position) : SV_Target {
    RayDesc r;
    r.Origin = float3(pos.x / 64.0 - 1.0, pos.y / 64.0 - 1.0, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const float t = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedRayT() : 0.0;
    return float4(t, ddx(t), 0, 1);
}
