// 0.99.0: a hull shader before a RayQuery pixel shader: each triangle of the
// draw a patch of three control points, tessellated four ways on each edge.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[3] : SV_TessFactor; float i : SV_InsideTessFactor; };
PC Constants(InputPatch<VI, 3> ip, uint pid : SV_PrimitiveID) {
    PC o;
    o.e[0] = 4; o.e[1] = 4; o.e[2] = 4; o.i = 4;
    return o;
}
[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("Constants")]
VI main(InputPatch<VI, 3> ip, uint i : SV_OutputControlPointID) {
    return ip[i];
}
