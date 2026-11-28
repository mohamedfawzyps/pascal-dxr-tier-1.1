// How many commands of an indirect draw a count buffer lets run (0.93.0),
// read without touching the count buffer's state. See
// Dxr11DrawPso::RecordCommandCount in proxy/rq_pipeline.h.
//
// The shim runs an ExecuteIndirect of its own with the application's count
// buffer as its count: command k sets the root constant to k + 1 and
// dispatches one group of this shader, so the atomic max leaves exactly the
// number of commands that ran, or 0.
//
// The compiled form is proxy/draw_count_cs.h, checked in. Regenerate with:
//   C:\DW\DXC\bin\x64\dxc.exe -T cs_6_0 -E main -Vn g_drawCountCS
//       -Fh proxy\draw_count_cs.h proxy\draw_count.hlsl

#define RS "RootConstants(num32BitConstants=1, b0), UAV(u0)"

cbuffer C : register(b0) { uint k; };
RWByteAddressBuffer counts : register(u0);

[RootSignature(RS)]
[numthreads(1, 1, 1)]
void main() {
    uint unused;
    counts.InterlockedMax(0, k, unused);
}
