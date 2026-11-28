// Plan step 5 f (0.89.0): a barrier and a wave op BETWEEN the query's ops,
// outside its Proceed body. A groupshared exchange across a barrier sits
// between TraceRayInline and the first Proceed(), its value read in the
// loop body; a wave op sits between the loop and a committed read. Neither
// can run in the raygen the query becomes. The trace moves down to its first
// Proceed() and the committed reads up to where the search ends (the state is
// final there), so both land outside the query's region. Compiled at
// cs_6_5, and at cs_6_6 as gs_mid_sm66.hlsl.
cbuffer CB : register(b0) {
    uint width; uint height; float halfExtent; float camZ;
    float tMin; float tMax; float2 _pad;
};
RaytracingAccelerationStructure scene : register(t0);
struct Result { float t; float bx; float by; uint hit; };
RWStructuredBuffer<Result> outBuf : register(u0);

groupshared float gsJ[64];

[numthreads(8, 8, 1)]
void main(uint3 tid : SV_DispatchThreadID, uint gi : SV_GroupIndex) {
    const float2 ndc = float2(((tid.x + 0.5) / width) * 2.0 - 1.0, ((tid.y + 0.5) / height) * 2.0 - 1.0);
    RayDesc ray;
    ray.Origin = float3(ndc * halfExtent, camZ);
    ray.Direction = float3(0.0, 0.0, -1.0);
    ray.TMin = tMin;
    ray.TMax = tMax;
    RayQuery<RAY_FLAG_NONE> q;
    q.TraceRayInline(scene, RAY_FLAG_NONE, 0xFF, ray);

    // Between the trace and the first Proceed(): a groupshared exchange.
    gsJ[gi] = (float)((tid.x * 7 + tid.y * 13) % 17) * 0.015625;
    GroupMemoryBarrierWithGroupSync();
    const float cut = 0.15 + gsJ[63 - gi];

    while (q.Proceed()) {
        const float2 b = q.CandidateTriangleBarycentrics();
        if (b.x + b.y > cut) q.CommitNonOpaqueTriangleHit();
    }
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;

    // Between the loop and a committed read: a wave op (on a value the same
    // in every lane of a group, so which lanes form a wave does not matter).
    const float w = WaveReadLaneFirst(gsJ[0]);

    Result r;
    r.t = hit ? q.CommittedRayT() : -1.0;
    r.bx = hit ? q.CommittedTriangleBarycentrics().x : 0.0;
    r.by = w + cut;
    r.hit = hit ? 1u : 0u;
    if (tid.x < width && tid.y < height) outBuf[tid.y * width + tid.x] = r;
}
