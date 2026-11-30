// 0.110.0: the mesh shader behind as_rq.hlsl (no query): each group a cell
// of its amplification group's 4 x 4, the payload's result for it in its
// vertices' TEXCOORD0.z.
struct Pay { float h[16]; uint base; };
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, in payload Pay pay, out vertices VO verts[4],
          out indices uint3 tris[2]) {
    SetMeshOutputCounts(4, 2);
    const uint cellIdx = pay.base + g.y * 4 + g.x;
    const uint2 cell = uint2(cellIdx % 16, cellIdx / 16);
    const float2 c = (float2(cell) + float2(t & 1, t >> 1)) / 16.0;
    VO o;
    o.p = float4(-0.9 + 1.8 * c, 0.5, 1);
    o.v = float4(c, pay.h[g.y * 4 + g.x], t);
    verts[t] = o;
    if (t < 2) tris[t] = t == 0 ? uint3(0, 1, 2) : uint3(1, 3, 2);
}
