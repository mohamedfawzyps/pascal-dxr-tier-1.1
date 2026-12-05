// The dispatch path: making a lowered RayQuery compute shader actually run.
//
// Rewriting the DXIL is half the job. The application created a COMPUTE
// pipeline and will call Dispatch; the lowered shader is a raytracing LIBRARY
// and needs DispatchRays against a state object and a shader table. Nothing
// the application does changes, so the shim has to own that machinery.
//
// The trick that makes this tractable: **DXR's global root signature IS the
// compute root signature.** SetComputeRootSignature and SetComputeRoot*View
// are exactly what DispatchRays consumes, so the application's bindings carry
// across untouched. Only the pipeline object and the dispatch call are
// substituted.
//
// Dxr11RayQueryPso is that substitution: an ID3D12PipelineState the
// application holds and never inspects, standing in for a state object and
// shader table it knows nothing about. The same shape as Dxr11CommandSignature
// in the indirect DispatchRays work, and for the same reason.
#pragma once

#include <d3d12.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "as_tracker.h"
#include "geom_index_so.h"

namespace rq {
// A hit group record's (geometryIndex, instanceContribution).
// A record's words: its geometry index, its instance contribution and, since
// 0.66.0, whether it is opaque (for a query tracking committed state).
struct RecordPair {
    uint32_t first = 0, second = 0, third = 0;
    bool operator==(const RecordPair& o) const {
        return first == o.first && second == o.second && third == o.third;
    }
    bool operator!=(const RecordPair& o) const { return !(*this == o); }
};
}

// Private IID, so a pipeline state can be recognised as ours through
// QueryInterface without ever being confused for a real one.
// {7E3B1C42-9A54-4D18-8F60-2C71B0A4E9D3}
extern const GUID IID_Dxr11RayQueryPso;

// The rqphase bisect, exposed so a REFUSED shader can be given a do-nothing
// pipeline too while a phase is set.
//
// Without that the phases are not comparable. rqphase = 1 ended with Unreal's
// "Shader compilation failures are Fatal" rather than a GPU crash, which looked
// like the rewrite being exonerated and was not: a forwarded refusal kills an
// Unreal run early, so that phase may never have reached the point where the
// driver was dying. rqlimit = 0 had the identical flaw.
//
// -1 when unset.
int Dxr11RayQueryPhase();

// Say what happened to one shader, but only while a phase is set.
//
// A phase substitutes a do-nothing pipeline for BOTH outcomes, so the log went
// silent per shader and a whole run became uninterpretable: it could not say
// whether the single RayQuery shader in it had lowered and built a state
// object, or been refused. The crash/no-crash bit is worthless without that.
void Dxr11RayQueryPhaseNote(const char* what, const char* detail);

class Dxr11RayQueryPso : public ID3D12PipelineState {
public:
    // Build everything a lowered RayQuery compute shader needs to run, or
    // explain why not. `why` is filled on failure and the caller forwards the
    // original creation unchanged, so a refusal costs the application nothing
    // beyond the log line.
    // Returns the CARRIER: a real compute pipeline state, created from a
    // do-nothing shader and the application's own root signature, with this
    // object attached to it as private data.
    //
    // It used to return the stand-in itself, and the application held an
    // ID3D12PipelineState that D3D12 never made. Every call that can carry one
    // back to the runtime then had to be found and trapped, and they were
    // found one crash at a time: SetPipelineState, then Reset, ClearState and
    // CreateCommandList, then StorePipeline. Each fix was correct and none of
    // them was the last one, because there is no list of every place a
    // pipeline state can go.
    //
    // A real object has no such list to get wrong. The application can reset
    // with it, name it, cache it, serialise it, release it; all of that is
    // D3D12 handling its own object. This shim only has to notice, at
    // dispatch, that the object carries a lowered query.
    static ID3D12PipelineState* TryCreate(ID3D12Device5* dev,
                                          const D3D12_COMPUTE_PIPELINE_STATE_DESC* desc,
                                          std::string* why);

    // The lowered query attached to a pipeline state, or null for an ordinary
    // one. A pointer lookup, so it costs nothing on the overwhelmingly common
    // path where the answer is no.
    static Dxr11RayQueryPso* From(ID3D12PipelineState* p);

    static void RegisterCarrier(ID3D12PipelineState* carrier, Dxr11RayQueryPso* self);
    static void UnregisterCarrier(Dxr11RayQueryPso* self);

    // True when the lowered shader commits PROCEDURAL hits. That decides
    // whether the scene's geometry can be served by it, which the caller asks
    // the acceleration structure tracker about. A shader that commits BOTH
    // kinds says true here as well: the slot it cannot serve is one holding
    // both kinds at once, whichever else it handles.
    // The lowered query reads committed state inside its loop (0.66.0).
    bool Tracks() const { return m_track; }
    bool CommitsProcedural() const { return m_servesProc; }

    // Several queries where one needs an intersection shader (0.77.0): each
    // query has hit shaders and records of its own, its TraceRay passing its
    // query id as the ray contribution, so it is drawn only in the shim's own
    // record layout, where every (instance, geometry) has one record per
    // query. One per query, in query order; empty otherwise.
    struct QueryShape {
        bool anyHit = false;      // its triangle hit group has its any-hit
        bool needsBoth = false;   // it has a procedural hit group too
        bool trackProc = false;   // which has the procedural any-hit
    };
    bool NeedsOwn() const { return !m_perQuery.empty(); }

    // Plan step 5 (0.84.0): a RayQuery compute shader beside groupshared
    // memory, group barriers or wave ops, which a raygen cannot host, split
    // at its query (proxy/rewriter/split.h). This object is then the query
    // part, Q, lowered as any; A runs before it and B after it, all three on
    // the application's root signature with a scratch buffer appended, a
    // root UAV at u0 in space 0x7FFF0000. A Dispatch writes the group counts
    // into the scratch buffer's header, then runs A, Q, B.
    struct SplitParts {
        ID3D12PipelineState* a = nullptr;
        ID3D12PipelineState* b = nullptr;
        ID3D12RootSignature* rs = nullptr;   // the application's, extended
        UINT param = 0;                      // the scratch buffer's root parameter
        UINT K = 0, G = 0, NT = 0;           // dwords a thread, a group; threads a group
        bool loops = false;                  // in a loop: A, Q, B in rounds at submit (0.88.0)
        std::mutex lock;
        std::vector<std::pair<ID3D12Resource*, const void*>> pool;   // buffer, last list
        // A scratch buffer of at least `bytes` that no other list can still
        // read, now used by `owner`. Null when it cannot be created.
        ID3D12Resource* Scratch(ID3D12Device* dev, UINT64 bytes, const void* owner);
        ~SplitParts();
    };
    const std::shared_ptr<SplitParts>& Split() const { return m_split; }

    // Where the lowered library's TraceRay calls take their scene from, read
    // off the lowered text, so a dispatch can be judged against the ONE scene
    // it traces (gidx::ResolveScenes) instead of every live one.
    const gidx::Scenes& Scenes() const { return m_scenes; }

    // Issue the work the application asked for as Dispatch. The ray grid is
    // the thread group count times the shader's numthreads, because the
    // lowered raygen reads DispatchRaysIndex where the original read
    // SV_DispatchThreadID.
    //
    // `recordKinds` says what geometry reaches each hit group record index,
    // one entry per index, using astrack's Reach bits. Its SIZE is how many
    // records the scene needs. The caller supplies it because it comes from
    // the acceleration structures, which this class knows nothing about.
    //
    // Empty means nothing has been read yet, and one record will do.
    //
    // `scenes`, when the dispatch's scene was resolved, are exactly the
    // structures it traces, and the record constants come from them alone;
    // null means every live structure.
    //
    // The table is rebuilt whenever this changes, not merely when it grows:
    // a slot can go from holding the real hit group to holding a rejecting one
    // without the count moving at all.
    void DispatchAsRays(ID3D12GraphicsCommandList4* cl, UINT gx, UINT gy, UINT gz,
                        const std::vector<uint8_t>& recordKinds,
                        const void* owner,
                        const std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* scenes = nullptr);

    // The same work in the SHIM'S OWN record layout (0.61.0), for a scene
    // whose layout the table above cannot serve: a record two instances, or
    // two live structures, disagree about, or triangles and procedural
    // primitives on one record. Until 0.61.0 all three were refused and
    // drew nothing.
    //
    // A second state object, built on first need, whose raygen traces the
    // shim's copy of each scene (proxy/shim_scene.h) instead of the
    // application's: the lowered TraceRay calls are retraced exactly as a
    // GeometryIndex() variant's are (rq::RetraceToShimScene), their scenes
    // in root SRVs of a raygen local root signature. In a copy instance i
    // sits at contribution base + i * gmax, so every (instance, geometry)
    // has a record of its own, of the one kind its bottom-level structure
    // holds, carrying its own (geometry, contribution) pair. Nothing can
    // collide.
    //
    // `sel`: which scene each scene slot traces (the command list's
    // ScenesSel), keys included; a slot holding several scenes grows the
    // state object on demand, as the variant does. `builds`, at submit: the
    // build each scene had when the dispatch was recorded, (scene, serial),
    // which may have been built again since (the copy is then made from that
    // build's instances, astrack::InstancesAt); null, its latest. `restore`
    // gives the application's compute bindings back after the copies are
    // recorded. `heaps`: the descriptor heaps bound at the dispatch, for the
    // table form. False with *why, nothing recorded but possibly copies, when
    // it cannot.
    bool DispatchOwn(ID3D12GraphicsCommandList4* cl, ID3D12Device5* dev, UINT gx, UINT gy, UINT gz,
                     const gidx::SceneSel& sel,
                     const std::vector<std::pair<D3D12_GPU_VIRTUAL_ADDRESS, UINT64>>* builds,
                     const void* owner, const std::function<void()>& restore,
                     const std::vector<ID3D12DescriptorHeap*>& heaps, std::string* why);

    // --- IUnknown ---
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** pp) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // --- ID3D12Object ---
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID g, UINT* s, void* d) override;
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID g, UINT s, const void* d) override;
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID g, const IUnknown* u) override;
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR n) override;

    // --- ID3D12DeviceChild ---
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid, void** pp) override;

    // --- ID3D12PipelineState ---
    HRESULT STDMETHODCALLTYPE GetCachedBlob(ID3DBlob** pp) override;

private:
    Dxr11RayQueryPso() = default;

    // Creation order, used only by the rqdispatch bisect below.
    int m_index = 0;
    ~Dxr11RayQueryPso();

    // (Re)build the shader table so that each record matches the geometry
    // that reaches it. The shim has one REAL hit group, of one type, plus two
    // that never commit, one of each type. A slot reached by the kind the real
    // group serves gets the real group; a slot reached only by the other kind
    // gets the rejecting group OF THAT KIND, so the geometry is traversed with
    // a record of the correct type and simply produces no hit.
    //
    // With record data, each record also carries a pointer, a local root SRV,
    // to its own (geometryIndex, contribution) pair in the same buffer.
    bool BuildTable(const std::vector<uint8_t>& kinds,
                    const std::vector<rq::RecordPair>& recPairs,
                    std::string* why);

    // The shim's own layout: its state object at some capacity per scene
    // slot, built from the lowered library kept here.
    struct Own {
        ID3D12StateObject* so = nullptr;
        ID3D12RootSignature* raygenRs = nullptr;   // the copies' root SRVs, and the key table
        ID3D12RootSignature* localRs = nullptr;    // the hit groups' pair, as m_localRs
        uint8_t idRay[32]{}, idMiss[32]{}, idNullTri[32]{}, idNullProc[32]{};
        // The real hit groups: one, or one per query with records per query
        // (0.77.0), the procedural one the rejecting one where a query has none.
        std::vector<std::array<uint8_t, 32>> idHit, idHitProc;
        std::vector<UINT> caps;                    // scenes per slot
        // 0: a root SRV per scene copy. 1: past the local root signature
        // size the GTX 1070 takes, the copies in one descriptor table, in the
        // shim's reserve of the bound heap, and the key table a root SRV
        // after it (0.63.0, proxy/heap_reserve.h; until then refused).
        UINT form = 0;
        bool Keyed() const { for (UINT c : caps) if (c > 1) return true; return false; }
        UINT Subs() const { UINT s = 0; for (UINT c : caps) s += c; return s; }
        ~Own();
    };
    bool EnsureOwn(const std::vector<UINT>& need, std::shared_ptr<Own>* out, std::string* why);
    bool BuildOwn(const std::vector<UINT>& caps, std::shared_ptr<Own>* out, std::string* why);
    std::vector<uint8_t> m_lib;                    // the lowered library
    UINT m_payloadBytes = 0;
    std::shared_ptr<Own> m_own;
    std::vector<std::shared_ptr<Own>> m_ownRetired;   // grown out of; lists may hold them
    std::vector<std::vector<UINT>> m_ownFailed;       // capacities that did not build
    std::string m_ownWhy;
    struct OwnTable {
        std::vector<uint64_t> key;
        ID3D12Resource* sbt = nullptr;
        D3D12_DISPATCH_RAYS_DESC desc{};
        std::shared_ptr<Own> own;
    };
    std::vector<OwnTable> m_ownTables;

    ID3D12Device5* m_dev = nullptr;
    ID3D12StateObject* m_so = nullptr;
    ID3D12RootSignature* m_rootSig = nullptr;   // the app's, kept alive
    // Does the shader ask what geometry or instance contribution it hit? Then
    // each hit record points at its pair through a LOCAL ROOT SRV, read with
    // rawBufferLoad. Not a cbuffer: a hit shader reading a cbuffer through the
    // local root signature crashes the Pascal driver, see
    // phase5/cases/driver-crash/README.md.
    bool m_recordConstants = false;
    // The lowered query reads committed state inside its loop (0.66.0).
    bool m_track = false;
    // Tracked procedural (0.71.0): the procedural hit group has AnyHitProc.
    // Kept for the shim's own layout, which until 0.77.0 built without it.
    bool m_trackProc = false;
    std::vector<QueryShape> m_perQuery;   // see NeedsOwn
    std::shared_ptr<SplitParts> m_split;  // see Split
    gidx::Scenes m_scenes;
    ID3D12RootSignature* m_localRs = nullptr;   // owned; null without record data
    // What the current table's records point at, one pair per record.
    std::vector<rq::RecordPair> m_recPairs;
    // A dispatch can rebuild the table, and command lists are recorded on
    // several threads.
    std::mutex m_lock;
    bool m_hasAnyHit = false;
    bool m_hasIntersection = false;
    bool m_needsBoth = false;
    ID3D12Resource* m_sbt = nullptr;            // raygen, miss, hit, one buffer
    // Tables already built, per scene layout, OWNING their buffers; m_sbt
    // points into one of them. An engine can alternate between two layouts
    // every frame, and Escher did: 0.39.1 built a new table on every flip,
    // 1095 in one run, and freed none. Evicted tables go to m_spare, since a
    // dispatch may still be using them.
    struct CachedTable {
        std::vector<uint8_t> kinds;
        std::vector<rq::RecordPair> pairs;
        ID3D12Resource* sbt = nullptr;
        D3D12_DISPATCH_RAYS_DESC desc{};
    };
    std::vector<CachedTable> m_tables;
    // Evicted tables. A dispatch recorded against one may still be in flight,
    // so each is reused or released only once gpuhold says nothing can read
    // it any more. Until 0.40.2 they were held until the pipeline died, and
    // Escher's open world, a new layout nearly every frame, piled up about
    // 3 GB of them in 7 minutes.
    std::vector<ID3D12Resource*> m_spare;
    // Which geometry kinds the lowered shader actually commits. Both can be
    // true, and that is the case with two real hit groups.
    bool m_servesTri = false;
    bool m_servesProc = false;
    // The identifiers, kept so the table can be rebuilt without going back to
    // the state object. m_idNullTri and m_idNullProc are the hit groups that
    // never commit, one per geometry type.
    uint8_t m_idRay[32]{}, m_idMiss[32]{};
    uint8_t m_idNullTri[32]{}, m_idNullProc[32]{};
    // The REAL hit group, one per baked pair (exactly one when there is no
    // record constant). Only a both-kinds shader has a second real group per
    // pair: one of each type, with its own closest-hit, because the committed
    // status differs.
    std::vector<std::array<uint8_t, 32>> m_idHit;
    std::vector<std::array<uint8_t, 32>> m_idHitProc;
    // What the current table was built for, so a rebuild happens when the
    // scene's layout changes and not otherwise.
    std::vector<uint8_t> m_kinds;
    D3D12_DISPATCH_RAYS_DESC m_desc{};
    UINT m_threads[3] = { 1, 1, 1 };
    LONG m_refs = 1;
};

// Plan step 6 (0.91.0): a RayQuery PIXEL shader, split across its draw. A
// pixel shader cannot run in a raygen, so the draw runs three times over:
//
//   pass 0  the draw with part A in its count mode: every invocation counts
//           itself, so the node pool can be sized (read back at submit);
//   pass 1  the draw with part A: colour, depth and stencil writes off, the
//           depth and stencil tests off (a superset of the invocations the
//           real draw runs; a pixel shader writing memory runs late-z, all of
//           them), each invocation a node {x, y, primitive, sample, its live
//           values} in a per-pixel list;
//   Q       the query of every node, a RayQuery compute shader lowered as
//           any (this object's `q`);
//   pass 2  the draw as recorded, with part B, each invocation finding its
//           own node by key and going on from the query.
//
// All on the application's root signature with the scratch buffer appended
// (rq::SplitAtQuery, proxy/rewriter/split.h, the pixel mode). The
// application holds `carrier`, its own pipeline without a pixel shader,
// which is never drawn with: a draw is intercepted.
class Dxr11DrawPso : public IUnknown {
public:
    static ID3D12PipelineState* TryCreate(ID3D12Device5* dev, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc,
                                          std::string* why);
    // The stream form, CreatePipelineState (0.97.0): every pass made from a
    // copy of the application's stream.
    static ID3D12PipelineState* TryCreateStream(ID3D12Device5* dev, const D3D12_PIPELINE_STATE_STREAM_DESC* desc,
                                                std::string* why);
    // A RayQuery MESH shader (0.104.0), split at its query as a compute shader
    // is: part A a compute pipeline (pass1), the query part lowered (q), part
    // B the application's mesh pipeline with B as its mesh shader (pass2),
    // all on its root signature with the scratch buffer appended (param).
    static ID3D12PipelineState* TryCreateMesh(ID3D12Device5* dev, const D3D12_PIPELINE_STATE_STREAM_DESC* desc,
                                              std::string* why);
    static Dxr11DrawPso* From(ID3D12PipelineState* p);

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    ID3D12PipelineState* pass1 = nullptr;   // part A (pass 0 and pass 1)
    ID3D12PipelineState* pass2 = nullptr;   // part B; with the query in a loop, part F (0.95.0)
    // The query in a loop (0.95.0): rounds of A, Q and B at submit, B with
    // nothing written but the nodes (passB), until no invocation goes round;
    // then part F, the draw as made, writing what B left in each node.
    bool loops = false;
    ID3D12PipelineState* passB = nullptr;
    // A RayQuery VERTEX shader (plan step 6 c): passes 0 and 1 (and B's rounds)
    // draw the same vertices as a point list, part A alone; pass 2 is the
    // application's pipeline with B as its vertex shader. Pass 0's count is
    // the draw's IAVertices, from a pipeline statistics query.
    bool vertex = false;
    // Stream output declared (0.102.0): pass 2 runs even when pass 0 counted
    // no invocation, since its earlier stages write it whatever is rasterized.
    bool so = false;
    // A pass-through geometry shader the shim added behind tessellation
    // (0.99.0): a pipeline statistics query must not see its invocations
    // (0.103.0).
    bool addedGs = false;
    // A mesh shader's split (0.104.0): a group's dwords (groupshared saved) and
    // its threads, for the scratch buffer.
    bool mesh = false;
    UINT G = 0, NT = 0;
    // A RayQuery pixel shader behind a mesh shader (0.108.0): the pixel split,
    // its passes DispatchMesh calls (directly or by ExecuteIndirect).
    bool meshDraw = false;
    // A mesh shader's query in a loop (0.106.0): A, Q and B compute shaders
    // run in rounds at submit, as a compute shader's split in a loop is
    // (these parts, A pass1 and B passB, the query `q`); then part F, the
    // application's mesh pipeline with F as its mesh shader (pass2), writing
    // the mesh ops the rounds logged.
    std::shared_ptr<Dxr11RayQueryPso::SplitParts> meshSplit;
    // Without a loop meshSplit is A alone (no b), for an indirect DispatchMesh
    // (0.107.0), whose split runs at submit: A, the query, then pass2. And its
    // group count capture: the application's mesh pipeline with the capture
    // mesh shader, no pixel shader (RecordMeshCounts).
    ID3D12PipelineState* meshCount = nullptr;
    ID3D12RootSignature* meshCountRs = nullptr;
    // A RayQuery mesh shader behind an amplification shader (0.113.0,
    // proxy/rewriter/asfed.inc): the application's amplification shader as
    // the capture, a compute shader on `rs` writing each group's DispatchMesh
    // (its mesh grid and payload, payBytes) to a capture buffer; pass2 runs
    // the shim's amplification shader, dispatching each captured grid again
    // with the key part B reads after the payload.
    bool asFed = false;
    ID3D12PipelineState* asCapture = nullptr;
    UINT payBytes = 0;
    // And a RayQuery amplification shader in front of it (0.118.0): split too,
    // its part A (asA) and query part (asQ) compute over the amplification
    // grid, its scratch buffer at u1 (root parameter asParam), asK and asG
    // its dwords a thread and a group, asNT its threads; asCapture is then its
    // part B as the capture, reading that scratch buffer.
    ID3D12PipelineState* asA = nullptr;
    ID3D12PipelineState* asQCarrier = nullptr;
    Dxr11RayQueryPso* asQ = nullptr;        // owned by asQCarrier
    UINT asParam = 0, asK = 0, asG = 0, asNT = 0;
    // Its query in a loop (0.119.0): the amplification stage a split of its
    // own (`asStage`, owned): A, Q and B compute in rounds at submit, scratch
    // at u1, then its part F as the capture (asCapture, capStage set,
    // writing the capture buffer at root parameter capParam, u0), read back
    // before the mesh stage's tables are written.
    Dxr11DrawPso* asStage = nullptr;
    bool capStage = false;
    UINT capParam = 0;
    // A RayQuery vertex shader beside a RayQuery pixel shader (0.101.0): this
    // object is the pixel stage, its vertex shader the vertex stage's part B
    // (or F), and `vsStage` the vertex stage (passes 0 and 1, Q, B's rounds;
    // no pass 2 of its own), its node pool at u1 on the same root signature,
    // root parameter `vsParam` here, bound in every pass of this stage.
    Dxr11DrawPso* vsStage = nullptr;        // owned
    UINT vsParam = 0;
    ID3D12PipelineState* qCarrier = nullptr;
    Dxr11RayQueryPso* q = nullptr;          // owned by qCarrier
    ID3D12RootSignature* rs = nullptr;      // the application's, extended
    UINT param = 0;                         // the scratch buffer's root parameter
    UINT drawParam = 0;                     // the draw's root constant (0.94.0), an indirect draw's command
    UINT K = 0;                             // a node's field dwords, its flag included
    // And the dwords before them, the key and the link, from the split
    // (rq::SplitResult::nodeKey). A constant here was left at 0.91.0's 5
    // when 0.92.0 made the key 6: the pool came out short.
    UINT key = 0;

    // An indirect draw (0.93.0). Draw command signatures are tagged when the
    // application creates them: their stride, whether they set root
    // arguments, whether they draw indexed.
    static void TagSignature(ID3D12CommandSignature* sig, const D3D12_COMMAND_SIGNATURE_DESC* desc,
                             ID3D12RootSignature* rootSig);
    static bool DrawSignature(ID3D12CommandSignature* sig, UINT* stride, bool* rootArgs, bool* mesh = nullptr);
    // A signature that sets root arguments (0.123.0): its arguments as the
    // application gave them (false for one not tagged); the same signature on
    // this pipeline's extended root signature, for its passes (the root
    // parameters keep their indices), made once; and each command's root
    // arguments, captured into `*buf` and, copied, `*readback`: a record of
    // kRootArgsRecord dwords a command, 1 when the command ran, its mesh
    // group counts (0.124.0), then its root arguments in signature order (a
    // root view's address as two dwords). Optionally (0.124.0) the group
    // counts in RecordMeshCounts's layout too. Replaces the
    // graphics root signature, pipeline and topology: the caller restores them.
    static bool SignatureArgs(ID3D12CommandSignature* sig, std::vector<D3D12_INDIRECT_ARGUMENT_DESC>* out);
    static const UINT kRootArgsRecord = 66;   // dwords (proxy/root_args_vs.hlsl)
    ID3D12CommandSignature* PassSignature(ID3D12Device* dev, ID3D12CommandSignature* sig);
    bool RecordRootArgs(ID3D12GraphicsCommandList4* cl, ID3D12Device* dev, ID3D12CommandSignature* sig, bool mesh,
                        UINT maxCount, ID3D12Resource* args, UINT64 argOffset, UINT stride,
                        Microsoft::WRL::ComPtr<ID3D12Resource>* buf, Microsoft::WRL::ComPtr<ID3D12Resource>* readback,
                        UINT* words, std::string* why, ID3D12Resource* countBuf = nullptr, UINT64 countOffset = 0,
                        Microsoft::WRL::ComPtr<ID3D12Resource>* counts = nullptr,
                        Microsoft::WRL::ComPtr<ID3D12Resource>* countsReadback = nullptr);
    bool RecordMeshCounts(ID3D12GraphicsCommandList4* cl, ID3D12Device* dev, ID3D12CommandSignature* sig,
                          UINT maxCount, ID3D12Resource* args, UINT64 argOffset, UINT stride,
                          ID3D12Resource* countBuf, UINT64 countOffset,
                          Microsoft::WRL::ComPtr<ID3D12Resource>* counts,
                          Microsoft::WRL::ComPtr<ID3D12Resource>* readback, std::string* why);
    // The number of commands a count buffer lets run, read without touching
    // the buffer's state: an ExecuteIndirect of the shim's own, {k + 1, one
    // group} a command, with the application's count buffer as its count,
    // each command an atomic max of k + 1 into `out` (a UAV address). False
    // when the capture cannot be made.
    bool RecordCommandCount(ID3D12GraphicsCommandList4* cl, ID3D12Device* dev, UINT maxCount,
                            ID3D12Resource* countBuf, UINT64 countOffset, D3D12_GPU_VIRTUAL_ADDRESS out,
                            std::string* why);

    // A scratch buffer of at least `bytes` no other list can still read, now
    // used by `owner`; the pass 0 counter likewise (64 bytes). Null when it
    // cannot be created.
    ID3D12Resource* Scratch(ID3D12Device* dev, UINT64 bytes, const void* owner);
    ID3D12Resource* Counter(ID3D12Device* dev, const void* owner);
    // Upload buffers to fill a pool's list heads (0xFFFFFFFF) and node 0
    // (zeros) from: at least `bytes`, kept until this object dies.
    ID3D12Resource* Fill(ID3D12Device* dev, UINT64 bytes, bool ones);
private:
    friend struct Dxr11DrawMaker;   // the core both forms share (0.97.0)
    Dxr11DrawPso() = default;
    ~Dxr11DrawPso();
    std::mutex m_lock;
    std::vector<std::pair<ID3D12Resource*, const void*>> m_pool, m_counters;
    std::vector<ID3D12Resource*> m_fills[2];
    // The command count capture (0.93.0): its pipeline, signature, and
    // argument buffers (the smaller ones kept: a list may still read them).
    ID3D12RootSignature* m_countRs = nullptr;
    ID3D12PipelineState* m_countPso = nullptr;
    ID3D12CommandSignature* m_countSig = nullptr;
    std::vector<ID3D12Resource*> m_countArgs;
    // Root arguments (0.123.0): the pass signatures and capture signatures,
    // each beside the application's it was made from (held), and the capture
    // pipelines (proxy/root_args_vs.hlsl, root_args_ms.hlsl) on m_capRs.
    std::vector<std::pair<ID3D12CommandSignature*, ID3D12CommandSignature*>> m_passSigs, m_capSigs;
    ID3D12RootSignature* m_capRs = nullptr;
    ID3D12PipelineState* m_capVs = nullptr;
    ID3D12PipelineState* m_capMs = nullptr;
    LONG m_refs = 1;
};

// {3D9A6F21-7C4B-4E85-B1D0-5A2E8C47F913}
extern const GUID IID_Dxr11DrawPso;
