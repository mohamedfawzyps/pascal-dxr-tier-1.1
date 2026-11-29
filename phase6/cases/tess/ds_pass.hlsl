// Plan step 6 c: ds_fold.hlsl's fold, but the texture coordinate the
// vertex shader wrote carried through (interpolated over the patch), so a
// RayQuery vertex shader before tessellation reaches the pixel shader.
struct VI { float4 p : SV_Position; float2 uv : TEXCOORD0; };
struct PC { float e[3] : SV_TessFactor; float i : SV_InsideTessFactor; };
struct DO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
[domain("tri")]
DO main(PC pc, float3 b : SV_DomainLocation, const OutputPatch<VI, 3> cp) {
    DO o;
    o.p = cp[0].p * b.x + cp[1].p * b.y + cp[2].p * b.z;
    o.p.x = o.p.x * 0.5 - 0.5 + 2.0 * min(b.x, 0.5);
    o.p.z = saturate(o.p.z + 0.125 * b.x + 0.0625 * b.y);
    o.uv = cp[0].uv * b.x + cp[1].uv * b.y + cp[2].uv * b.z;
    return o;
}
