// 0.113.0: as_pay.hlsl with 64-bit payload fields (pstest --ms
// phase6/cases/ms/ms_asq64.hlsl --as phase6/cases/ms/as_pay64.hlsl): the
// cell base and width packed in a uint64_t, the depths as doubles.
struct Pay { double d[4]; uint64_t q; float h[16]; };
groupshared Pay pay;
[numthreads(16, 1, 1)]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID) {
    pay.h[t] = frac((g.x * 5 + g.y * 11 + t * 3) / 17.0);
    const uint w = 1 + (g.x + g.y) % 4, hgt = 1 + (g.x * 3 + g.y) % 4;
    if (t < 4) pay.d[t] = (g.x + g.y) * 0.0625 + t * 0.03125;
    if (t == 0) pay.q = ((uint64_t)((g.y * 4 + g.x) * 16) << 32) | w;
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh(w, hgt, 1, pay);
}
