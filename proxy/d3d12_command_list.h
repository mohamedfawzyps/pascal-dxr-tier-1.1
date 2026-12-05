// Phase 4 (S1) - ID3D12GraphicsCommandList4 wrapper.
//
// The other half of the hybrid. The queue is hooked, the list is wrapped, and
// both choices are forced by measurement rather than taste. See
// docs/phase4-indirect-design.md, and the reasoning summary in queue_hook.h.
//
// Wrapping is safe here precisely because nothing outside D3D12 ever holds a
// command list. The one place a wrapper would leak out is
// ID3D12CommandQueue::ExecuteCommandLists, and that is exactly what the queue
// vtable hook exists to intercept and unwrap.
//
// Right now every method is a straight forward. The point of the wrapper is the
// seat it creates: ExecuteIndirect for the DISPATCH_RAYS substitution, and the
// binding calls, which segmentation has to replay after a split because Reset
// clears all of them.

#pragma once

#include <d3d12.h>
#include <wrl/client.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "geom_index_so.h"
#include "query_split.h"

namespace rgq { struct Info; }

// --- command list splitting -------------------------------------------------
//
// An indirect ray dispatch cannot be serviced at record time when its argument
// buffer lives on the GPU, because the dimensions do not exist yet. The shim
// therefore records into a SEQUENCE of real command lists, splitting at the
// ExecuteIndirect, and the queue hook plays them back as:
//
//     submit segment N  ->  wait  ->  read the dimensions  ->
//     record and submit a dispatch-only list  ->  submit segment N+1
//
// The dispatch list can only be recorded once the dimensions are known, which is
// why it is built at submit time rather than during recording.
//
// Splitting costs the binding state: Reset clears everything, so whatever the
// application had set has to be replayed at the head of the continuation
// segment, and again in the dispatch list. That is what Dxr11Bindings is for.

// One root parameter's last-set value on the compute pipeline, which is the one
// DispatchRays uses.
struct Dxr11RootParam {
    enum Kind : unsigned char { None, Table, Constants, CBV, SRV, UAV };
    Kind kind = None;
    D3D12_GPU_DESCRIPTOR_HANDLE table{};
    D3D12_GPU_VIRTUAL_ADDRESS   address = 0;
    std::vector<UINT>           constants;
};

// Enough state to make a DispatchRays behave as the application intended. This
// is the COMPUTE pipeline only, which is what DispatchRays uses, and it is all
// the dispatch-only list needs.
struct Dxr11Bindings {
    static const UINT kMaxRootParams = 64;   // a root signature is 64 DWORDs

    ID3D12RootSignature* rootSig = nullptr;
    ID3D12StateObject*   stateObject = nullptr;
    std::vector<ID3D12DescriptorHeap*> heaps;
    Dxr11RootParam roots[kMaxRootParams];

    void Retain();      // AddRef everything held
    void ReleaseAll();  // and let it go
    // Replays in dependency order: heaps, then root signature (which clears the
    // root parameters), then the parameters, then the state object.
    void Replay(ID3D12GraphicsCommandList4* cl) const;
};

// Everything else Reset clears.
//
// The dispatch-only list does not need any of this. The CONTINUATION segment
// does: the application carries on recording into it believing its graphics
// state is still bound, and a fresh command list has none. Tracking only root
// parameters would not be enough, since a draw also needs its pipeline state,
// topology, viewports, targets and buffers.
struct Dxr11GfxState {
    static const UINT kMaxRootParams = 64;
    static const UINT kMaxRTs = 8;
    static const UINT kMaxVBs = 32;

    ID3D12PipelineState* pso = nullptr;
    ID3D12RootSignature* rootSig = nullptr;
    Dxr11RootParam       roots[kMaxRootParams];

    bool hasTopology = false;
    D3D12_PRIMITIVE_TOPOLOGY topology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;

    std::vector<D3D12_VIEWPORT> viewports;
    std::vector<D3D12_RECT>     scissors;

    bool  hasBlendFactor = false;  FLOAT blendFactor[4] = { 0, 0, 0, 0 };
    bool  hasStencilRef = false;   UINT  stencilRef = 0;

    bool hasRTs = false;
    UINT numRTs = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE rtHandles[kMaxRTs]{};
    BOOL rtsSingleHandle = FALSE;
    bool hasDSV = false;
    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle{};

    bool hasIB = false;  D3D12_INDEX_BUFFER_VIEW ib{};
    unsigned long vbMask = 0;  D3D12_VERTEX_BUFFER_VIEW vbs[kMaxVBs]{};

    bool  hasDepthBounds = false;  FLOAT depthMin = 0, depthMax = 1;
    bool  hasViewInstanceMask = false;  UINT viewInstanceMask = 0;

    // Stream output targets (0.102.0): a RayQuery draw's split writes them in
    // its last pass alone, and a list made at submit has none.
    bool hasSO = false;
    D3D12_STREAM_OUTPUT_BUFFER_VIEW so[D3D12_SO_BUFFER_SLOT_COUNT]{};

    void Retain();
    void ReleaseAll();
    void Replay(ID3D12GraphicsCommandList4* cl) const;

    // NOT tracked, and nothing has needed it yet: predication, sample
    // positions and shading rate. Each would be a few more fields here if an
    // application turns out to set them across a split.
};

// A draw of a RayQuery pixel shader's pipeline (0.91.0, plan step 6): the
// draw's whole graphics state as recorded and its arguments, drawn at submit
// once pass 0's count is read back (rq_pipeline.h, Dxr11DrawPso).
struct Dxr11DrawPend {
    Dxr11GfxState gfx;                         // retained
    // The application's queries open at the draw (0.103.0): its last pass,
    // the draw as the application made it, counted at submit in these parts.
    qsplit::Parts queryParts;
    std::vector<ID3D12DescriptorHeap*> heaps;  // retained
    bool indexed = false;
    // A DispatchMesh (0.108.0): args[0..2] its groups, or an indirect one's
    // DISPATCH_MESH commands.
    bool mesh = false;
    UINT args[5] = { 0, 0, 0, 0, 0 };
    class Dxr11DrawPso* dp = nullptr;          // kept alive by `carrier`
    Microsoft::WRL::ComPtr<ID3D12PipelineState> carrier;
    Microsoft::WRL::ComPtr<ID3D12Resource> counter;
    // An indirect draw (0.93.0): pass 0 is the application's ExecuteIndirect
    // whole; passes 1 and 2 run its commands one by one, each with its index
    // in the pool header (dword 24), since SV_PrimitiveID and SV_InstanceID
    // start again every command. `commands` is known at submit: maxCount, or
    // what the count buffer let run (counter dword 8, captured in pass 0).
    bool indirect = false;
    Microsoft::WRL::ComPtr<ID3D12CommandSignature> sig;
    Microsoft::WRL::ComPtr<ID3D12Resource> argBuf, countBuf;
    UINT64 argOffset = 0, countOffset = 0;
    UINT stride = 0, maxCount = 0, commands = 1;
    // A vertex shader's draw (plan step 6 c): pass 0's pipeline statistics,
    // resolved into the readback at byte 64.
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> stats;
    // A RayQuery vertex shader beside a RayQuery pixel shader (0.101.0): the
    // vertex stage's draw has `then`, the pixel stage's, whose pass 0 it draws
    // at submit once its query has run, in place of a pass 2 of its own. The
    // pixel stage's has `afterVs`, `vsPool` (the vertex stage's node pool,
    // bound in every pass of it, set when that pass 0 is recorded) and
    // `readback` (its pass 0's).
    std::shared_ptr<Dxr11DrawPend> then;
    bool afterVs = false;
    UINT heads = 0;   // its pool's list heads, as set up at submit
    Microsoft::WRL::ComPtr<ID3D12Resource> vsPool, readback;
    // A looping RayQuery amplification shader's stage in front of a RayQuery
    // mesh shader (0.119.0): part F is the capture, into capBuf (capBytes),
    // copied to `readback` and waited for, so the mesh stage's pending after
    // it can read it.
    Microsoft::WRL::ComPtr<ID3D12Resource> capBuf;
    UINT64 capBytes = 0;
    // Any RayQuery amplification stage of a pair (0.120.0): `capStage`. An
    // indirect command's (`capAtSubmit`): capBuf and readback made at submit,
    // once its grid is read. The mesh stage's pending after it names it in
    // `capFrom` and takes its readback.
    bool capStage = false;
    bool capAtSubmit = false;
    std::shared_ptr<Dxr11DrawPend> capFrom;
    // A command of an indirect draw whose signature sets root arguments
    // (0.123.0): `cmdIndex` its place (-1 otherwise), `allCount` the
    // ExecuteIndirect's maxCount (a count buffer is read against it); its
    // passes run it alone through `sig`, the application's signature until
    // PrepareDraw puts the stage's pass signature there. Every command's root
    // arguments were captured into `rootCapBuf`, copied to `rootCap`: a
    // record of rootWords + 1 dwords each, 1 if it ran, then the values of
    // `rootArgs` (the signature's arguments) in order.
    int cmdIndex = -1;
    UINT allCount = 0;
    UINT rootWords = 0;
    Microsoft::WRL::ComPtr<ID3D12Resource> rootCap, rootCapBuf;
    std::vector<D3D12_INDIRECT_ARGUMENT_DESC> rootArgs;
    ~Dxr11DrawPend() {
        gfx.ReleaseAll();
        for (auto* h : heaps) if (h) h->Release();
    }
};

// A dispatch that could not be issued at record time. The readback buffer
// receives the argument buffer's contents once the preceding segment has run.
struct Dxr11PendingDispatch {
    Microsoft::WRL::ComPtr<ID3D12Resource> readback;
    UINT64        readbackOffset = 0;
    Dxr11Bindings bindings;
    // Set for an indirect COMPUTE dispatch of a lowered RayQuery pipeline,
    // where the readback holds three group counts rather than a
    // D3D12_DISPATCH_RAYS_DESC. `rqRef` holds the reference that keeps `rq`
    // alive until the dispatch is issued; `counts` is the capture's own UAV.
    class Dxr11RayQueryPso*                      rq = nullptr;
    Microsoft::WRL::ComPtr<ID3D12PipelineState>  rqRef;
    Microsoft::WRL::ComPtr<ID3D12Resource>       counts;
    // The scene it traces, resolved when it was recorded; `rqExact` false
    // means not resolved, judged over every live structure.
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS>       rqScenes;
    bool                                         rqExact = false;
    // Which build of each of those scenes the dispatch traces (the latest
    // when it was recorded): its table is made from exactly that build's
    // instances at submit (0.52.0).
    std::vector<UINT64>                          rqBuilds;
    // Which scene each of its scene slots traces, keys included, from the
    // bindings as recorded: for the shim's own layout (0.61.0).
    gidx::SceneSel                               rqSel;
    // A DIRECT Dispatch deferred to submit because what was known about its
    // scene was an older build's (0.52.0): its group counts, no readback.
    bool                                         rqDirect = false;
    UINT                                         rqGroups[3] = { 0, 0, 0 };
    // An indirect dispatch of a split pipeline (0.84.0): A and B around the
    // query, issued at submit with the group counts read back.
    bool                                         rqSplit = false;
    // A draw of a RayQuery pixel shader (0.91.0): pass 1, Q (this pending
    // dispatch's `rq`) and pass 2 at submit; `readback` holds pass 0's count.
    std::shared_ptr<Dxr11DrawPend>               rqDraw;
    // A mesh shader's query in a loop (0.106.0): its rounds the split parts of
    // meshF->dp, then part F, a DispatchMesh of args[0..2] groups on meshF's
    // graphics state, counted in its query parts.
    std::shared_ptr<Dxr11DrawPend>               meshF;
    // An indirect DispatchMesh (0.107.0), with or without a loop: command
    // `meshCmd` of it, its groups read at submit from `readback` (bytes
    // 16 + 12 meshCmd), skipped when a count buffer (meshCounted, dword 0) let
    // fewer run. Without a loop meshF's pipeline runs B, after A and the
    // query, no rounds.
    bool                                         meshIndirect = false;
    bool                                         meshCounted = false;
    UINT                                         meshCmd = 0;
    // A RayQuery mesh shader behind an amplification shader (0.113.0): the
    // capture of its amplification shader in `readback`, read at submit into
    // the tables A and the query run over (asfed.inc).
    bool                                         meshAsFed = false;
    // Of an indirect DispatchMesh (0.114.0): command meshCmd's amplification
    // grid read at submit from `readback`, as meshIndirect's, and the
    // amplification shader captured there, on a list of the shim's.
    bool                                         meshAsFedIndirect = false;
    // An indirect DispatchRays of a GeometryIndex() pipeline: the scene it
    // traces, resolved when recorded, for the shim's table at submit.
    bool                                         giScenesSet = false;
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS>       giScenes;
    bool                                         giExact = false;
    // Which scene each of the variant's scene slots traces (0.59.0).
    gidx::SceneSel                               giSel;
    // Which build of each of those scenes it traces, the latest when it was
    // recorded: the table is made from exactly that build's instances at
    // submit (0.54.0).
    std::vector<UINT64>                          giBuilds;
    // A DIRECT DispatchRays deferred to submit because its scene was not read
    // from its latest build (0.54.0): its arguments, no readback.
    bool                                         giDirect = false;
    D3D12_DISPATCH_RAYS_DESC                     giDesc{};
    // A RayQuery DXR shader's dispatch (proxy/rg_query) deferred the same
    // way (0.112.0): the scenes its queries trace, and the build of each it
    // was recorded against, read at submit before it is issued.
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS>       rgqScenes;
    std::vector<UINT64>                          rgqBuilds;
    // Its scene is in its records, through their local root signatures: the
    // raygen record (0.55.0), and with a recursion depth above 1 the miss and
    // hit tables (0.56.0), which could not all be read when it was recorded.
    // Read at submit, from `giRecord[k]` (copies recorded before it, k 0
    // raygen, 1 miss, 2 hit) or the memory itself. `giSerial`: the build
    // serial then, so a build of the scene recorded after it is told apart.
    bool                                         giLocal = false;
    UINT64                                       giSerial = 0;
    Microsoft::WRL::ComPtr<ID3D12Resource>       giRecord[3], giRecordScratch[3];
};

// A closed segment, followed by the dispatches that could not be recorded until
// its contents had run. Several dispatches share one segment, and therefore one
// sync, whenever the application issued them with no GPU work in between.
struct Dxr11Segment {
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> list;  // closed
    std::vector<Dxr11PendingDispatch> pendings;
};

// A dispatch-only list and its allocator, reusable once the GPU has passed the
// fence value recorded when it was submitted. Pooling is what lets the submit
// path signal without blocking: the old code waited after every dispatch purely
// to know the list was safe to reuse, which doubled the number of stalls.
struct Dxr11DispatchList {
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator>     alloc;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> list;
    UINT64 fenceValue = 0;
};

// Private interface used only so the queue hook can tell one of our wrappers
// from a real command list. Not exposed to applications.
// {A6B41C7E-2E5D-4C3B-9F80-1D4E6A0F2B91}
extern const GUID IID_Dxr11CommandList;

class Dxr11RayQueryPso;
class Dxr11DrawPso;

// An application query open on the list (0.103.0), and the parts it was cut
// into where the shim's own work went between.
struct Dxr11ActiveQuery {
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> heap;
    D3D12_QUERY_TYPE type = D3D12_QUERY_TYPE_OCCLUSION;
    UINT index = 0;
    qsplit::Parts parts;
};
namespace gidx { struct Scenes; struct Info; struct LocalRecord; }

class Dxr11CommandList : public ID3D12GraphicsCommandList10 {
public:
    // Takes ownership of one reference on `real`, and acquires its own on the
    // GraphicsCommandList5/6 interfaces if the runtime offers them.
    explicit Dxr11CommandList(ID3D12GraphicsCommandList4* real);
    ~Dxr11CommandList();

    ID3D12GraphicsCommandList4* Real() const { return m_real; }

    // Returns the real list if `maybeWrapped` is one of ours, else null.
    // Does not change the reference count of the returned pointer.
    static ID3D12CommandList* Unwrap(ID3D12CommandList* maybeWrapped);

    // Returns the wrapper if `maybe` is one of ours, else null. No ref change.
    static Dxr11CommandList* From(ID3D12CommandList* maybe);

    // True when this recording was split and needs the staged submission below.
    bool IsSplit() const { return !m_segments.empty(); }

    // Plays the recording back on `queue`, syncing at each split to read the
    // dispatch dimensions. `submit` is the ORIGINAL ExecuteCommandLists, since
    // ours is hooked. Returns false if it could not be done, in which case the
    // caller should fall back to submitting the list as-is.
    typedef void (STDMETHODCALLTYPE *SubmitFn)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
    bool SubmitSegmented(ID3D12CommandQueue* queue, SubmitFn submit);

    // --- IUnknown ---
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override;
    ULONG   STDMETHODCALLTYPE AddRef() override;
    ULONG   STDMETHODCALLTYPE Release() override;

    // --- ID3D12Object ---
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID guid, UINT* pDataSize, void* pData) override;
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID guid, UINT DataSize, const void* pData) override;
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID guid, const IUnknown* pData) override;
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR Name) override;

    // --- ID3D12DeviceChild ---
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid, void** ppvDevice) override;

    // --- ID3D12CommandList ---
    D3D12_COMMAND_LIST_TYPE STDMETHODCALLTYPE GetType() override;

    // --- ID3D12GraphicsCommandList ---
    HRESULT STDMETHODCALLTYPE Close() override;
    HRESULT STDMETHODCALLTYPE Reset(ID3D12CommandAllocator* pAllocator, ID3D12PipelineState* pInitialState) override;
    void STDMETHODCALLTYPE ClearState(ID3D12PipelineState* pPipelineState) override;
    void STDMETHODCALLTYPE DrawInstanced(UINT VertexCountPerInstance, UINT InstanceCount, UINT StartVertexLocation, UINT StartInstanceLocation) override;
    void STDMETHODCALLTYPE DrawIndexedInstanced(UINT IndexCountPerInstance, UINT InstanceCount, UINT StartIndexLocation, INT BaseVertexLocation, UINT StartInstanceLocation) override;
    void STDMETHODCALLTYPE Dispatch(UINT ThreadGroupCountX, UINT ThreadGroupCountY, UINT ThreadGroupCountZ) override;
    void STDMETHODCALLTYPE CopyBufferRegion(ID3D12Resource* pDstBuffer, UINT64 DstOffset, ID3D12Resource* pSrcBuffer, UINT64 SrcOffset, UINT64 NumBytes) override;
    void STDMETHODCALLTYPE CopyTextureRegion(const D3D12_TEXTURE_COPY_LOCATION* pDst, UINT DstX, UINT DstY, UINT DstZ, const D3D12_TEXTURE_COPY_LOCATION* pSrc, const D3D12_BOX* pSrcBox) override;
    void STDMETHODCALLTYPE CopyResource(ID3D12Resource* pDstResource, ID3D12Resource* pSrcResource) override;
    void STDMETHODCALLTYPE CopyTiles(ID3D12Resource* pTiledResource, const D3D12_TILED_RESOURCE_COORDINATE* pTileRegionStartCoordinate, const D3D12_TILE_REGION_SIZE* pTileRegionSize, ID3D12Resource* pBuffer, UINT64 BufferStartOffsetInBytes, D3D12_TILE_COPY_FLAGS Flags) override;
    void STDMETHODCALLTYPE ResolveSubresource(ID3D12Resource* pDstResource, UINT DstSubresource, ID3D12Resource* pSrcResource, UINT SrcSubresource, DXGI_FORMAT Format) override;
    void STDMETHODCALLTYPE IASetPrimitiveTopology(D3D12_PRIMITIVE_TOPOLOGY PrimitiveTopology) override;
    void STDMETHODCALLTYPE RSSetViewports(UINT NumViewports, const D3D12_VIEWPORT* pViewports) override;
    void STDMETHODCALLTYPE RSSetScissorRects(UINT NumRects, const D3D12_RECT* pRects) override;
    void STDMETHODCALLTYPE OMSetBlendFactor(const FLOAT BlendFactor[4]) override;
    void STDMETHODCALLTYPE OMSetStencilRef(UINT StencilRef) override;
    void STDMETHODCALLTYPE SetPipelineState(ID3D12PipelineState* pPipelineState) override;
    void STDMETHODCALLTYPE ResourceBarrier(UINT NumBarriers, const D3D12_RESOURCE_BARRIER* pBarriers) override;
    void STDMETHODCALLTYPE ExecuteBundle(ID3D12GraphicsCommandList* pCommandList) override;
    void STDMETHODCALLTYPE SetDescriptorHeaps(UINT NumDescriptorHeaps, ID3D12DescriptorHeap* const* ppDescriptorHeaps) override;
    void STDMETHODCALLTYPE SetComputeRootSignature(ID3D12RootSignature* pRootSignature) override;
    void STDMETHODCALLTYPE SetGraphicsRootSignature(ID3D12RootSignature* pRootSignature) override;
    void STDMETHODCALLTYPE SetComputeRootDescriptorTable(UINT RootParameterIndex, D3D12_GPU_DESCRIPTOR_HANDLE BaseDescriptor) override;
    void STDMETHODCALLTYPE SetGraphicsRootDescriptorTable(UINT RootParameterIndex, D3D12_GPU_DESCRIPTOR_HANDLE BaseDescriptor) override;
    void STDMETHODCALLTYPE SetComputeRoot32BitConstant(UINT RootParameterIndex, UINT SrcData, UINT DestOffsetIn32BitValues) override;
    void STDMETHODCALLTYPE SetGraphicsRoot32BitConstant(UINT RootParameterIndex, UINT SrcData, UINT DestOffsetIn32BitValues) override;
    void STDMETHODCALLTYPE SetComputeRoot32BitConstants(UINT RootParameterIndex, UINT Num32BitValuesToSet, const void* pSrcData, UINT DestOffsetIn32BitValues) override;
    void STDMETHODCALLTYPE SetGraphicsRoot32BitConstants(UINT RootParameterIndex, UINT Num32BitValuesToSet, const void* pSrcData, UINT DestOffsetIn32BitValues) override;
    void STDMETHODCALLTYPE SetComputeRootConstantBufferView(UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) override;
    void STDMETHODCALLTYPE SetGraphicsRootConstantBufferView(UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) override;
    void STDMETHODCALLTYPE SetComputeRootShaderResourceView(UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) override;
    void STDMETHODCALLTYPE SetGraphicsRootShaderResourceView(UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) override;
    void STDMETHODCALLTYPE SetComputeRootUnorderedAccessView(UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) override;
    void STDMETHODCALLTYPE SetGraphicsRootUnorderedAccessView(UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) override;
    void STDMETHODCALLTYPE IASetIndexBuffer(const D3D12_INDEX_BUFFER_VIEW* pView) override;
    void STDMETHODCALLTYPE IASetVertexBuffers(UINT StartSlot, UINT NumViews, const D3D12_VERTEX_BUFFER_VIEW* pViews) override;
    void STDMETHODCALLTYPE SOSetTargets(UINT StartSlot, UINT NumViews, const D3D12_STREAM_OUTPUT_BUFFER_VIEW* pViews) override;
    void STDMETHODCALLTYPE OMSetRenderTargets(UINT NumRenderTargetDescriptors, const D3D12_CPU_DESCRIPTOR_HANDLE* pRenderTargetDescriptors, BOOL RTsSingleHandleToDescriptorRange, const D3D12_CPU_DESCRIPTOR_HANDLE* pDepthStencilDescriptor) override;
    void STDMETHODCALLTYPE ClearDepthStencilView(D3D12_CPU_DESCRIPTOR_HANDLE DepthStencilView, D3D12_CLEAR_FLAGS ClearFlags, FLOAT Depth, UINT8 Stencil, UINT NumRects, const D3D12_RECT* pRects) override;
    void STDMETHODCALLTYPE ClearRenderTargetView(D3D12_CPU_DESCRIPTOR_HANDLE RenderTargetView, const FLOAT ColorRGBA[4], UINT NumRects, const D3D12_RECT* pRects) override;
    void STDMETHODCALLTYPE ClearUnorderedAccessViewUint(D3D12_GPU_DESCRIPTOR_HANDLE ViewGPUHandleInCurrentHeap, D3D12_CPU_DESCRIPTOR_HANDLE ViewCPUHandle, ID3D12Resource* pResource, const UINT Values[4], UINT NumRects, const D3D12_RECT* pRects) override;
    void STDMETHODCALLTYPE ClearUnorderedAccessViewFloat(D3D12_GPU_DESCRIPTOR_HANDLE ViewGPUHandleInCurrentHeap, D3D12_CPU_DESCRIPTOR_HANDLE ViewCPUHandle, ID3D12Resource* pResource, const FLOAT Values[4], UINT NumRects, const D3D12_RECT* pRects) override;
    void STDMETHODCALLTYPE DiscardResource(ID3D12Resource* pResource, const D3D12_DISCARD_REGION* pRegion) override;
    void STDMETHODCALLTYPE BeginQuery(ID3D12QueryHeap* pQueryHeap, D3D12_QUERY_TYPE Type, UINT Index) override;
    void STDMETHODCALLTYPE EndQuery(ID3D12QueryHeap* pQueryHeap, D3D12_QUERY_TYPE Type, UINT Index) override;
    void STDMETHODCALLTYPE ResolveQueryData(ID3D12QueryHeap* pQueryHeap, D3D12_QUERY_TYPE Type, UINT StartIndex, UINT NumQueries, ID3D12Resource* pDestinationBuffer, UINT64 AlignedDestinationBufferOffset) override;
    void STDMETHODCALLTYPE SetPredication(ID3D12Resource* pBuffer, UINT64 AlignedBufferOffset, D3D12_PREDICATION_OP Operation) override;
    void STDMETHODCALLTYPE SetMarker(UINT Metadata, const void* pData, UINT Size) override;
    void STDMETHODCALLTYPE BeginEvent(UINT Metadata, const void* pData, UINT Size) override;
    void STDMETHODCALLTYPE EndEvent() override;
    void STDMETHODCALLTYPE ExecuteIndirect(ID3D12CommandSignature* pCommandSignature, UINT MaxCommandCount, ID3D12Resource* pArgumentBuffer, UINT64 ArgumentBufferOffset, ID3D12Resource* pCountBuffer, UINT64 CountBufferOffset) override;

    // --- ID3D12GraphicsCommandList1 ---
    void STDMETHODCALLTYPE AtomicCopyBufferUINT(ID3D12Resource* pDstBuffer, UINT64 DstOffset, ID3D12Resource* pSrcBuffer, UINT64 SrcOffset, UINT Dependencies, ID3D12Resource* const* ppDependentResources, const D3D12_SUBRESOURCE_RANGE_UINT64* pDependentSubresourceRanges) override;
    void STDMETHODCALLTYPE AtomicCopyBufferUINT64(ID3D12Resource* pDstBuffer, UINT64 DstOffset, ID3D12Resource* pSrcBuffer, UINT64 SrcOffset, UINT Dependencies, ID3D12Resource* const* ppDependentResources, const D3D12_SUBRESOURCE_RANGE_UINT64* pDependentSubresourceRanges) override;
    void STDMETHODCALLTYPE OMSetDepthBounds(FLOAT Min, FLOAT Max) override;
    void STDMETHODCALLTYPE SetSamplePositions(UINT NumSamplesPerPixel, UINT NumPixels, D3D12_SAMPLE_POSITION* pSamplePositions) override;
    void STDMETHODCALLTYPE ResolveSubresourceRegion(ID3D12Resource* pDstResource, UINT DstSubresource, UINT DstX, UINT DstY, ID3D12Resource* pSrcResource, UINT SrcSubresource, D3D12_RECT* pSrcRect, DXGI_FORMAT Format, D3D12_RESOLVE_MODE ResolveMode) override;
    void STDMETHODCALLTYPE SetViewInstanceMask(UINT Mask) override;

    // --- ID3D12GraphicsCommandList2 ---
    void STDMETHODCALLTYPE WriteBufferImmediate(UINT Count, const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER* pParams, const D3D12_WRITEBUFFERIMMEDIATE_MODE* pModes) override;

    // --- ID3D12GraphicsCommandList3 ---
    void STDMETHODCALLTYPE SetProtectedResourceSession(ID3D12ProtectedResourceSession* pProtectedResourceSession) override;

    // --- ID3D12GraphicsCommandList4 ---
    void STDMETHODCALLTYPE BeginRenderPass(UINT NumRenderTargets, const D3D12_RENDER_PASS_RENDER_TARGET_DESC* pRenderTargets, const D3D12_RENDER_PASS_DEPTH_STENCIL_DESC* pDepthStencil, D3D12_RENDER_PASS_FLAGS Flags) override;
    void STDMETHODCALLTYPE EndRenderPass() override;
    void STDMETHODCALLTYPE InitializeMetaCommand(ID3D12MetaCommand* pMetaCommand, const void* pInitializationParametersData, SIZE_T InitializationParametersDataSizeInBytes) override;
    void STDMETHODCALLTYPE ExecuteMetaCommand(ID3D12MetaCommand* pMetaCommand, const void* pExecutionParametersData, SIZE_T ExecutionParametersDataSizeInBytes) override;
    void STDMETHODCALLTYPE BuildRaytracingAccelerationStructure(const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC* pDesc, UINT NumPostbuildInfoDescs, const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC* pPostbuildInfoDescs) override;
    void STDMETHODCALLTYPE EmitRaytracingAccelerationStructurePostbuildInfo(const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC* pDesc, UINT NumSourceAccelerationStructures, const D3D12_GPU_VIRTUAL_ADDRESS* pSourceAccelerationStructureData) override;
    void STDMETHODCALLTYPE CopyRaytracingAccelerationStructure(D3D12_GPU_VIRTUAL_ADDRESS DestAccelerationStructureData, D3D12_GPU_VIRTUAL_ADDRESS SourceAccelerationStructureData, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE Mode) override;
    void STDMETHODCALLTYPE SetPipelineState1(ID3D12StateObject* pStateObject) override;
    void STDMETHODCALLTYPE DispatchRays(const D3D12_DISPATCH_RAYS_DESC* pDesc) override;

    // --- ID3D12GraphicsCommandList5 ---
    // Covered because the log caught SimpleLighting querying for
    // ID3D12GraphicsCommandList5 and receiving an UNWRAPPED list, which would
    // have bypassed our ExecuteIndirect entirely.
    void STDMETHODCALLTYPE RSSetShadingRate(D3D12_SHADING_RATE baseShadingRate, const D3D12_SHADING_RATE_COMBINER* combiners) override;
    void STDMETHODCALLTYPE RSSetShadingRateImage(ID3D12Resource* shadingRateImage) override;

    // --- ID3D12GraphicsCommandList6 ---
    void STDMETHODCALLTYPE DispatchMesh(UINT ThreadGroupCountX, UINT ThreadGroupCountY, UINT ThreadGroupCountZ) override;

    // --- ID3D12GraphicsCommandList7 ---
    void STDMETHODCALLTYPE Barrier(UINT32 NumBarrierGroups, const D3D12_BARRIER_GROUP *pBarrierGroups) override;

    // --- ID3D12GraphicsCommandList8 ---
    void STDMETHODCALLTYPE OMSetFrontAndBackStencilRef(UINT FrontStencilRef, UINT BackStencilRef) override;

    // --- ID3D12GraphicsCommandList9 ---
    void STDMETHODCALLTYPE RSSetDepthBias(FLOAT DepthBias, FLOAT DepthBiasClamp, FLOAT SlopeScaledDepthBias) override;
    void STDMETHODCALLTYPE IASetIndexBufferStripCutValue(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE IBStripCutValue) override;

    // --- ID3D12GraphicsCommandList10 ---
    void STDMETHODCALLTYPE SetProgram(const D3D12_SET_PROGRAM_DESC *pDesc) override;
    void STDMETHODCALLTYPE DispatchGraph(const D3D12_DISPATCH_GRAPH_DESC *pDesc) override;

private:
    // Ends the current segment at an indirect dispatch: copies the arguments to
    // a readback buffer, closes the segment, opens a fresh one and replays the
    // bindings into it. Returns false if it could not, and the caller then
    // refuses the dispatch rather than issuing a wrong one.
    // Records the readback copy for an indirect dispatch and queues it, WITHOUT
    // closing the segment. The close is deferred so that a run of dispatches
    // with no work between them lands in one segment behind one sync.
    bool QueueSplit(ID3D12Resource* args, UINT64 argOffset);
    // The same, for ExecuteIndirect with a DISPATCH signature while a lowered
    // RayQuery pipeline is bound. See proxy/group_count.h.
    bool QueueStaleCompute(UINT x, UINT y, UINT z, const std::vector<D3D12_GPU_VIRTUAL_ADDRESS>& scenes);
    bool QueueSplitLoop(UINT x, UINT y, UINT z);
    bool QueueStaleRays(const D3D12_DISPATCH_RAYS_DESC& d,
                        const std::vector<D3D12_GPU_VIRTUAL_ADDRESS>& scenes,
                        const gidx::SceneSel& sel);
    // A RayQuery DXR shader's dispatch whose scene is not read from its
    // latest build: deferred to submit, where that build has run (0.112.0).
    bool QueueStaleRaygenQuery(const rgq::Info& info, const D3D12_DISPATCH_RAYS_DESC& d);
    // A GeometryIndex() dispatch whose scene is in records in GPU memory:
    // copies of those recorded, the dispatch deferred to submit.
    bool QueueLocalRays(gidx::Info& gi, const D3D12_DISPATCH_RAYS_DESC& d);
    // The raygen record of `d` and, with `all`, its miss and hit tables:
    // 1 all read (CPU-visible memory), 2 some in GPU memory, 0 unreadable.
    int ReadRecords(const D3D12_DISPATCH_RAYS_DESC& d, bool all, std::vector<uint8_t> out[3],
                    std::string* why);
    // The scenes those records name through their local root signatures;
    // with `sel`, what each record names for each scene slot `sel` leaves to
    // the records (0.59.0).
    bool RecordScenes(gidx::Info& gi, const Dxr11Bindings& b, const D3D12_DISPATCH_RAYS_DESC& d,
                      bool all, const std::vector<uint8_t> rec[3],
                      std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* srvs, std::string* why,
                      gidx::SceneSel* sel = nullptr);
    // Which scene each of the variant's scene slots traces, through the
    // global root signature `b` binds; a slot that is not there is left to
    // the records (-1).
    void GlobalSel(gidx::Info& gi, const Dxr11Bindings& b, gidx::SceneSel* sel);
    // The same for any scene scan: a lowered RayQuery library's, which has
    // no records of the application's to leave a slot to (0.61.0).
    void ScenesSel(const gidx::Scenes& scenes, const Dxr11Bindings& b, gidx::SceneSel* sel);
    void DispatchRaygenQuery(ID3D12GraphicsCommandList4* cl, const rgq::Info& info,
                             const Dxr11Bindings& b, const D3D12_DISPATCH_RAYS_DESC& d,
                             const void* owner, const std::function<void()>& restore);
    // At submit: every range of `rec` still empty, read from CPU-visible
    // memory, or copied from GPU memory, submitted and waited for once. Only
    // with GPU-written arguments, whose ranges are not known before.
    bool FillRecordsNow(ID3D12CommandQueue* queue, SubmitFn submit, HANDLE evt,
                        const D3D12_DISPATCH_RAYS_DESC& d, bool all, std::vector<uint8_t> rec[3],
                        std::string* why);
    bool QueueIndirectCompute(ID3D12CommandSignature* sig, ID3D12Resource* args,
                              UINT64 argOffset);
    // Gets the instance descriptions of a top-level build to the CPU, so the
    // shader table can know the contributions and the geometry types they
    // reach. Reads them outright when they are in CPU-visible memory;
    // otherwise records a copy that the queue hook picks up later.
    void CaptureInstances(const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC* desc);
    // Closes the segment if any dispatches are queued, and opens a continuation
    // with the bindings replayed. Called before recording anything that must be
    // ordered after those dispatches.
    void FlushQueuedSplit();
    // True when a dispatch is queued and the caller is about to record work.
    void WorkBarrier() { if (!m_openPendings.empty()) FlushQueuedSplit(); }
    // A lowered RayQuery compute dispatch, and one split at its query (0.84.0).
    void DispatchLowered(UINT x, UINT y, UINT z);
    void DispatchSplit(UINT x, UINT y, UINT z);
    // A RayQuery mesh shader's split (0.104.0): A and the query part, then
    // the application's DispatchMesh with part B.
    void DispatchMeshSplit(UINT x, UINT y, UINT z);
    // 0.106.0; an indirect DispatchMesh's command (0.107.0): `readback` its
    // groups, read at submit.
    void DrawSplitMesh(UINT x, UINT y, UINT z);   // 0.108.0
    // A draw's state kept for submit, its counter and readback, and the query
    // part's pending dispatch (0.91.0; a function of its own in 0.109.0).
    // Null, or why it cannot be.
    const char* PrepareDraw(const std::shared_ptr<Dxr11DrawPend>& d, class Dxr11DrawPso* stage,
                            Dxr11PendingDispatch* pd);
    void QueueMeshLoop(UINT x, UINT y, UINT z, ID3D12Resource* readback = nullptr, UINT cmd = 0,
                       bool counted = false, ID3D12Resource* counts = nullptr, bool asFed = false,
                       bool asFedIndirect = false, ID3D12Resource* capBuf = nullptr,
                       ID3D12Resource* capReadback = nullptr, UINT64 capBytes = 0, bool asStage = false);
    // Behind an amplification shader (0.113.0): its capture now, the rest at submit.
    void QueueMeshAsFed(UINT x, UINT y, UINT z);
    void MeshSplitIndirect(ID3D12CommandSignature* sig, UINT maxCount, ID3D12Resource* args, UINT64 argOffset,
                           ID3D12Resource* countBuf, UINT64 countOffset, UINT stride,
                           bool rootArgs = false);   // 0.107.0; root arguments 0.124.0
    // A draw with a RayQuery pixel shader's pipeline bound (0.91.0).
    void DrawSplit(bool indexed, UINT a, UINT b, UINT c, INT d, UINT e);
    // The same for an ExecuteIndirect of draws (0.93.0).
    void DrawSplitIndirect(ID3D12CommandSignature* sig, UINT maxCount, ID3D12Resource* args, UINT64 argOffset,
                           ID3D12Resource* countBuf, UINT64 countOffset);
    void DrawSplitCommon(std::shared_ptr<Dxr11DrawPend> pend);
    // After a capture borrowed the compute bindings: put them back.
    void RestoreComputeAfterCapture();
    // The scenes `sc` names, resolved through the bound compute root
    // signature (gidx::ResolveScenes). False with *why when not resolved.
    // `with`: bindings other than the list's current ones (a queued dispatch's).
    bool ResolveBoundScenes(const gidx::Scenes& sc, std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* out,
                            std::string* why, const Dxr11Bindings* with = nullptr,
                            const gidx::LocalRecord* local = nullptr, bool* needsLocal = nullptr,
                            std::vector<std::pair<UINT, D3D12_GPU_VIRTUAL_ADDRESS>>* keys = nullptr);
    // The same for a GeometryIndex() pipeline, logged when not resolved. With
    // `d`, a scene in the raygen's local root signature is read from its
    // record; `*defer` when that record is in GPU memory (or, with no `d`,
    // when the record is needed at all), for the caller to resolve at submit.
    bool GeometryIndexScenes(gidx::Info& gi, std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* srvs,
                             const D3D12_DISPATCH_RAYS_DESC* d = nullptr, bool* defer = nullptr,
                             gidx::SceneSel* sel = nullptr);
    // The same for a lowered RayQuery pipeline, counted and logged.
    bool RayQueryScenes(Dxr11RayQueryPso* rq, std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* out);
    // 0.123.0: a command of an indirect draw whose signature sets root
    // arguments, its arguments set on the query part's bindings at submit.
    // `d` the pending's draw holding the command (its rqDraw or meshF).
    bool PatchRootArgs(Dxr11PendingDispatch& pend, Dxr11DrawPend& d);
    void DrawSplitRootArgs(ID3D12CommandSignature* sig, UINT maxCount, ID3D12Resource* args, UINT64 argOffset,
                           ID3D12Resource* countBuf, UINT64 countOffset, UINT stride, bool mesh);
    ID3D12Device5* RealDevice();

    ID3D12GraphicsCommandList4* m_real;
    // Null when the runtime does not offer them; QueryInterface then refuses the
    // matching IID rather than handing back a vtable it cannot honour.
    ID3D12GraphicsCommandList5* m_real5;
    // The lowered RayQuery pipeline currently bound, if any. Not owned:
    // the application holds the reference, and it must outlive its own
    // Dispatch calls for any pipeline state, ours included.
    Dxr11RayQueryPso* m_rqPso = nullptr;
    Dxr11DrawPso* m_drawPso = nullptr;   // a RayQuery pixel shader's pipeline (0.91.0)
    // Whether SetPipelineState1 came after the last SetPipelineState, so a
    // capture restores the one the application bound last.
    bool m_lastBoundStateObject = false;

public:
    // Set the stand-in on a freshly wrapped list, for the case where the
    // application named it as CreateCommandList's initial state and never
    // calls SetPipelineState afterwards.
    static void AdoptRayQueryPso(void* wrappedList, Dxr11RayQueryPso* rq,
                                 ID3D12PipelineState* initial);
    // A list created OPEN records into the allocator it was created with, and
    // a split needs that allocator. Only Reset used to record it, so a list
    // split before its first Reset could not split: 0.39.0 skipped Unreal's
    // indirect dispatches with "no device or allocator".
    static void AdoptAllocator(void* wrappedList, ID3D12CommandAllocator* a);

private:

    ID3D12GraphicsCommandList6* m_real6;
    ID3D12GraphicsCommandList7* m_real7;
    ID3D12GraphicsCommandList8* m_real8;
    ID3D12GraphicsCommandList9* m_real9;
    ID3D12GraphicsCommandList10* m_real10;
    LONG                        m_refs;

    // Split machinery. Empty and untouched for a recording with no indirect ray
    // dispatch, which is every recording in every app tested so far.
    std::vector<Dxr11Segment>                          m_segments;
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator>     m_allocator;   // the app's, from Reset
    std::vector<Dxr11PendingDispatch>                  m_openPendings; // queued, not yet closed
    std::vector<Dxr11DispatchList>                     m_dispatchPool;
    Microsoft::WRL::ComPtr<ID3D12Fence>                m_fence;
    UINT64                                             m_fenceValue = 0;
    Microsoft::WRL::ComPtr<ID3D12Device5>              m_device;
    Dxr11Bindings                                      m_bindings;   // compute
    Dxr11GfxState                                      m_gfx;        // everything else
    // The application's open queries (0.103.0), ended and begun again around
    // the shim's own work in this list.
    std::vector<Dxr11ActiveQuery>                      m_queries;
    void SuspendQueries(ID3D12GraphicsCommandList4* cl);
    void ResumeQueries(ID3D12GraphicsCommandList4* cl);
};
