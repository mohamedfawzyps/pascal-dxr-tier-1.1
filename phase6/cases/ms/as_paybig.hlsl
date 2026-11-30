// 0.113.0: as_pay.hlsl dispatching 5120 mesh groups a group, 81920 in all,
// past the 65535 one dimension of a compute dispatch reaches: part A's grid
// is rounded up to 65535 x 2 and its groups past the last leave.
struct Pay { float h[16]; uint base; uint w; };
groupshared Pay pay;
[numthreads(16, 1, 1)]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID) {
    pay.h[t] = frac((g.x * 5 + g.y * 11 + t * 3) / 17.0);
    if (t == 0) { pay.base = (g.y * 4 + g.x) * 16; pay.w = 128; }
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh(128, 40, 1, pay);
}
