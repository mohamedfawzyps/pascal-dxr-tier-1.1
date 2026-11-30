// 0.113.0, at 6.6: a plain amplification shader in front of a RayQuery mesh shader
// (pstest --ms ms_asq.hlsl --as as_pay.hlsl): 4 x 4 groups of its own, each
// dispatching a grid of mesh groups that differs per group (1 to 4 by 1 to
// 4), so the mesh groups' place in the whole draw is not their group id.
struct Pay { float h[16]; uint base; uint w; };
groupshared Pay pay;
[numthreads(16, 1, 1)]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID) {
    pay.h[t] = frac((g.x * 5 + g.y * 11 + t * 3) / 17.0);
    const uint w = 1 + (g.x + g.y) % 4, hgt = 1 + (g.x * 3 + g.y) % 4;
    if (t == 0) { pay.base = (g.y * 4 + g.x) * 16; pay.w = w; }
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh(w, hgt, 1, pay);
}
