// 0.92.0: a vertex shader that reads SV_InstanceID itself, for the rewrite
// that makes it pass the instance on to a split pixel shader.
struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
VO main(float4 p : POSITION, uint iid : SV_InstanceID) {
    VO o; o.p = p; o.p.x += iid * 0.12; o.uv = p.xy * 0.5 + 0.5; return o;
}
