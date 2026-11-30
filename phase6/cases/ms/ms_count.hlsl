// 0.108.0 (counting its groups in u0, --uavout): a mesh shader with no query, before a RayQuery pixel shader (pstest
// --ms ... --ps phase6/cases/ms/ps_ms.hlsl): each group a cell of a 16 x 16
// grid grown to overlap its neighbours, three triangles a group at one depth
// per group (the first and third cover the same half, so a pixel is shaded by
// two primitives of one group and by several groups), a per-primitive
// nointerpolation PRIMDATA the pixel shader reads. So a fragment that took
// another primitive's node, of its group or another's, draws a different value.
RWByteAddressBuffer counts : register(u0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
struct PO { nointerpolation uint d : PRIMDATA; };
[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(uint t : SV_GroupThreadID, uint3 g : SV_GroupID, out vertices VO verts[4], out indices uint3 tris[3],
          out primitives PO prims[3]) {
    if (t == 0) counts.InterlockedAdd(0, 1);
    SetMeshOutputCounts(4, 3);
    const float2 c = (float2(g.xy) + 0.5 + (float2(t & 1, t >> 1) - 0.5) * 1.6) / 16.0;
    VO o;
    o.p = float4(-0.9 + 1.8 * c, 0.2 + 0.6 * frac((g.x * 7 + g.y * 3) / 16.0), 1);
    o.v = float4(c, t, 0);
    verts[t] = o;
    if (t < 3) {
        tris[t] = t == 0 ? uint3(0, 1, 2) : t == 1 ? uint3(1, 3, 2) : uint3(0, 1, 2);
        prims[t].d = (g.y * 16 + g.x) * 4 + t;
    }
}
