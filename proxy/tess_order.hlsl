// 0.102.0: the probe behind tess_order.cpp. One patch of three control
// points, tessellated, its domain points streamed out: once straight from the
// domain shader, once through a pass-through geometry shader. On the 1070 the
// geometry shader gets every tessellated triangle's vertices rotated by one
// against the first order (WARP: not), which moves the leading vertex, so the
// shim's own pass-through has to emit them in the device's order.
// Built into tess_order_shaders.h by tools\build_tess_order.ps1.
struct CP { float4 p : POSITION0; };
struct DO { float4 p : SV_Position; float3 d : TEXCOORD0; };
struct PCTri { float e[3] : SV_TessFactor; float i : SV_InsideTessFactor; };
struct PCQuad { float e[4] : SV_TessFactor; float i[2] : SV_InsideTessFactor; };
struct PCLine { float e[2] : SV_TessFactor; };

CP Vs(uint id : SV_VertexID) { CP o; o.p = float4(id, 0, 0, 1); return o; }

PCTri PcTri(InputPatch<CP, 3> ip) { PCTri o; o.e[0] = 3; o.e[1] = 4; o.e[2] = 5; o.i = 4; return o; }
PCQuad PcQuad(InputPatch<CP, 3> ip) {
    PCQuad o; o.e[0] = 3; o.e[1] = 4; o.e[2] = 2; o.e[3] = 3; o.i[0] = 3; o.i[1] = 2; return o;
}
PCLine PcLine(InputPatch<CP, 3> ip) { PCLine o; o.e[0] = 3; o.e[1] = 4; return o; }

[domain("tri")] [partitioning("integer")] [outputtopology("triangle_cw")] [outputcontrolpoints(3)]
[patchconstantfunc("PcTri")]
CP HsTriCw(InputPatch<CP, 3> ip, uint i : SV_OutputControlPointID) { return ip[i]; }
[domain("tri")] [partitioning("integer")] [outputtopology("triangle_ccw")] [outputcontrolpoints(3)]
[patchconstantfunc("PcTri")]
CP HsTriCcw(InputPatch<CP, 3> ip, uint i : SV_OutputControlPointID) { return ip[i]; }
[domain("quad")] [partitioning("integer")] [outputtopology("triangle_cw")] [outputcontrolpoints(3)]
[patchconstantfunc("PcQuad")]
CP HsQuadCw(InputPatch<CP, 3> ip, uint i : SV_OutputControlPointID) { return ip[i]; }
[domain("quad")] [partitioning("integer")] [outputtopology("triangle_ccw")] [outputcontrolpoints(3)]
[patchconstantfunc("PcQuad")]
CP HsQuadCcw(InputPatch<CP, 3> ip, uint i : SV_OutputControlPointID) { return ip[i]; }
[domain("isoline")] [partitioning("integer")] [outputtopology("line")] [outputcontrolpoints(3)]
[patchconstantfunc("PcLine")]
CP HsLine(InputPatch<CP, 3> ip, uint i : SV_OutputControlPointID) { return ip[i]; }

[domain("tri")]
DO DsTri(PCTri pc, float3 b : SV_DomainLocation, const OutputPatch<CP, 3> cp) {
    DO o; o.p = float4(b.xy, 0.5, 1); o.d = b; return o;
}
[domain("quad")]
DO DsQuad(PCQuad pc, float2 b : SV_DomainLocation, const OutputPatch<CP, 3> cp) {
    DO o; o.p = float4(b, 0.5, 1); o.d = float3(b, 1); return o;
}
[domain("isoline")]
DO DsLine(PCLine pc, float2 b : SV_DomainLocation, const OutputPatch<CP, 3> cp) {
    DO o; o.p = float4(b, 0.5, 1); o.d = float3(b, 2); return o;
}

[maxvertexcount(3)]
void GsTri(triangle DO v[3], inout TriangleStream<DO> s) { s.Append(v[0]); s.Append(v[1]); s.Append(v[2]); }
[maxvertexcount(2)]
void GsLine(line DO v[2], inout LineStream<DO> s) { s.Append(v[0]); s.Append(v[1]); }
