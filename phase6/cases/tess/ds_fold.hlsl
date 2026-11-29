// 0.99.0: a domain shader that folds its patch over itself (a displacement
// along x that is not monotonic in the domain), so triangles of one patch,
// one SV_PrimitiveID, overlap at a pixel; the texture coordinate from the
// domain location, so they trace different rays there. Measured against a
// query-free control, three things keep WARP and the 1070 alike: every
// product exact (the domain points are quarters, the constants powers of
// two); the crease on a line of the tessellation (b.x = 0.5), so no triangle
// is a sliver whose interpolation is ill-conditioned; and the depth from both
// coordinates, so two layers of the fold never tie (their order within a
// patch is the implementation's); and the patch inside the viewport, where
// nothing is clipped. A sin() fold had 36 pixels apart.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[3] : SV_TessFactor; float i : SV_InsideTessFactor; };
struct DO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
[domain("tri")]
DO main(PC pc, float3 b : SV_DomainLocation, const OutputPatch<VI, 3> cp) {
    DO o;
    o.p = cp[0].p * b.x + cp[1].p * b.y + cp[2].p * b.z;
    // Within [-1, 1]: a triangle the clipper cuts is interpolated apart too.
    o.p.x = o.p.x * 0.5 - 0.5 + 2.0 * min(b.x, 0.5);
    // Not parallel to any triangle's y in the domain (0.125 b.y + 0.0625 b.x
    // was, for the third, y = b.x + 2 b.y - 1: ties again).
    o.p.z = saturate(o.p.z + 0.125 * b.x + 0.0625 * b.y);
    o.uv = b.xy;
    return o;
}
