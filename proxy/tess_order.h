// The order in which a device hands a geometry shader the primitives of
// tessellation (0.102.0).
//
// The shim adds a pass-through geometry shader behind tessellation for a
// RayQuery pixel shader's split (0.99.0). Measured: on the GTX 1070 a
// geometry shader behind triangle tessellation (tri and quad domains, either
// winding) receives every triangle's vertices rotated by one against the
// order the same pipeline without one streams out and rasterizes, so a
// pass-through emitting them in input order moves the leading vertex (every
// flat attribute) and the stream output order. WARP does not rotate, and
// neither does the 1070 for isolines or without tessellation. So the shim
// measures it on the device, once per domain and output primitive, and emits
// in that order.
#pragma once
#include <d3d12.h>

namespace tessorder {

// The rotation k with which `dev` hands a geometry shader each primitive of
// a tessellator `domain` (1 isoline, 2 tri, 3 quad, as DXIL numbers it) and
// output primitive `prim` (2 line, 3 triangle cw, 4 triangle ccw): the
// geometry shader's vertex i is the pipeline's own vertex (i + k) % n. 0 for
// a point. -1 when it could not be measured, or was not one rotation for
// every primitive (*why says which). Cached per device.
int Rotation(ID3D12Device* dev, int domain, int prim, const char** why);

}  // namespace tessorder
