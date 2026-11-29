// 0.102.0: for the tessellation order probe's cases (tess_order.h): the quad domain, its
// patch three control points, factors 3 and 4.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[4] : SV_TessFactor; float i[2] : SV_InsideTessFactor; };
PC Constants(InputPatch<VI, 3> ip) {
    PC o; o.e[0] = 3; o.e[1] = 4; o.e[2] = 3; o.e[3] = 4; o.i[0] = 3; o.i[1] = 4; return o;
}
[domain("quad")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("Constants")]
VI main(InputPatch<VI, 3> ip, uint i : SV_OutputControlPointID) { return ip[i]; }
