#pragma once

#include <string>
#include <vector>

namespace rq {

// A RayQuery compute shader beside groupshared memory, group barriers or wave
// ops, split at its query (0.84.0, plan step 5). See split.py in
// phase5/rewriter, which this mirrors byte for byte: A runs up to the query
// and stores what the rest needs in a scratch buffer (u0, space
// kGeomIndexSpace), Q is the query alone (an ordinary RayQuery compute
// shader, lowered as any), B runs from where the query's control flow
// rejoins. Runs on normalised text.
struct SplitResult {
    bool ok = false;
    std::string error;
    std::string a, q, b;
    std::string f;           // a pixel shader's query in a loop (0.95.0): part F, writing B's outputs
    unsigned K = 0;          // dwords a thread in the scratch buffer, the flag included
    unsigned G = 0;          // dwords a group, for the groupshared arrays saved
    unsigned threads[3] = { 1, 1, 1 };
    unsigned stored = 0;
    std::vector<std::string> saved;
    bool loops = false;      // the query in a loop: A, Q, B repeat until no thread goes round (0.88.0)
    bool pixel = false;      // a pixel shader (0.91.0): A and B pixel shaders, Q a compute shader over the nodes
    bool vertex = false;     // a vertex shader (plan step 6 c): pixel's nodes, A and B vertex shaders
    bool mesh = false;       // a mesh shader (0.104.0): A and Q compute shaders, B the mesh shader
    bool amp = false;        // an amplification shader (0.110.0): mesh too, B the amplification shader
    int instRow = 0;         // the row the instance crosses from the vertex shader in (0.92.0)
    unsigned nodeKey = 0;    // a pixel node's dwords before its fields: the key and the link (0.93.0)
    bool asFed = false;      // a mesh shader behind an amplification shader (0.113.0): asfed.py
    unsigned payBytes = 0;   // its payload's bytes, the shim's key after them
};

// vsRows: for a pixel shader, the rows the vertex shader's outputs take
// (VsOutputRows), so the instance input goes past them.
// gsMode (0.98.0): the pixel shader sits behind a geometry shader, vsRows are
// its outputs' rows, and the key is the geometry shader's DXR_TIER11_KEY.
// tess (0.99.0): behind tessellation, the key also has the triangle's three
// domain points, DXR_TIER11_KEYA and KEYB in the rows after DXR_TIER11_KEY.
SplitResult SplitAtQuery(const std::string& text, int vsRows = 0, bool gsMode = false, bool tess = false);

// The geometry shader before a split pixel shader (0.98.0), writing the key:
// split.py's gs_key. InRows: the rows a shader's inputs take.
int InRows(const std::string& text);
bool GsKey(const std::string& text, int rowIn, int rowOut, std::string* out, std::string* why, bool tess = false);
// The mesh shader before a split pixel shader (0.108.0), writing the key per
// primitive: split.py's ms_key. MeshRows: its vertex and primitive output rows
// together, where a pixel shader behind it puts the key.
int MeshRows(const std::string& text);
bool MsKey(const std::string& text, int row, std::string* out, std::string* why);

// Behind tessellation (0.99.0): the hull shader passing the instance on, the
// domain shader writing DXR_TIER11_TESS (instance, domain u and v), and the
// pass-through geometry shader the shim adds when there is none, writing
// what the pixel shader reads and the key (split.py's hs_inst, ds_tess,
// tess_gs).
bool HsInst(const std::string& text, int rowIn, int rowOut, std::string* out, std::string* why);
// 1 point, 2 line, 3 and 4 triangle; 0 if it has none.
int HsOutputPrimitive(const std::string& text);
// A hull shader's tessellator domain (0.102.0): 1 isoline, 2 tri, 3 quad; 0
// when not found.
int HsDomain(const std::string& text);
// split.py's quiet_stage (0.103.0): a geometry or hull shader with its UAV
// writes removed, for a split pixel shader's passes before its last; false
// with *why when a removed write's result is used.
bool QuietStage(const std::string& text, std::string* out, std::string* why);
bool DsTess(const std::string& text, int rowIn, int rowOut, std::string* out, std::string* why);
bool TessGs(const std::string& ds, const std::string& ps, int rowTess, int rowKey, int nv, std::string* out,
            std::string* why, int rot = 0, bool allOutputs = false);

// The vertex shader before a split pixel shader (0.92.0), writing its
// SV_InstanceID to a nointerpolation output DXR_TIER11_INSTANCE at `row`
// (SplitResult::instRow). Mirrors split.py's instance_vs.
int VsOutputRows(const std::string& text);
bool InstanceVs(const std::string& text, int row, std::string* out, std::string* why);

// A split part's scratch buffer (its node pool) at u`reg` instead of u0
// (0.101.0): a RayQuery vertex shader's parts beside a RayQuery pixel
// shader's, whose passes have both pools bound at once. split.py's scratch_reg.
bool ScratchRegister(const std::string& text, int reg, std::string* out, std::string* why);

// A RayQuery mesh shader behind an amplification shader (0.113.0): split.py's
// asfed.py. The payload type a mesh shader reads; the parts A and Q over the
// draw's mesh groups and B behind the shim's amplification shader (done by
// SplitAtQuery); the application's amplification shader as the capture, a
// compute shader writing each DispatchMesh to the capture buffer; and the
// shim's amplification shader dispatching each captured grid again with the
// key after the payload. *pb: the payload's bytes.
bool AsFedMeshPayload(const std::string& text, std::string* type);
// 0.116.0: a payload declared and never read, its bytes and its stand-in.
extern const char* const kUnreadPay;
unsigned AsFedDeclaredPayload(const std::string& text);
bool AsFedWithUnread(const std::string& text, unsigned pb, std::string* out, std::string* why);
bool AsFedCompute(const std::string& text, const std::string& ptype, unsigned K, unsigned NT, unsigned G,
                  bool guard, std::string* out, std::string* why);
bool AsFedMesh(const std::string& text, const std::string& ptype, std::string* out, unsigned* pb, std::string* why);
bool AsCapture(const std::string& text, std::string* out, unsigned* pb, std::string* why);
bool AsCapturePart(const std::string& text, std::string* out, unsigned* pb, std::string* why);
bool AsReplay(const std::string& text, unsigned K, unsigned NT, unsigned G, std::string* out, unsigned* pb,
              std::string* why);
// A RayQuery pixel shader behind an amplification shader, the mesh shader not
// split (0.122.0): the amplification shader puts its group and the mesh grid
// after its payload (AsKey), and the mesh shader makes the key's words from
// them (MsAsKey), which MsKey then writes.
bool AsKey(const std::string& text, std::string* out, std::string* why);
bool MsAsKey(const std::string& text, std::string* out, std::string* why);

}  // namespace rq
