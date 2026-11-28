// 0.92.0: a vertex shader that reads no SV_InstanceID, for the rewrite that
// makes it pass the instance on to a split pixel shader (the input added).
struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; float3 n : NORMAL0; };
VO main(float4 p : POSITION, float3 n : NORMAL) { VO o; o.p = p; o.uv = p.xy * 0.5 + 0.5; o.n = n; return o; }
