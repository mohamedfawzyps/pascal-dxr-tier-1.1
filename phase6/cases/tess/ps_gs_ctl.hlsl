// 0.99.0: the query-free control of ps_gs.hlsl, for pstest --replay: it
// writes what ps_gs reads (the texture coordinate in x and w, the depth in
// z), so the 1070's image of it says which fragment won each pixel, and
// ps_gs_replay.hlsl runs ps_gs's query for exactly that fragment.
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    return float4(uv.x, uv.x + uv.y, pos.z, uv.y);
}
