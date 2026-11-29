// 0.99.0: a hull shader of isolines: four lines a patch, eight segments
// each (ds_line.hlsl places them). The key of a line is its two domain
// points, the third zero.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[2] : SV_TessFactor; };
PC Constants(InputPatch<VI, 3> ip) {
    PC o;
    o.e[0] = 4;   // lines
    o.e[1] = 8;   // segments a line
    return o;
}
[domain("isoline")]
[partitioning("integer")]
[outputtopology("line")]
[outputcontrolpoints(3)]
[patchconstantfunc("Constants")]
VI main(InputPatch<VI, 3> ip, uint i : SV_OutputControlPointID) {
    return ip[i];
}
