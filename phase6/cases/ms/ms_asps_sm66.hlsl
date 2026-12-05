// 0.122.0: ms_asps.hlsl at Shader Model 6.6 (the build compiles *sm66 at 6.6).
// a RayQuery pixel shader (pstest --ms ms_asps.hlsl --as as_pay.hlsl --ps
// ps_msq.hlsl): ms_asqps.hlsl without its query, so the mesh shader is not
// split and the pixel shader is behind an amplification shader. Its cells
// overlap their neighbours: the first mesh group of every amplification group
// overlaps the next's (they share a group id), and the mesh groups of one
// amplification group overlap each other, so a key missing either part
// collides.
struct Pay { float h[16]; uint base; uint w; };
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
struct PO { nointerpolation uint d : PRIMDATA; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, in payload Pay pay, out vertices VO verts[4],
          out indices uint3 tris[3], out primitives PO prims[3]) {
    const uint cellIdx = pay.base + g.y * 4 + g.x;
    const uint2 cell = uint2(cellIdx % 16, cellIdx / 16);
    const float2 c = (float2(cell) + 0.5 + (float2(t & 1, t >> 1) - 0.5) * 1.6) / 16.0;
    SetMeshOutputCounts(4, 3);
    VO o;
    o.p = float4(-0.9 + 1.8 * c, 0.2 + 0.6 * pay.h[(g.y * pay.w + g.x) & 15], 1);
    o.v = float4(c, pay.h[t] * 0.25, t);
    verts[t] = o;
    if (t < 3) {
        tris[t] = t == 0 ? uint3(0, 1, 2) : t == 1 ? uint3(1, 3, 2) : uint3(0, 1, 2);
        prims[t].d = cellIdx * 4 + t;
    }
}
