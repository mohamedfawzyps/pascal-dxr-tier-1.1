// 0.102.0: ps_gs.hlsl with its texture coordinate NOT interpolated, behind
// tessellation: each triangle's value is its leading vertex's. On the 1070 a
// geometry shader behind tessellation gets each triangle's vertices rotated
// by one against the order the pipeline uses without one (measured; WARP
// does not), so the shim's pass-through has to emit them in the device's
// order or the leading vertex changes. Checked by replay
// (ps_flat_ctl.hlsl, ps_gs_replay.hlsl): the tessellator's order is the
// implementation's, so WARP's own image is not the oracle.
RaytracingAccelerationStructure scene : register(t0);
float4 main(float4 pos : SV_Position, nointerpolation float2 uv : TEXCOORD0) : SV_Target {
    RayDesc r;
    r.Origin = float3(uv.x * 3.0 - 1.5, uv.y * 3.0 - 1.5, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    return float4(hit ? q.CommittedRayT() : -1.0, uv.x + uv.y, pos.z, hit ? q.CommittedTriangleBarycentrics().x : 0.0);
}
