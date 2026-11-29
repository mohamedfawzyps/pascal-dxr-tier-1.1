// 0.102.0: for the tessellation order probe's cases (tess_order.h): hs_tri.hlsl wound
// counter-clockwise.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[3] : SV_TessFactor; float i : SV_InsideTessFactor; };
PC Constants(InputPatch<VI, 3> ip, uint pid : SV_PrimitiveID) {
    PC o;
    o.e[0] = 4; o.e[1] = 4; o.e[2] = 4; o.i = 4;
    return o;
}
[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_ccw")]
[outputcontrolpoints(3)]
[patchconstantfunc("Constants")]
VI main(InputPatch<VI, 3> ip, uint i : SV_OutputControlPointID) {
    return ip[i];
}
