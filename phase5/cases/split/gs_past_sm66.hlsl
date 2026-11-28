// Plan step 5 d (0.87.0): a path around the query that rejoins AFTER where
// the query's control flow does. The query sits in an inner `if`, whose
// false edge joins it at its exit (P, the 0.85.0 case); the outer `if`'s
// else-branch does work of its own in part A and joins only at the outer
// `if`'s end, past P. A thread on it must skip Q and P's code and resume in
// part B at that later block, with the value its edge gives the phi there.
// Groupshared memory and a barrier on both sides, both conditions divergent
// within a group. Compiled at cs_6_5, and at cs_6_6 as gs_past_sm66.hlsl.
cbuffer CB : register(b0) {
    uint width; uint height; float halfExtent; float camZ;
    float tMin; float tMax; float2 _pad;
};
RaytracingAccelerationStructure scene : register(t0);
struct Result { float t; float bx; float by; uint hit; };
RWStructuredBuffer<Result> outBuf : register(u0);

groupshared float gsJ[64];
groupshared float gsT[64];

[numthreads(8, 8, 1)]
void main(uint3 tid : SV_DispatchThreadID, uint gi : SV_GroupIndex) {
    gsJ[gi] = (float)((tid.x * 7 + tid.y * 13) % 17) * 0.015625;
    GroupMemoryBarrierWithGroupSync();
    const float j = gsJ[63 - gi];

    float u;
    uint hit = 0;
    [branch] if (((tid.x >> 1) + tid.y) % 5 != 0) {
        float t = -2.0;
        [branch] if (((tid.x >> 2) ^ tid.y) % 3 != 0) {
            const float2 ndc = float2(((tid.x + 0.5) / width) * 2.0 - 1.0, ((tid.y + 0.5) / height) * 2.0 - 1.0);
            RayDesc ray;
            ray.Origin = float3(ndc * halfExtent + float2(j, 0.0), camZ);
            ray.Direction = float3(0.0, 0.0, -1.0);
            ray.TMin = tMin;
            ray.TMax = tMax;
            RayQuery<RAY_FLAG_NONE> q;
            q.TraceRayInline(scene, RAY_FLAG_NONE, 0xFF, ray);
            while (q.Proceed()) {
                const float2 b = q.CandidateTriangleBarycentrics();
                if (b.x + b.y > 0.25) q.CommitNonOpaqueTriangleHit();
            }
            hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 1u : 0u;
            t = hit ? q.CommittedRayT() : -1.0;
        }
        u = t * 2.0 + j;          // P's code: every thread through the inner if
    } else {
        u = j * 3.0 + 0.5;        // part A's own work, joining past P
        hit = 2;
    }

    gsT[gi] = u;
    GroupMemoryBarrierWithGroupSync();
    Result r;
    r.t = u;
    r.bx = gsT[gi ^ 1];
    r.by = j;
    r.hit = 1u + hit;             // every ray "hits" so the diff compares every value
    if (tid.x < width && tid.y < height) outBuf[tid.y * width + tid.x] = r;
}
