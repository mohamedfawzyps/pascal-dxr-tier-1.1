// 0.122.0 (counting its groups in u0, --uavout): as_pay.hlsl in front of a mesh
// shader with no query, before a RayQuery pixel shader (pstest --ms
// ms_asps.hlsl --as as_paycount.hlsl --ps ps_msq.hlsl --uavout). The pixel
// split draws the amplification shader once a pass, so its write must happen
// in the last pass alone.
RWByteAddressBuffer counts : register(u0);
struct Pay { float h[16]; uint base; uint w; };
groupshared Pay pay;
[numthreads(16, 1, 1)]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID) {
    if (t == 0) counts.InterlockedAdd(0, 1);
    pay.h[t] = frac((g.x * 5 + g.y * 11 + t * 3) / 17.0);
    const uint w = 1 + (g.x + g.y) % 4, hgt = 1 + (g.x * 3 + g.y) % 4;
    if (t == 0) { pay.base = (g.y * 4 + g.x) * 16; pay.w = w; }
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh(w, hgt, 1, pay);
}
