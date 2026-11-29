// 0.103.0: hs_tri.hlsl counting its patches in a UAV (pstest's u0, read
// back by --uavout): the patch constant function runs once a patch, so the
// count is fixed, and a split pixel shader behind it must not make it run
// again in its passes.
RWByteAddressBuffer counts : register(u0);
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[3] : SV_TessFactor; float i : SV_InsideTessFactor; };
PC Constants(InputPatch<VI, 3> ip, uint pid : SV_PrimitiveID) {
    counts.InterlockedAdd(0, 1);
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
