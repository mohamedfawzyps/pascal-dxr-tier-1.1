// 0.102.0: for the tessellation order probe's cases (tess_order.h): the quad domain's
// domain shader, a quarter-size patch moved by its first control point.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[4] : SV_TessFactor; float i[2] : SV_InsideTessFactor; };
struct DO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
[domain("quad")]
DO main(PC pc, float2 b : SV_DomainLocation, const OutputPatch<VI, 3> cp) {
    DO o;
    o.p = float4(cp[0].p.x * 0.25 + b.x * 0.5 - 0.25, cp[0].p.y * 0.25 + b.y * 0.5 - 0.25,
                 saturate(cp[0].p.z * 0.5 + 0.125 * b.x + 0.0625 * b.y), 1);
    o.uv = b;
    return o;
}
