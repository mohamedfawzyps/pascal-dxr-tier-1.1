// Plan step 5 e (0.88.0): the query INSIDE a loop, beside groupshared
// memory and barriers. Each iteration traces a ray offset by a value the
// previous iteration exchanged with a neighbour through groupshared memory
// across two barriers, so iteration i + 1 depends on iteration i of other
// threads: the split has to run the query, then the code after it, then the
// next iteration's code before it, round after round, with every thread of
// a group in step. A value from before the loop (the jitter j) is used
// inside it on every iteration. Compiled at cs_6_5, and at cs_6_6 as
// gs_loop_sm66.hlsl.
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

    const float2 ndc = float2(((tid.x + 0.5) / width) * 2.0 - 1.0, ((tid.y + 0.5) / height) * 2.0 - 1.0);
    float off = 0.0;
    float acc = 0.0;
    uint hits = 0;
    // 1 to 3 iterations, the same within a group (its barriers need that),
    // so groups leave the loop in different rounds.
    const uint n = 1 + ((tid.x >> 3) + (tid.y >> 3)) % 3;
    [loop] for (uint it = 0; it < n; ++it) {
        RayDesc ray;
        ray.Origin = float3(ndc * halfExtent + float2(j + off, 0.0), camZ);
        ray.Direction = float3(0.0, 0.0, -1.0);
        ray.TMin = tMin;
        ray.TMax = tMax;
        RayQuery<RAY_FLAG_NONE> q;
        q.TraceRayInline(scene, RAY_FLAG_NONE, 0xFF, ray);
        while (q.Proceed()) {
            const float2 b = q.CandidateTriangleBarycentrics();
            if (b.x + b.y > 0.25) q.CommitNonOpaqueTriangleHit();
        }
        const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
        const float t = hit ? q.CommittedRayT() : -1.0;
        acc += t * (float)(it + 1);
        hits += hit ? 1u : 0u;

        gsT[gi] = t;
        GroupMemoryBarrierWithGroupSync();
        off = gsT[gi ^ 1] * 0.0625;   // the next ray depends on the neighbour's hit
        GroupMemoryBarrierWithGroupSync();
    }

    Result r;
    r.t = acc;
    r.bx = off;
    r.by = j;
    r.hit = 1u + hits;                // every ray "hits" so the diff compares every value
    if (tid.x < width && tid.y < height) outBuf[tid.y * width + tid.x] = r;
}
