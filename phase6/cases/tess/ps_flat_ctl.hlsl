// 0.102.0: the query-free control of ps_flat.hlsl, for pstest --replay
// (ps_gs_replay.hlsl runs its query per pixel): the texture coordinate not
// interpolated, as ps_flat reads it.
float4 main(float4 pos : SV_Position, nointerpolation float2 uv : TEXCOORD0) : SV_Target {
    return float4(uv.x, uv.x + uv.y, pos.z, uv.y);
}
