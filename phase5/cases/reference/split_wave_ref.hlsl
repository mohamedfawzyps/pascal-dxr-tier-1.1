// Plan step 5 f probe (0.89.0): may a DXR 1.0 any-hit shader use wave
// intrinsics (a Proceed body with a wave op lowers into one), and may a
// closest-hit? Compiled -T lib_6_5; the validator's answer is the result.
struct Pay { float t; uint n; };
struct Attr { float2 b; };
RWStructuredBuffer<uint> o : register(u0);

[shader("anyhit")]
void AnyHitWave(inout Pay p, in Attr a) {
    const uint n = WaveActiveCountBits(a.b.x > 0.5);
    p.n += n;
    if (WaveActiveAnyTrue(a.b.y > 0.9)) IgnoreHit();
}

[shader("closesthit")]
void ClosestWave(inout Pay p, in Attr a) {
    p.t = WaveActiveMax(RayTCurrent());
}
