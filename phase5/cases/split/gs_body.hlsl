// Plan step 5 f, second half (0.90.0): a wave op INSIDE the Proceed body.
// An any-hit's lanes are not the compute wave's, so the body cannot become
// one. The query is stepped instead (each Proceed() a search for the next
// candidate, front to back, 0.79.0) and its loop runs in compute, one
// candidate a round, as a query in a loop does (0.88.0): in a round the
// lanes in the body are exactly the threads with that many candidates, as
// in the original. The wave op reads a value the same in every lane of a
// group, so which lanes form a wave does not matter to the result; the
// commit rule is order-free (the nearest committed candidate wins whatever
// the order). Groupshared memory and a barrier around the query. Compiled
// at cs_6_5, and at cs_6_6 as gs_body_sm66.hlsl.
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
    gsJ[gi] = (float)((tid.x * 7 + tid.y * 13) % 17) * 0.015625;
    GroupMemoryBarrierWithGroupSync();
    const float j = gsJ[63 - gi];

    const float2 ndc = float2(((tid.x + 0.5) / width) * 2.0 - 1.0, ((tid.y + 0.5) / height) * 2.0 - 1.0);
    RayDesc ray;
    ray.Origin = float3(ndc * halfExtent + float2(j, 0.0), camZ);
    ray.Direction = float3(0.0, 0.0, -1.0);
    ray.TMin = tMin;
    ray.TMax = tMax;
    RayQuery<RAY_FLAG_NONE> q;
    q.TraceRayInline(scene, RAY_FLAG_NONE, 0xFF, ray);
    while (q.Proceed()) {
        if (q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE) {
            const float2 b = q.CandidateTriangleBarycentrics();
            const float cut = 0.15 + WaveReadLaneFirst(gsJ[5]);   // a wave op in the body
            if (b.x + b.y > cut) q.CommitNonOpaqueTriangleHit();
        }
    }
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;

    GroupMemoryBarrierWithGroupSync();
    Result r;
    r.t = hit ? q.CommittedRayT() : -1.0;
    r.bx = hit ? q.CommittedTriangleBarycentrics().x : 0.0;
    r.by = j + gsJ[gi ^ 1];
    r.hit = hit ? 1u : 0u;
    if (tid.x < width && tid.y < height) outBuf[tid.y * width + tid.x] = r;
}
