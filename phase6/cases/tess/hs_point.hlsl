// 0.99.0: a hull shader whose tessellated triangle domain comes out as
// points: the pass-through geometry shader the shim adds takes points, and
// the key one domain point. Tessellated 16 ways, so the fold of ds_fold.hlsl
// puts two points of one patch at some pixels.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[3] : SV_TessFactor; float i : SV_InsideTessFactor; };
PC Constants(InputPatch<VI, 3> ip) {
    PC o;
    o.e[0] = 16; o.e[1] = 16; o.e[2] = 16; o.i = 16;
    return o;
}
[domain("tri")]
[partitioning("integer")]
[outputtopology("point")]
[outputcontrolpoints(3)]
[patchconstantfunc("Constants")]
VI main(InputPatch<VI, 3> ip, uint i : SV_OutputControlPointID) {
    return ip[i];
}
