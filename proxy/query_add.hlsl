// 0.103.0: one part of an application query added into the value it
// resolves (query_split.cpp). A query open across work the shim records on
// its own lists, or across a cut in the application's list, is ended and
// begun again there, each part resolved apart, and the parts added up when
// the application resolves it: UINT64 sums, or an OR for a binary occlusion
// query.
// Built into query_add_cs.h by tools\build_query_add.ps1.
#define RS "RootConstants(num32BitConstants=2, b0), UAV(u0), SRV(t0)"
RWByteAddressBuffer dst : register(u0);
ByteAddressBuffer src : register(t0);
cbuffer C : register(b0) { uint n; uint orOp; };
[RootSignature(RS)]
[numthreads(16, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const uint i = id.x;
    if (i >= n) return;
    const uint2 a = dst.Load2(i * 8), b = src.Load2(i * 8);
    uint2 r;
    if (orOp) {
        r = uint2(a.x | b.x, a.y | b.y);
    } else {
        r.x = a.x + b.x;
        r.y = a.y + b.y + (r.x < a.x ? 1u : 0u);
    }
    dst.Store2(i * 8, r);
}
