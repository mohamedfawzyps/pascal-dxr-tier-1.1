// 0.99.0: a domain shader of isolines that cross: line v runs from
// (-0.75, 1.5 v - 0.75) to (0.75, 0.75 - 1.5 v), so every line of a patch
// passes its centre, where one SV_PrimitiveID covers several lines and the
// key has to tell them apart by their domain points. Moved by a quarter of
// the patch's first control point, so patches lie apart; every product
// exact and nothing clipped, as in ds_fold.hlsl; the depth from both
// coordinates.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[2] : SV_TessFactor; };
struct DO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
[domain("isoline")]
DO main(PC pc, float2 b : SV_DomainLocation, const OutputPatch<VI, 3> cp) {
    DO o;
    const float ys = 1.5 * b.y - 0.75;
    o.p.x = -0.75 + 1.5 * b.x + cp[0].p.x * 0.25;
    o.p.y = ys + b.x * (1.5 - 3.0 * b.y) + cp[0].p.y * 0.25;
    o.p.z = saturate(cp[0].p.z * 0.5 + 0.125 * b.x + 0.25 * b.y);
    o.p.w = 1;
    o.uv = b;
    return o;
}
