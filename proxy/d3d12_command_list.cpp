// Phase 4 (S1) - ID3D12GraphicsCommandList4 wrapper implementation.
// See d3d12_command_list.h for why the list is wrapped and the queue is hooked.
//
// Everything here is a straight forward for now. The two methods that will grow
// behaviour are ExecuteIndirect and ExecuteBundle, and ExecuteBundle already has
// to unwrap, which is a preview of the work the queue hook does.

#include "d3d12_command_list.h"
#include "geom_index_so.h"
#include "rg_query.h"

#include <set>
#include <functional>
#include "shim_scene.h"
#include "trace_args.h"
#include "proxy_log.h"
#include "command_signature.h"
#include "rq_pipeline.h"
#include "as_decode.h"
#include "as_tracker.h"
#include "res_tracker.h"
#include "group_count.h"
#include "dispatch_stats.h"
#include "gpu_hold.h"

#include <windows.h>
#include <cstring>
#include <string>
#include <cstdint>

#define FWD(call) m_real->call

// {A6B41C7E-2E5D-4C3B-9F80-1D4E6A0F2B91}
const GUID IID_Dxr11CommandList =
    { 0xa6b41c7e, 0x2e5d, 0x4c3b, { 0x9f, 0x80, 0x1d, 0x4e, 0x6a, 0x0f, 0x2b, 0x91 } };

void Dxr11Bindings::Retain() {
    if (rootSig) rootSig->AddRef();
    if (stateObject) stateObject->AddRef();
    for (auto* h : heaps) if (h) h->AddRef();
}
void Dxr11Bindings::ReleaseAll() {
    if (rootSig) { rootSig->Release(); rootSig = nullptr; }
    if (stateObject) { stateObject->Release(); stateObject = nullptr; }
    for (auto* h : heaps) if (h) h->Release();
    heaps.clear();
}
void Dxr11Bindings::Replay(ID3D12GraphicsCommandList4* cl) const {
    // Order matters. Descriptor heaps must be bound before any table that
    // indexes into them, and SetComputeRootSignature CLEARS the root parameters,
    // so it has to come before they are restored.
    if (!heaps.empty()) cl->SetDescriptorHeaps((UINT)heaps.size(), heaps.data());
    if (rootSig) cl->SetComputeRootSignature(rootSig);
    for (UINT i = 0; i < kMaxRootParams; ++i) {
        const Dxr11RootParam& r = roots[i];
        switch (r.kind) {
        case Dxr11RootParam::Table:     cl->SetComputeRootDescriptorTable(i, r.table); break;
        case Dxr11RootParam::CBV:       cl->SetComputeRootConstantBufferView(i, r.address); break;
        case Dxr11RootParam::SRV:       cl->SetComputeRootShaderResourceView(i, r.address); break;
        case Dxr11RootParam::UAV:       cl->SetComputeRootUnorderedAccessView(i, r.address); break;
        case Dxr11RootParam::Constants:
            if (!r.constants.empty())
                cl->SetComputeRoot32BitConstants(i, (UINT)r.constants.size(), r.constants.data(), 0);
            break;
        default: break;
        }
    }
    if (stateObject) cl->SetPipelineState1(stateObject);
}

void Dxr11GfxState::Retain() {
    if (pso) pso->AddRef();
    if (rootSig) rootSig->AddRef();
}
void Dxr11GfxState::ReleaseAll() {
    if (pso) { pso->Release(); pso = nullptr; }
    if (rootSig) { rootSig->Release(); rootSig = nullptr; }
}
void Dxr11GfxState::Replay(ID3D12GraphicsCommandList4* cl) const {
    // Same ordering rule as the compute side: the root signature clears the root
    // parameters, so it goes first. Everything is guarded by a flag recording
    // whether the application ever set it, because replaying a value it never
    // set would be an invention rather than a restoration.
    if (pso) cl->SetPipelineState(pso);
    if (rootSig) {
        cl->SetGraphicsRootSignature(rootSig);
        for (UINT i = 0; i < kMaxRootParams; ++i) {
            const Dxr11RootParam& r = roots[i];
            switch (r.kind) {
            case Dxr11RootParam::Table: cl->SetGraphicsRootDescriptorTable(i, r.table); break;
            case Dxr11RootParam::CBV:   cl->SetGraphicsRootConstantBufferView(i, r.address); break;
            case Dxr11RootParam::SRV:   cl->SetGraphicsRootShaderResourceView(i, r.address); break;
            case Dxr11RootParam::UAV:   cl->SetGraphicsRootUnorderedAccessView(i, r.address); break;
            case Dxr11RootParam::Constants:
                if (!r.constants.empty())
                    cl->SetGraphicsRoot32BitConstants(i, (UINT)r.constants.size(), r.constants.data(), 0);
                break;
            default: break;
            }
        }
    }
    if (hasTopology) cl->IASetPrimitiveTopology(topology);
    if (!viewports.empty()) cl->RSSetViewports((UINT)viewports.size(), viewports.data());
    if (!scissors.empty()) cl->RSSetScissorRects((UINT)scissors.size(), scissors.data());
    if (hasBlendFactor) cl->OMSetBlendFactor(blendFactor);
    if (hasStencilRef) cl->OMSetStencilRef(stencilRef);
    if (hasRTs) {
        cl->OMSetRenderTargets(numRTs, numRTs ? rtHandles : nullptr, rtsSingleHandle,
                               hasDSV ? &dsvHandle : nullptr);
    }
    if (hasIB) cl->IASetIndexBuffer(&ib);
    for (UINT i = 0; i < kMaxVBs; ++i)
        if (vbMask & (1ul << i)) cl->IASetVertexBuffers(i, 1, &vbs[i]);
    if (hasSO) cl->SOSetTargets(0, D3D12_SO_BUFFER_SLOT_COUNT, so);
    if (hasDepthBounds || hasViewInstanceMask) {
        ID3D12GraphicsCommandList1* cl1 = nullptr;
        if (SUCCEEDED(cl->QueryInterface(__uuidof(ID3D12GraphicsCommandList1), (void**)&cl1)) && cl1) {
            if (hasDepthBounds) cl1->OMSetDepthBounds(depthMin, depthMax);
            if (hasViewInstanceMask) cl1->SetViewInstanceMask(viewInstanceMask);
            cl1->Release();
        }
    }
}

Dxr11CommandList* Dxr11CommandList::From(ID3D12CommandList* maybe) {
    if (!maybe) return nullptr;
    Dxr11CommandList* self = nullptr;
    if (FAILED(maybe->QueryInterface(IID_Dxr11CommandList, (void**)&self)) || !self)
        return nullptr;
    self->Release();
    return self;
}

Dxr11CommandList::Dxr11CommandList(ID3D12GraphicsCommandList4* real)
    : m_real(real), m_real5(nullptr), m_real6(nullptr),
      m_real7(nullptr), m_real8(nullptr), m_real9(nullptr), m_real10(nullptr), m_refs(1) {
    if (m_real) {
        m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList5), (void**)&m_real5);
        m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList6), (void**)&m_real6);
        m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList7), (void**)&m_real7);
        m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList8), (void**)&m_real8);
        m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList9), (void**)&m_real9);
        m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList10), (void**)&m_real10);
    }
}

Dxr11CommandList::~Dxr11CommandList() {
    astrack::DropUnsubmitted(this);
    asdecode::DropUnsubmitted(this);
    shimscene::DropOwner(this);
    gpuhold::Detach(this);
    m_bindings.ReleaseAll();
    m_gfx.ReleaseAll();
    if (m_real10) m_real10->Release();
    if (m_real9) m_real9->Release();
    if (m_real8) m_real8->Release();
    if (m_real7) m_real7->Release();
    if (m_real6) m_real6->Release();
    if (m_real5) m_real5->Release();
    if (m_real)  m_real->Release();
}

ID3D12CommandList* Dxr11CommandList::Unwrap(ID3D12CommandList* maybeWrapped) {
    if (!maybeWrapped) return nullptr;
    Dxr11CommandList* self = nullptr;
    if (FAILED(maybeWrapped->QueryInterface(IID_Dxr11CommandList, (void**)&self)) || !self)
        return nullptr;
    ID3D12CommandList* real = self->Real();
    self->Release();
    return real;
}

HRESULT STDMETHODCALLTYPE Dxr11CommandList::QueryInterface(REFIID riid, void** ppvObject) {
    if (!ppvObject) return E_POINTER;

    // Private hand-shake so the queue hook can recognise one of ours.
    if (riid == IID_Dxr11CommandList) {
        AddRef();
        *ppvObject = this;
        return S_OK;
    }
    if (riid == __uuidof(IUnknown)                   || riid == __uuidof(ID3D12Object) ||
        riid == __uuidof(ID3D12DeviceChild)          || riid == __uuidof(ID3D12CommandList) ||
        riid == __uuidof(ID3D12GraphicsCommandList)  || riid == __uuidof(ID3D12GraphicsCommandList1) ||
        riid == __uuidof(ID3D12GraphicsCommandList2) || riid == __uuidof(ID3D12GraphicsCommandList3) ||
        riid == __uuidof(ID3D12GraphicsCommandList4) ||
        (riid == __uuidof(ID3D12GraphicsCommandList5) && m_real5) ||
        (riid == __uuidof(ID3D12GraphicsCommandList6) && m_real6) ||
        (riid == __uuidof(ID3D12GraphicsCommandList7) && m_real7) ||
        (riid == __uuidof(ID3D12GraphicsCommandList8) && m_real8) ||
        (riid == __uuidof(ID3D12GraphicsCommandList9) && m_real9) ||
        (riid == __uuidof(ID3D12GraphicsCommandList10) && m_real10)) {
        AddRef();
        *ppvObject = static_cast<ID3D12GraphicsCommandList10*>(this);
        return S_OK;
    }
    if (riid == __uuidof(ID3D12GraphicsCommandList5) ||
        riid == __uuidof(ID3D12GraphicsCommandList6) ||
        riid == __uuidof(ID3D12GraphicsCommandList7) ||
        riid == __uuidof(ID3D12GraphicsCommandList8) ||
        riid == __uuidof(ID3D12GraphicsCommandList9) ||
        riid == __uuidof(ID3D12GraphicsCommandList10))
        return E_NOINTERFACE;

    // Anything above GraphicsCommandList6 goes out unwrapped and bypasses our
    // ExecuteIndirect. Log it: this is the same hole the device wrapper has for
    // Device8 and above, and the log is how we find out an app needs it.
    HRESULT hr = m_real->QueryInterface(riid, ppvObject);
    if (SUCCEEDED(hr))
        ProxyLog("[dxr-tier-11-proxy-log] command list QI PASSED THROUGH UNWRAPPED: %s\n",
                 ProxyIidName(riid));
    return hr;
}

ULONG STDMETHODCALLTYPE Dxr11CommandList::AddRef() { return (ULONG)InterlockedIncrement(&m_refs); }
ULONG STDMETHODCALLTYPE Dxr11CommandList::Release() {
    LONG n = InterlockedDecrement(&m_refs);
    if (n == 0) delete this;
    return (ULONG)n;
}

HRESULT STDMETHODCALLTYPE Dxr11CommandList::GetPrivateData(REFGUID guid, UINT* s, void* d) { return FWD(GetPrivateData(guid, s, d)); }
HRESULT STDMETHODCALLTYPE Dxr11CommandList::SetPrivateData(REFGUID guid, UINT s, const void* d) { return FWD(SetPrivateData(guid, s, d)); }
HRESULT STDMETHODCALLTYPE Dxr11CommandList::SetPrivateDataInterface(REFGUID guid, const IUnknown* d) { return FWD(SetPrivateDataInterface(guid, d)); }
HRESULT STDMETHODCALLTYPE Dxr11CommandList::SetName(LPCWSTR n) { return FWD(SetName(n)); }
HRESULT STDMETHODCALLTYPE Dxr11CommandList::GetDevice(REFIID riid, void** ppv) { return FWD(GetDevice(riid, ppv)); }
D3D12_COMMAND_LIST_TYPE STDMETHODCALLTYPE Dxr11CommandList::GetType() { return FWD(GetType()); }

HRESULT STDMETHODCALLTYPE Dxr11CommandList::Close() {
    // A dispatch queued right at the end still needs its own segment.
    FlushQueuedSplit();
    return FWD(Close());
}
// Reset starts a fresh recording, so any segments from the previous one are
// stale. It also clears all binding state, which is exactly why a split has to
// replay it.
HRESULT STDMETHODCALLTYPE Dxr11CommandList::Reset(ID3D12CommandAllocator* a, ID3D12PipelineState* p) {
    // A copy recorded before this Reset and never submitted will never run,
    // and nothing recorded before it can run again.
    astrack::DropUnsubmitted(this);
    asdecode::DropUnsubmitted(this);
    shimscene::DropOwner(this);
    gpuhold::Detach(this);
    m_segments.clear();
    m_openPendings.clear();
    m_queries.clear();
    m_bindings.ReleaseAll();
    m_gfx.ReleaseAll();
    m_gfx = Dxr11GfxState{};
    for (UINT i = 0; i < Dxr11Bindings::kMaxRootParams; ++i)
        m_bindings.roots[i] = Dxr11RootParam{};
    m_allocator = a;
    // Reset takes an INITIAL PIPELINE STATE, and our stand-in is not a real
    // pipeline state. SetPipelineState has always trapped it; this did not,
    // and neither did ClearState or CreateCommandList, so the driver was being
    // handed an object that is not a D3D12 object at all.
    //
    // Unreal resets command lists with a PSO as a matter of course, which is
    // the ordinary way to reuse one, so this was reached on a real engine
    // immediately and never on anything in this project's own tests.
    // The carrier is a real pipeline state, so it is forwarded like any
    // other. All this does now is remember which lowered query it carries.
    m_rqPso = Dxr11RayQueryPso::From(p);
    m_drawPso = Dxr11DrawPso::From(p);
    // m_gfx was just cleared. The initial state IS the bound pipeline state,
    // and it has to be restorable after a split or a group count capture.
    if (p) { m_gfx.pso = p; p->AddRef(); }
    m_lastBoundStateObject = false;
    return FWD(Reset(a, p));
}
void STDMETHODCALLTYPE Dxr11CommandList::ClearState(ID3D12PipelineState* p) {
    WorkBarrier();
    m_rqPso = Dxr11RayQueryPso::From(p);
    m_drawPso = Dxr11DrawPso::From(p);
    if (m_gfx.pso) m_gfx.pso->Release();
    m_gfx.pso = p; if (p) p->AddRef();
    m_lastBoundStateObject = false;
    FWD(ClearState(p));
}
void STDMETHODCALLTYPE Dxr11CommandList::DrawInstanced(UINT a, UINT b, UINT c, UINT d) {
    WorkBarrier();
    if (m_drawPso) { DrawSplit(false, a, b, c, 0, d); return; }
    FWD(DrawInstanced(a, b, c, d));
}
void STDMETHODCALLTYPE Dxr11CommandList::DrawIndexedInstanced(UINT a, UINT b, UINT c, INT d, UINT e) {
    WorkBarrier();
    if (m_drawPso) { DrawSplit(true, a, b, c, d, e); return; }
    FWD(DrawIndexedInstanced(a, b, c, d, e));
}
// DXR_TIER11_RQOWN=1 draws every lowered RayQuery dispatch whose scene is
// resolved in the shim's own record layout, not only the ones its
// application's layout cannot serve: the check that the own layout draws
// every case the ordinary table does (0.61.0).
static bool RayQueryOwnForced() {
    static const bool f = GetEnvironmentVariableA("DXR_TIER11_RQOWN", nullptr, 0) != 0;
    return f;
}

// Records per query (0.77.0): drawn only in the shim's own layout, so its
// reason there, and its refusal when the scene is not resolved.
static const char kPerQueryWhy[] =
    "its queries have records of their own (several queries, one needing an intersection "
    "shader), which only the shim's own record layout has";
static const char kPerQueryUnresolved[] =
    "its scene is not resolved, and its queries have records of their own, which only the "
    "shim's own record layout has";

// A lowered RayQuery dispatch in the shim's own record layout (0.61.0), for
// a scene whose layout the ordinary table cannot serve (`layout`, the
// refusal counter TableWouldBeWrong handed back, `conflict` its reason), or
// forced (`layout` -1). False when it could not be drawn so: a refusal is
// then counted and logged here, a forced one falls back to the caller.
static bool RayQueryOwn(Dxr11RayQueryPso* rq, ID3D12GraphicsCommandList4* cl, UINT x, UINT y, UINT z,
                        const gidx::SceneSel& sel,
                        const std::vector<std::pair<D3D12_GPU_VIRTUAL_ADDRESS, UINT64>>* builds,
                        const void* owner, const std::function<void()>& restore,
                        const std::vector<ID3D12DescriptorHeap*>& heaps, int layout,
                        const std::string& conflict) {
    Microsoft::WRL::ComPtr<ID3D12Device5> dev;
    cl->GetDevice(IID_PPV_ARGS(&dev));
    std::string ow;
    if (dev && rq->DispatchOwn(cl, dev.Get(), x, y, z, sel, builds, owner, restore, heaps, &ow)) {
        static LONG once = 0;
        if (layout >= 0 && InterlockedCompareExchange(&once, 1, 0) == 0)
            ProxyLog("[dxr-tier-11-proxy-log] lowered RayQuery dispatch drawn in the shim's own "
                     "record layout, where the application's could not serve it: %s\n",
                     conflict.c_str());
        return true;
    }
    if (layout >= 0) {
        dstats::Add(static_cast<dstats::Counter>(layout));
        static LONG n = 0;
        if (InterlockedIncrement(&n) <= 8)
            ProxyLog("[dxr-tier-11-proxy-log] lowered RayQuery dispatch REFUSED: %s, and the "
                     "shim's own record layout could not draw it either: %s. Nothing is drawn "
                     "for it.\n", conflict.c_str(), ow.c_str());
    } else {
        static LONG n = 0;
        if (InterlockedIncrement(&n) <= 4)
            ProxyLog("[dxr-tier-11-proxy-log] DXR_TIER11_RQOWN: the shim's own record layout "
                     "could not draw a lowered RayQuery dispatch (%s); drawn in the ordinary "
                     "one\n", ow.c_str());
    }
    return false;
}

void STDMETHODCALLTYPE Dxr11CommandList::Dispatch(UINT x, UINT y, UINT z) {
    WorkBarrier();
    // If the bound pipeline is a lowered RayQuery shader, the application's
    // Dispatch becomes DispatchRays. Its root bindings need no translation:
    // DXR's global root signature IS the compute root signature.
    if (m_rqPso) {
        if (m_rqPso->Split()) DispatchSplit(x, y, z);
        else DispatchLowered(x, y, z);
        return;
    }
    FWD(Dispatch(x, y, z));
}

// A RayQuery compute shader split at its query (0.84.0, plan step 5): the
// group counts into the scratch buffer's header, then A, then the query part
// as any lowered dispatch (drawn now, or at submit when its scene is not read
// yet, in which case B goes into the segment after it), then B. All three on
// the application's root signature with the scratch buffer appended, its
// arguments replayed; given back after.
namespace {

// DXR_TIER11_SPLITPOISON, for the suite's sensitivity check: 1 tells part B
// one group fewer a row (it reads other threads' values, every slot still in
// the buffer), 2 skips part A.
// Rounds of a split in a loop before it is cut off, named (0.88.0).
const UINT kSplitRounds = 65536;

int SplitPoison() {
    static const int poison = [] {
        char v[8] = {};
        return GetEnvironmentVariableA("DXR_TIER11_SPLITPOISON", v, sizeof(v)) ? std::atoi(v) : 0;
    }();
    return poison;
}

void SplitTransition(ID3D12GraphicsCommandList4* cl, ID3D12Resource* r, D3D12_RESOURCE_STATES from,
                     D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER br{};
    br.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    br.Transition.pResource = r;
    br.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    br.Transition.StateBefore = from;
    br.Transition.StateAfter = to;
    cl->ResourceBarrier(1, &br);
}

// Every UAV: the parts pass values through the scratch buffer, and a thread
// reads in B what it wrote to the application's in A.
void SplitUavBarrier(ID3D12GraphicsCommandList4* cl) {
    D3D12_RESOURCE_BARRIER br{};
    br.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    cl->ResourceBarrier(1, &br);
}

// `n` (up to 9) dwords from dword `at` of the scratch buffer.
void SplitHeaderAt(ID3D12GraphicsCommandList4* cl, ID3D12Resource* scratch, UINT at, UINT n, const UINT* v) {
    SplitTransition(cl, scratch, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_WRITEBUFFERIMMEDIATE_PARAMETER hdr[9];
    for (UINT i = 0; i < n && i < 9; ++i) {
        hdr[i].Dest = scratch->GetGPUVirtualAddress() + 4ull * (at + i);
        hdr[i].Value = v[i];
    }
    cl->WriteBufferImmediate(n < 9 ? n : 9, hdr, nullptr);
    SplitTransition(cl, scratch, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

void SplitHeader(ID3D12GraphicsCommandList4* cl, ID3D12Resource* scratch, UINT n, const UINT* v) {
    SplitHeaderAt(cl, scratch, 0, n, v);
}

// `v` at byte `at` of the scratch buffer (0.113.0: the tables of a mesh
// shader behind an amplification shader), copied into the list as recorded.
void SplitWords(ID3D12GraphicsCommandList4* cl, ID3D12Resource* scratch, UINT64 at, const std::vector<UINT>& v) {
    SplitTransition(cl, scratch, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST);
    std::vector<D3D12_WRITEBUFFERIMMEDIATE_PARAMETER> p;
    const size_t kChunk = 4096;
    for (size_t i = 0; i < v.size(); i += kChunk) {
        const size_t n = (std::min)(kChunk, v.size() - i);
        p.resize(n);
        for (size_t k = 0; k < n; ++k) {
            p[k].Dest = scratch->GetGPUVirtualAddress() + at + 4ull * (i + k);
            p[k].Value = v[i + k];
        }
        cl->WriteBufferImmediate((UINT)n, p.data(), nullptr);
    }
    SplitTransition(cl, scratch, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

}  // namespace

// The scratch buffer for a split dispatch of x*y*z groups, used by `owner`,
// and `app` extended with it; null (logged and counted) when the split
// cannot run.
static ID3D12Resource* SplitScratch(ID3D12Device* dev, Dxr11RayQueryPso::SplitParts& sp,
                                    const Dxr11Bindings& app, UINT x, UINT y, UINT z, const void* owner,
                                    Dxr11Bindings* ext, UINT64 extra = 0) {
    const UINT64 bytes = 32 + (UINT64)x * y * z * ((UINT64)sp.NT * sp.K + sp.G) * 4 + extra;   // a 32-byte header
    ID3D12Resource* scratch = nullptr;
    const char* refuse = nullptr;
    if (bytes > 0xFFFFFFF0ull)
        refuse = "its scratch buffer would pass 4 GB, past what a 32-bit offset reaches";
    else if (sp.param >= Dxr11Bindings::kMaxRootParams)
        refuse = "its root signature has too many parameters";
    else if (!(scratch = sp.Scratch(dev, bytes, owner)))
        refuse = "its scratch buffer could not be created";
    if (refuse) {
        dstats::Add(dstats::kRefusedSplit);
        static LONG once = 0;
        if (InterlockedCompareExchange(&once, 1, 0) == 0)
            ProxyLog("[dxr-tier-11-proxy-log] split RayQuery dispatch REFUSED: %s. Nothing is drawn "
                     "for it.\n", refuse);
        return nullptr;
    }
    *ext = app;
    ext->rootSig = sp.rs;
    Dxr11RootParam u;
    u.kind = Dxr11RootParam::UAV;
    u.address = scratch->GetGPUVirtualAddress();
    ext->roots[sp.param] = u;
    return scratch;
}

// Before the query part: the group counts, the round and a cleared "again"
// flag into the header (0.88.0: rounds of a query in a loop), the extended
// bindings, part A.
static void SplitBefore(ID3D12GraphicsCommandList4* cl, Dxr11RayQueryPso::SplitParts& sp,
                        ID3D12Resource* scratch, const Dxr11Bindings& ext, UINT x, UINT y, UINT z,
                        UINT round, int skipPoison = 2) {
    const UINT counts[5] = { x, y, z, round, 0 };
    SplitHeader(cl, scratch, 5, counts);
    ext.Replay(cl);
    cl->SetPipelineState(sp.a);
    if (SplitPoison() != skipPoison) cl->Dispatch(x, y, z);
    SplitUavBarrier(cl);
}

// After it: part B, on the extended bindings again.
static void SplitAfter(ID3D12GraphicsCommandList4* cl, Dxr11RayQueryPso::SplitParts& sp,
                       ID3D12Resource* scratch, const Dxr11Bindings& ext, UINT x, UINT y, UINT z,
                       const void* owner) {
    SplitUavBarrier(cl);
    if (SplitPoison() == 1 && x > 1) {
        const UINT fewer = x - 1;
        SplitHeader(cl, scratch, 1, &fewer);
    }
    ext.Replay(cl);
    cl->SetPipelineState(sp.b);
    cl->Dispatch(x, y, z);
    SplitUavBarrier(cl);
    gpuhold::Use(scratch, owner);
    dstats::Add(dstats::kSplit);
}

void Dxr11CommandList::DispatchSplit(UINT x, UINT y, UINT z) {
    const std::shared_ptr<Dxr11RayQueryPso::SplitParts> sp = m_rqPso->Split();
    if (!x || !y || !z) return;
    // The query in a loop (0.88.0): rounds of A, Q and B until no thread goes
    // round, which only the GPU knows, so all of it runs at submit.
    if (sp->loops) {
        if (!QueueSplitLoop(x, y, z)) {
            dstats::Add(dstats::kRefusedSplit);
            static LONG once = 0;
            if (InterlockedCompareExchange(&once, 1, 0) == 0)
                ProxyLog("[dxr-tier-11-proxy-log] split RayQuery dispatch in a loop REFUSED: it could not be "
                         "queued to submit (its scene never seen being built). Nothing is drawn for it.\n");
        }
        return;
    }
    Dxr11Bindings ext;
    ID3D12Resource* scratch = SplitScratch(RealDevice(), *sp, m_bindings, x, y, z, this, &ext);
    if (!scratch) return;
    // The extended bindings stand in for the application's while the parts
    // record, so anything that replays the compute bindings (a capture's
    // restore, the segment after a deferred query, the deferred query
    // itself at submit) replays these.
    const Dxr11Bindings app = m_bindings;
    m_bindings = ext;
    SplitBefore(m_real, *sp, scratch, ext, x, y, z, 0);
    DispatchLowered(x, y, z);
    WorkBarrier();   // a query deferred to submit: B in the segment after it
    SplitAfter(m_real, *sp, scratch, ext, x, y, z, this);
    m_bindings = app;
    RestoreComputeAfterCapture();
}

// A RayQuery mesh shader (0.104.0): its split recorded where the application
// recorded its DispatchMesh. A, a compute dispatch over the same groups, and
// the query part run on the application's graphics bindings as compute ones,
// outside its open queries; then the application's DispatchMesh with part B,
// inside them. DXR_TIER11_SPLITPOISON=2, for the suite: no A; =28: no query
// part.
// The mesh pipeline's part on the application's graphics arguments, the
// extended signature and the scratch buffer bound (0.104.0; 0.106.0 part F).
static void BindMeshPart(ID3D12GraphicsCommandList4* cl, const Dxr11GfxState& g, Dxr11DrawPso* dp,
                         ID3D12Resource* scratch) {
    cl->SetGraphicsRootSignature(dp->rs);
    for (UINT i = 0; i < Dxr11GfxState::kMaxRootParams; ++i) {
        const Dxr11RootParam& r = g.roots[i];
        switch (r.kind) {
        case Dxr11RootParam::Table: cl->SetGraphicsRootDescriptorTable(i, r.table); break;
        case Dxr11RootParam::CBV:   cl->SetGraphicsRootConstantBufferView(i, r.address); break;
        case Dxr11RootParam::SRV:   cl->SetGraphicsRootShaderResourceView(i, r.address); break;
        case Dxr11RootParam::UAV:   cl->SetGraphicsRootUnorderedAccessView(i, r.address); break;
        case Dxr11RootParam::Constants:
            if (!r.constants.empty())
                cl->SetGraphicsRoot32BitConstants(i, (UINT)r.constants.size(), r.constants.data(), 0);
            break;
        default: break;
        }
    }
    cl->SetGraphicsRootUnorderedAccessView(dp->param, scratch->GetGPUVirtualAddress());
    cl->SetPipelineState(dp->pass2);
}

void Dxr11CommandList::DispatchMeshSplit(UINT x, UINT y, UINT z) {
    Dxr11DrawPso* dp = m_drawPso;
    ID3D12Device5* dev = RealDevice();
    if (!x || !y || !z || !m_real6) return;
    if (dp->asFed) return QueueMeshAsFed(x, y, z);
    if (dp->loops) return QueueMeshLoop(x, y, z);
    const UINT64 bytes = 32 + (UINT64)x * y * z * ((UINT64)dp->NT * dp->K + dp->G) * 4;
    ID3D12Resource* scratch = (dev && bytes <= 0xFFFFFFF0ull) ? dp->Scratch(dev, bytes, this) : nullptr;
    if (!scratch) {
        dstats::Add(dstats::kRefusedSplit);
        static LONG once = 0;
        if (InterlockedCompareExchange(&once, 1, 0) == 0)
            ProxyLog("[dxr-tier-11-proxy-log] split RayQuery mesh dispatch REFUSED: its scratch buffer could not "
                     "be created (%llu bytes). Nothing is drawn for it.\n", (unsigned long long)bytes);
        return;
    }
    // The graphics bindings as compute ones, on the extended signature.
    Dxr11Bindings ext;
    ext.rootSig = dp->rs;
    ext.heaps = m_bindings.heaps;
    for (UINT i = 0; i < Dxr11Bindings::kMaxRootParams && i < Dxr11GfxState::kMaxRootParams; ++i)
        ext.roots[i] = m_gfx.roots[i];
    Dxr11RootParam u;
    u.kind = Dxr11RootParam::UAV;
    u.address = scratch->GetGPUVirtualAddress();
    ext.roots[dp->param] = u;
    SuspendQueries(m_real);
    const Dxr11Bindings app = m_bindings;
    Dxr11RayQueryPso* const appRq = m_rqPso;
    m_bindings = ext;
    const UINT counts[5] = { x, y, z, 0, 0 };
    SplitHeader(m_real, scratch, 5, counts);
    ext.Replay(m_real);
    m_real->SetPipelineState(dp->pass1);
    if (SplitPoison() != 2) m_real->Dispatch(x, y, z);
    SplitUavBarrier(m_real);
    m_rqPso = dp->q;
    if (SplitPoison() != 28) DispatchLowered(x, y, z);
    m_rqPso = appRq;
    m_bindings = app;
    RestoreComputeAfterCapture();
    ResumeQueries(m_real);
    WorkBarrier();   // a query part deferred to submit: B in the segment after it
    SplitUavBarrier(m_real);
    BindMeshPart(m_real, m_gfx, dp, scratch);
    m_real6->DispatchMesh(x, y, z);
    SplitUavBarrier(m_real);
    gpuhold::Use(scratch, this);
    dstats::Add(dstats::kSplit);
    // The application's graphics state back: its signature, arguments and
    // pipeline (the carrier).
    m_gfx.Replay(m_real);
}

// A RayQuery mesh shader with its query in a loop (0.106.0): rounds of A, Q and
// B until no thread goes round, which only the GPU knows, so all of it runs
// at submit, as a compute split in a loop does; then part F, the
// application's DispatchMesh with F, counted in the queries open now.
// A command of an indirect DispatchMesh (0.107.0), with a loop or without:
// the same at submit, its groups read back first (`readback`, command `cmd`;
// `counted`: skipped past what a count buffer let run), and without a loop A,
// the query, then the mesh pipeline with B.
// A RayQuery mesh shader behind an amplification shader (0.113.0,
// proxy/rewriter/asfed.inc). Which mesh groups the amplification shader
// launches, and with what payload, only it knows: so it runs now, ONCE, with
// all its effects, as the compute shader it is, each group's DispatchMesh
// written to a capture buffer (its mesh grid and payload), read back. At
// submit the shim numbers every mesh group and writes the tables A and the
// query part read; then the application's DispatchMesh with the shim's
// amplification shader replaying the capture, and part B.
void Dxr11CommandList::QueueMeshAsFed(UINT x, UINT y, UINT z) {
    // Beside a RayQuery pixel shader (0.117.0): the pixel stage is bound, the
    // mesh stage under it.
    Dxr11DrawPso* dp = (m_drawPso->vsStage && m_drawPso->vsStage->mesh) ? m_drawPso->vsStage : m_drawPso;
    ID3D12Device5* dev = RealDevice();
    auto refuse = [](const char* why) {
        dstats::Add(dstats::kRefusedSplit);
        static LONG once = 0;
        if (InterlockedCompareExchange(&once, 1, 0) == 0)
            ProxyLog("[dxr-tier-11-proxy-log] split RayQuery mesh dispatch behind an amplification shader REFUSED: "
                     "%s. Nothing is drawn for it.\n", why);
    };
    const UINT64 groupsA = (UINT64)x * y * z;
    const UINT64 bytes = 16 + groupsA * (16 + (UINT64)dp->payBytes);
    if (!dev || !m_allocator) return refuse("no device or allocator (was Reset called?)");
    if (bytes > 0xFFFFFFF0ull) return refuse("its capture would pass 4 GB");
    ID3D12Resource* cap = dp->Scratch(dev, bytes, this);
    Microsoft::WRL::ComPtr<ID3D12Resource> readback;
    {
        D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = bytes; rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
        rd.Format = DXGI_FORMAT_UNKNOWN; rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST,
                                                nullptr, IID_PPV_ARGS(&readback))))
            readback.Reset();
    }
    if (!cap || !readback) return refuse("its capture buffer could not be created");
    // A RayQuery amplification shader in front (0.118.0; its query in a loop,
    // 0.119.0): its A and query part (in rounds if in a loop) and the capture
    // at submit, as a pending of their own before the mesh stage's, which
    // reads the capture. (0.118.0 ran A, the query and the capture here, at
    // record time: drawn wrong 1 to 3 runs in 40 when the list was executed a
    // second time, cause not established; gone in 0.120.0.)
    if (dp->asStage) {
        if (!dp->asStage->meshSplit) return refuse("its amplification stage has no split");
        QueueMeshLoop(x, y, z, nullptr, 0, false, nullptr, false, false, cap, readback.Get(), bytes);
        QueueMeshLoop(x, y, z, readback.Get(), 0, false, nullptr, true);
        static LONG onceLoop = 0;
        if (InterlockedCompareExchange(&onceLoop, 1, 0) == 0)
            ProxyLog("[dxr-tier-11-proxy-log] RayQuery mesh shader behind a RayQuery amplification shader: its "
                     "%ux%ux%u groups split at submit%s, captured, then the mesh groups\n", x, y, z,
                     dp->asStage->loops ? " in rounds" : "");
        return;
    }
    // The graphics bindings as compute ones, on the extended signature.
    Dxr11Bindings ext;
    ext.rootSig = dp->rs;
    ext.heaps = m_bindings.heaps;
    for (UINT i = 0; i < Dxr11Bindings::kMaxRootParams && i < Dxr11GfxState::kMaxRootParams; ++i)
        ext.roots[i] = m_gfx.roots[i];
    Dxr11RootParam u;
    u.kind = Dxr11RootParam::UAV;
    u.address = cap->GetGPUVirtualAddress();
    ext.roots[dp->param] = u;
    SuspendQueries(m_real);
    const Dxr11Bindings app = m_bindings;
    m_bindings = ext;
    const UINT hdr[4] = { x, y, z, 0 };
    SplitHeader(m_real, cap, 4, hdr);
    ext.Replay(m_real);
    m_real->SetPipelineState(dp->asCapture);
    m_real->Dispatch(x, y, z);
    SplitUavBarrier(m_real);
    SplitTransition(m_real, cap, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    m_real->CopyBufferRegion(readback.Get(), 0, cap, 0, bytes);
    SplitTransition(m_real, cap, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    gpuhold::Use(cap, this);
    m_bindings = app;
    RestoreComputeAfterCapture();
    ResumeQueries(m_real);
    m_gfx.Replay(m_real);
    QueueMeshLoop(x, y, z, readback.Get(), 0, false, nullptr, true);
    static LONG once = 0;
    if (InterlockedCompareExchange(&once, 1, 0) == 0)
        ProxyLog("[dxr-tier-11-proxy-log] RayQuery mesh shader behind an amplification shader: its %ux%ux%u "
                 "groups captured, the mesh groups split at submit\n", x, y, z);
}

void Dxr11CommandList::QueueMeshLoop(UINT x, UINT y, UINT z, ID3D12Resource* readback, UINT cmd, bool counted,
                                     ID3D12Resource* counts, bool asFed, bool asFedIndirect,
                                     ID3D12Resource* capBuf, ID3D12Resource* capReadback, UINT64 capBytes,
                                     bool asStage) {
    // A RayQuery mesh shader beside a RayQuery pixel shader (0.109.0): the
    // pipeline bound is the pixel stage, the mesh stage under it. The mesh
    // stage's last list then draws the pixel stage's pass 0 instead of B (or
    // F), over the mesh stage's scratch buffer; the pixel stage's passes
    // follow it, as after a vertex stage (0.101.0).
    // A looping RayQuery amplification stage (0.119.0, `capBuf`): its own
    // split, part F the capture into capBuf, read back into capReadback. An
    // indirect command's (0.120.0, `asStage`): its capture made at submit.
    const bool stage = capBuf || asStage;
    Dxr11DrawPso* const pixelStage =
        (!stage && m_drawPso->vsStage && m_drawPso->vsStage->mesh) ? m_drawPso : nullptr;
    // Beside a RayQuery pixel shader (0.121.0) the amplification stage is the
    // mesh stage's, under the pixel stage bound.
    Dxr11DrawPso* const meshPso =
        (m_drawPso->vsStage && m_drawPso->vsStage->mesh) ? m_drawPso->vsStage : m_drawPso;
    Dxr11DrawPso* dp = stage ? meshPso->asStage : pixelStage ? m_drawPso->vsStage : m_drawPso;
    if (!dp) return;
    ID3D12Device5* dev = RealDevice();
    auto refuse = [](const char* why) {
        dstats::Add(dstats::kRefusedSplit);
        static LONG once = 0;
        if (InterlockedCompareExchange(&once, 1, 0) == 0)
            ProxyLog("[dxr-tier-11-proxy-log] split RayQuery mesh dispatch at submit REFUSED: %s. Nothing is drawn "
                     "for it.\n", why);
    };
    if (!dev || !m_allocator || !dp->meshSplit) return refuse("no device or allocator (was Reset called?)");
    auto fin = std::make_shared<Dxr11DrawPend>();
    fin->gfx = m_gfx;
    fin->gfx.Retain();
    fin->heaps = m_bindings.heaps;
    for (auto* h : fin->heaps) if (h) h->AddRef();
    fin->dp = dp;
    fin->carrier = m_gfx.pso;
    fin->args[0] = x; fin->args[1] = y; fin->args[2] = z;
    fin->capBuf = capBuf;
    fin->readback = capReadback;
    fin->capBytes = capBytes;
    fin->capStage = stage;
    fin->capAtSubmit = stage && !capBuf;
    // The graphics bindings as compute ones, on the extended signature: what
    // the rounds and the query part see.
    Dxr11Bindings qb;
    qb.rootSig = dp->rs;
    qb.heaps = m_bindings.heaps;
    for (UINT i = 0; i < Dxr11Bindings::kMaxRootParams && i < Dxr11GfxState::kMaxRootParams; ++i)
        qb.roots[i] = m_gfx.roots[i];
    Dxr11PendingDispatch pd;
    pd.rq = dp->q;
    pd.rqRef = dp->qCarrier;
    {
        const Dxr11Bindings app = m_bindings;
        m_bindings = qb;
        pd.rqExact = RayQueryScenes(dp->q, &pd.rqScenes);
        if (pd.rqExact) ScenesSel(dp->q->Scenes(), m_bindings, &pd.rqSel);
        m_bindings = app;
    }
    for (auto sc : pd.rqScenes) {
        pd.rqBuilds.push_back(astrack::LatestBuild(sc));
        if (!pd.rqBuilds.back()) return refuse("its scene was never seen being built");
    }
    pd.rqDirect = !readback;
    pd.rqGroups[0] = x; pd.rqGroups[1] = y; pd.rqGroups[2] = z;
    pd.readback = readback;
    pd.counts = counts;   // the capture's UAV, alive until the segment has run
    pd.meshIndirect = readback != nullptr && !asFed;
    pd.meshAsFed = asFed;
    pd.meshAsFedIndirect = asFedIndirect;
    pd.meshCmd = cmd;
    pd.meshCounted = counted;
    pd.meshF = fin;
    pd.bindings = qb;
    pd.bindings.Retain();
    std::shared_ptr<Dxr11DrawPend> pixel;
    Dxr11PendingDispatch pdPixel;
    if (pixelStage) {
        pixel = std::make_shared<Dxr11DrawPend>();
        pixel->mesh = true;
        pixel->args[0] = x; pixel->args[1] = y; pixel->args[2] = z;   // an indirect command's: set at submit
        pixel->afterVs = true;
        if (const char* w = PrepareDraw(pixel, pixelStage, &pdPixel)) return refuse(w);
        fin->then = pixel;
    }
    // The application's queries open now: part F (or the pixel stage's last
    // pass) counted in parts of the shim's own (0.103.0).
    // Not an amplification stage's (0.119.0): it draws nothing, its capture
    // is compute.
    for (auto& q : m_queries) {
        if (stage) break;
        auto part = qsplit::New(dev, m_real, q.type, true, this);
        if (!part) continue;
        q.parts.push_back(part);
        (pixel ? pixel : fin)->queryParts.push_back(part);
    }
    m_openPendings.push_back(pd);
    if (pixel) m_openPendings.push_back(pdPixel);
}

// A draw of a RayQuery pixel shader (0.91.0, plan step 6), Dxr11DrawPso in
// rq_pipeline.h. Pass 0 now, into the segment: part A in its count mode over
// a 64-byte counter, read back. Pass 1, the query and pass 2 at submit, once
// the count says how large the node pool must be. The application's state
// is given back after pass 0, and replayed for the passes at submit.
namespace {

// The application's graphics root arguments on the extended signature, the
// scratch buffer appended; then `pso`.
void BindDrawPass(ID3D12GraphicsCommandList4* cl, const Dxr11GfxState& g, Dxr11DrawPso* dp,
                  ID3D12Resource* scratch, ID3D12PipelineState* pso, ID3D12Resource* vsPool = nullptr) {
    cl->SetGraphicsRootSignature(dp->rs);
    for (UINT i = 0; i < Dxr11GfxState::kMaxRootParams; ++i) {
        const Dxr11RootParam& r = g.roots[i];
        switch (r.kind) {
        case Dxr11RootParam::Table: cl->SetGraphicsRootDescriptorTable(i, r.table); break;
        case Dxr11RootParam::CBV:   cl->SetGraphicsRootConstantBufferView(i, r.address); break;
        case Dxr11RootParam::SRV:   cl->SetGraphicsRootShaderResourceView(i, r.address); break;
        case Dxr11RootParam::UAV:   cl->SetGraphicsRootUnorderedAccessView(i, r.address); break;
        case Dxr11RootParam::Constants:
            if (!r.constants.empty())
                cl->SetGraphicsRoot32BitConstants(i, (UINT)r.constants.size(), r.constants.data(), 0);
            break;
        default: break;
        }
    }
    cl->SetGraphicsRootUnorderedAccessView(dp->param, scratch->GetGPUVirtualAddress());
    cl->SetGraphicsRoot32BitConstant(dp->drawParam, 0, 0);   // command 0 (0.94.0)
    // Over a RayQuery vertex shader's split (0.101.0): its node pool, which
    // the vertex shader's part B reads.
    if (dp->vsStage && vsPool) cl->SetGraphicsRootUnorderedAccessView(dp->vsParam, vsPool->GetGPUVirtualAddress());
    cl->SetPipelineState(pso);
    // Stream output (0.102.0): written by the last pass alone, the draw as the
    // application made it; every pass before it runs with the targets unbound,
    // which writes nothing (measured on WARP and the 1070, both ways of
    // unbinding). DXR_TIER11_SPLITPOISON=19, for the suite: every pass writes
    // them; =20: the last pass does not.
    if (g.hasSO) {
        const bool last = pso == dp->pass2;
        const int poison = SplitPoison();
        const bool write = poison == 19 || (last && poison != 20);
        static const D3D12_STREAM_OUTPUT_BUFFER_VIEW none[D3D12_SO_BUFFER_SLOT_COUNT] = {};
        cl->SOSetTargets(0, D3D12_SO_BUFFER_SLOT_COUNT, write ? g.so : none);
    }
    // A vertex shader's passes before the query (plan step 6 c): the same
    // vertices as a point list, every one of them run.
    if (dp->vertex && (pso == dp->pass1 || pso == dp->passB))
        cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
}

// The last pass inside the application's queries open at the draw
// (0.103.0), each in its part. DXR_TIER11_SPLITPOISON=25, for the suite: not
// counted.
void CountPass(ID3D12GraphicsCommandList4* cl, const Dxr11DrawPend& d, bool begin, const void* owner) {
    if (SplitPoison() == 25) return;
    for (const auto& p : d.queryParts) {
        if (begin) {
            cl->BeginQuery(p->heap.Get(), p->type, 0);
            continue;
        }
        cl->EndQuery(p->heap.Get(), p->type, 0);
        cl->ResolveQueryData(p->heap.Get(), p->type, 0, 1, p->buf.Get(), 0);
        gpuhold::Use(p->buf.Get(), owner);
        // Behind tessellation, the shim's own pass-through geometry shader:
        // not the application's, so its invocations and primitives (bytes 24
        // to 40, the same in both statistics layouts) are cleared, after the
        // resolve has landed. =26, for the suite: kept.
        if (d.dp->addedGs && SplitPoison() != 26 &&
            (p->type == D3D12_QUERY_TYPE_PIPELINE_STATISTICS || p->type == D3D12_QUERY_TYPE_PIPELINE_STATISTICS1)) {
            Microsoft::WRL::ComPtr<ID3D12Device> dev;
            cl->GetDevice(IID_PPV_ARGS(&dev));
            if (ID3D12Resource* z = dev ? d.dp->Fill(dev.Get(), 16, false) : nullptr) {
                SplitTransition(cl, p->buf.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
                SplitTransition(cl, p->buf.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
                cl->CopyBufferRegion(p->buf.Get(), 24, z, 0, 16);
            }
        }
    }
}

// Passes 1 and 2. An indirect draw runs its commands one by one, each with
// its index at pool header dword 24 (0.93.0); a direct draw is command 0.
void IssueDraw(ID3D12GraphicsCommandList4* cl, const Dxr11DrawPend& d, ID3D12Resource* scratch) {
    if (!d.indirect && d.mesh) {
        // A DispatchMesh (0.108.0).
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList6> l6;
        if (SUCCEEDED(cl->QueryInterface(IID_PPV_ARGS(&l6)))) l6->DispatchMesh(d.args[0], d.args[1], d.args[2]);
        return;
    }
    if (!d.indirect) {
        if (d.indexed) cl->DrawIndexedInstanced(d.args[0], d.args[1], d.args[2], (INT)d.args[3], d.args[4]);
        else cl->DrawInstanced(d.args[0], d.args[1], d.args[2], d.args[4]);
        return;
    }
    (void)scratch;
    for (UINT i = 0; i < d.commands; ++i) {
        // The command's index, a root constant (0.94.0): versioned per draw,
        // defined in a helper lane. Through the pool's header (0.93.0) part B
        // read it stale on the 1070.
        cl->SetGraphicsRoot32BitConstant(d.dp->drawParam, i, 0);
        cl->ExecuteIndirect(d.sig.Get(), 1, d.argBuf.Get(), d.argOffset + (UINT64)i * d.stride, nullptr, 0);
    }
}

void RefuseDraw(const char* why) {
    dstats::Add(dstats::kRefusedDraw);
    static LONG n = 0;
    if (InterlockedIncrement(&n) <= 8)
        ProxyLog("[dxr-tier-11-proxy-log] draw of a RayQuery pixel shader REFUSED: %s. Nothing is drawn "
                 "for it.\n", why);
}

}  // namespace

void Dxr11CommandList::DrawSplit(bool indexed, UINT a, UINT b, UINT c, INT d, UINT e) {
    // A draw call on a mesh pipeline: the runtime's error, nothing to draw.
    if (m_drawPso->mesh || m_drawPso->meshDraw) return;
    if (!a || !b) return;
    // An instanced draw needs nothing more (0.92.0): the vertex shader of
    // every pass writes its instance into the key.
    auto pend = std::make_shared<Dxr11DrawPend>();
    pend->indexed = indexed;
    pend->args[0] = a; pend->args[1] = b; pend->args[2] = c; pend->args[3] = (UINT)d; pend->args[4] = e;
    DrawSplitCommon(pend);
}

// A DispatchMesh with a RayQuery pixel shader behind its mesh shader (0.108.0):
// the pixel split, its passes DispatchMesh calls.
void Dxr11CommandList::DrawSplitMesh(UINT x, UINT y, UINT z) {
    if (!x || !y || !z) return;
    // Over a RayQuery mesh shader's split (0.109.0): both stages at submit;
    // behind an amplification shader (0.117.0), its capture first.
    if (m_drawPso->vsStage && m_drawPso->vsStage->mesh)
        return m_drawPso->vsStage->asFed ? QueueMeshAsFed(x, y, z) : QueueMeshLoop(x, y, z);
    auto pend = std::make_shared<Dxr11DrawPend>();
    pend->mesh = true;
    pend->args[0] = x; pend->args[1] = y; pend->args[2] = z;
    DrawSplitCommon(pend);
}

// An ExecuteIndirect of draws (0.93.0). A signature that sets root arguments
// (0.123.0): the query part, a compute dispatch over every node at once,
// needs the values each command sets, so every command is a draw of its own,
// its root arguments captured now and set on the query part's bindings at
// submit.
void Dxr11CommandList::DrawSplitIndirect(ID3D12CommandSignature* sig, UINT maxCount, ID3D12Resource* args,
                                         UINT64 argOffset, ID3D12Resource* countBuf, UINT64 countOffset) {
    UINT stride = 0;
    bool rootArgs = false, mesh = false;
    if (!Dxr11DrawPso::DrawSignature(sig, &stride, &rootArgs, &mesh))
        return RefuseDraw("an ExecuteIndirect whose signature is not a draw signature this shim saw created");
    // An indirect DispatchMesh (0.107.0), of a RayQuery mesh shader or of a
    // RayQuery pixel shader behind a mesh shader (0.108.0).
    if ((m_drawPso->mesh || m_drawPso->meshDraw) != mesh)
        return RefuseDraw(mesh ? "a DispatchMesh signature on a pipeline without a mesh shader (the runtime's error)"
                               : "a draw signature on a mesh pipeline (the runtime's error)");
    // A RayQuery mesh or amplification shader's split (0.124.0): root
    // arguments captured with the group counts, set per command at submit.
    if (mesh && (m_drawPso->mesh || (m_drawPso->vsStage && m_drawPso->vsStage->mesh)))
        return MeshSplitIndirect(sig, maxCount, args, argOffset, countBuf, countOffset, stride, rootArgs);
    if (!maxCount || !args) return;
    if (maxCount > (1u << 20)) return RefuseDraw("an ExecuteIndirect of more than 1048576 commands");
    if (rootArgs) return DrawSplitRootArgs(sig, maxCount, args, argOffset, countBuf, countOffset, stride, mesh);
    auto pend = std::make_shared<Dxr11DrawPend>();
    pend->indirect = true;
    pend->sig = sig;
    pend->argBuf = args;
    pend->argOffset = argOffset;
    pend->countBuf = countBuf;
    pend->countOffset = countOffset;
    pend->stride = stride;
    pend->maxCount = maxCount;
    pend->commands = maxCount;
    pend->mesh = mesh;
    DrawSplitCommon(pend);
}

// The commands of an indirect draw whose signature sets root arguments
// (0.123.0), each a draw of its own: every command's root arguments captured
// first, outside the application's queries (the capture runs a vertex or mesh
// shader of the shim's), then one split each.
void Dxr11CommandList::DrawSplitRootArgs(ID3D12CommandSignature* sig, UINT maxCount, ID3D12Resource* args,
                                         UINT64 argOffset, ID3D12Resource* countBuf, UINT64 countOffset,
                                         UINT stride, bool mesh) {
    ID3D12Device5* dev = RealDevice();
    if (!dev || !m_allocator) return RefuseDraw("no device or allocator (was Reset called?)");
    if (!m_gfx.rootSig) return RefuseDraw("no graphics root signature bound");
    std::vector<D3D12_INDIRECT_ARGUMENT_DESC> ad;
    if (!Dxr11DrawPso::SignatureArgs(sig, &ad))
        return RefuseDraw("an ExecuteIndirect whose signature's arguments were not kept when it was created");
    Microsoft::WRL::ComPtr<ID3D12Resource> buf, readback;
    UINT words = 0;
    std::string why;
    SuspendQueries(m_real);
    const bool ok = m_drawPso->RecordRootArgs(m_real, dev, sig, mesh, maxCount, args, argOffset, stride, &buf,
                                              &readback, &words, &why);
    m_gfx.Replay(m_real);
    ResumeQueries(m_real);
    if (!ok) return RefuseDraw(why.c_str());
    for (UINT k = 0; k < maxCount; ++k) {
        auto pend = std::make_shared<Dxr11DrawPend>();
        pend->indirect = true;
        pend->sig = sig;
        pend->argBuf = args;
        pend->argOffset = argOffset + (UINT64)k * stride;
        pend->countBuf = countBuf;
        pend->countOffset = countOffset;
        pend->stride = stride;
        pend->maxCount = 1;
        pend->commands = 1;
        pend->mesh = mesh;
        pend->cmdIndex = (int)k;
        pend->allCount = maxCount;
        pend->rootWords = words;
        pend->rootCap = readback;
        pend->rootCapBuf = buf;
        pend->rootArgs = ad;
        DrawSplitCommon(pend);
    }
}

// An indirect DispatchMesh of a RayQuery mesh shader (0.107.0). Every command's
// group counts are captured now (Dxr11DrawPso::RecordMeshCounts, outside the
// application's queries: the capture draws nothing but runs mesh shader
// groups), and each command is queued to submit as a direct one in a loop is,
// its groups read back there.
void Dxr11CommandList::MeshSplitIndirect(ID3D12CommandSignature* sig, UINT maxCount, ID3D12Resource* args,
                                         UINT64 argOffset, ID3D12Resource* countBuf, UINT64 countOffset,
                                         UINT stride, bool rootArgs) {
    // Beside a RayQuery pixel shader (0.109.0): the mesh stage's capture.
    Dxr11DrawPso* dp = (m_drawPso->vsStage && m_drawPso->vsStage->mesh) ? m_drawPso->vsStage : m_drawPso;
    ID3D12Device5* dev = RealDevice();
    if (!maxCount || !args) return;
    if (!dev || !m_allocator || !m_real6 || !dp->meshSplit)
        return RefuseDraw("an indirect DispatchMesh with no device or allocator (was Reset called?)");
    if (maxCount > (1u << 20)) return RefuseDraw("an indirect DispatchMesh of more than 1048576 commands");
    if (!stride) stride = (UINT)sizeof(D3D12_DISPATCH_MESH_ARGUMENTS);
    Microsoft::WRL::ComPtr<ID3D12Resource> counts, readback;
    std::string why;
    // A signature that sets root arguments (0.124.0): the application's
    // signature runs on no root signature but its own, so the group counts
    // come from the root argument capture's replay, which records each
    // command's arguments too, set on every pending of the command at submit.
    Microsoft::WRL::ComPtr<ID3D12Resource> rootBuf, rootRb;
    UINT rootWords = 0;
    std::vector<D3D12_INDIRECT_ARGUMENT_DESC> ad;
    if (rootArgs && !Dxr11DrawPso::SignatureArgs(sig, &ad))
        return RefuseDraw("an indirect DispatchMesh whose signature's arguments were not kept when it was created");
    SuspendQueries(m_real);
    const bool ok = rootArgs ? m_drawPso->RecordRootArgs(m_real, dev, sig, true, maxCount, args, argOffset, stride,
                                                         &rootBuf, &rootRb, &rootWords, &why, countBuf,
                                                         countOffset, &counts, &readback)
                             : dp->RecordMeshCounts(m_real, dev, sig, maxCount, args, argOffset, stride, countBuf,
                                                    countOffset, &counts, &readback, &why);
    ResumeQueries(m_real);
    if (countBuf) RestoreComputeAfterCapture();
    m_gfx.Replay(m_real);
    if (!ok) return RefuseDraw(("an indirect DispatchMesh: " + why).c_str());
    // Every pending command k queued from `from` on: its draws carry the
    // command and the capture (the mesh stage's part F, the pixel stage's
    // draw beside it, the amplification stage's).
    auto tagCommand = [&](size_t from, UINT k) {
        if (!rootArgs) return;
        auto tag = [&](const std::shared_ptr<Dxr11DrawPend>& d) {
            if (!d) return;
            d->cmdIndex = (int)k;
            d->allCount = maxCount;
            d->rootWords = rootWords;
            d->rootCap = rootRb;
            d->rootCapBuf = rootBuf;
            d->rootArgs = ad;
        };
        for (size_t i = from; i < m_openPendings.size(); ++i) {
            tag(m_openPendings[i].meshF);
            tag(m_openPendings[i].rqDraw);
            if (m_openPendings[i].meshF) tag(m_openPendings[i].meshF->then);
        }
    };
    // Behind an amplification shader (0.114.0): each command's grid is the
    // amplification shader's, captured at submit.
    // Its amplification shader a RayQuery one too (0.120.0): per command, its
    // stage's pending (A, the query, in rounds if in a loop, then the
    // capture, over the command's grid read at submit, waited for), then the
    // mesh stage's, which takes that capture.
    for (UINT k = 0; k < maxCount; ++k) {
        const size_t from = m_openPendings.size();
        if (!dp->asStage) {
            QueueMeshLoop(0, 0, 0, readback.Get(), k, countBuf != nullptr, counts.Get(), dp->asFed, dp->asFed);
            tagCommand(from, k);
            continue;
        }
        const size_t n0 = m_openPendings.size();
        QueueMeshLoop(0, 0, 0, readback.Get(), k, countBuf != nullptr, counts.Get(), false, false, nullptr, nullptr,
                      0, true);
        if (m_openPendings.size() == n0) continue;   // refused, logged
        const std::shared_ptr<Dxr11DrawPend> asFin = m_openPendings.back().meshF;
        const size_t n1 = m_openPendings.size();
        QueueMeshLoop(0, 0, 0, readback.Get(), k, countBuf != nullptr, counts.Get(), true, true);
        // The mesh stage's pending, the first queued (a pixel stage's follows
        // it beside a RayQuery pixel shader, 0.121.0).
        if (m_openPendings.size() > n1 && m_openPendings[n1].meshF) m_openPendings[n1].meshF->capFrom = asFin;
        tagCommand(from, k);
    }
    static LONG once = 0;
    if (InterlockedCompareExchange(&once, 1, 0) == 0)
        ProxyLog("[dxr-tier-11-proxy-log] indirect DispatchMesh of a RayQuery mesh shader: %u commands%s, their "
                 "groups captured, split at submit\n", maxCount, countBuf ? " (a count buffer)" : "");
}

// A draw of a RayQuery pixel shader (0.91.0, plan step 6), Dxr11DrawPso in over the 64-byte counter, read
// back (an indirect draw's ExecuteIndirect whole: counting needs no key;
// dword 8 receives the commands a count buffer lets run). A vertex shader
// (plan step 6 c): how many times pass 1 runs it is the hardware's (the 1070
// ran 1216 invocations for 578 vertices), so its pool is sized from the
// vertices the draw reads, its pipeline statistics' IAVertices, which bounds
// them. False, with *why, when it cannot be recorded. `perCommand`: an
// indirect draw's commands one by one, each with its index (0.101.0: a pixel
// stage after a vertex stage, whose part B finds its node by the command).
static bool RecordPass0(ID3D12GraphicsCommandList4* cl, ID3D12Device* dev, Dxr11DrawPend& d,
                        ID3D12Resource* readback, std::string* why, bool perCommand = false) {
    Dxr11DrawPso* dp = d.dp;
    const UINT hdr[9] = { 0, 0, 0, 1, 0, 0, 0, 0, 0 };
    SplitHeader(cl, d.counter.Get(), 9, hdr);
    BindDrawPass(cl, d.gfx, dp, d.counter.Get(), dp->pass1, d.vsPool.Get());
    if (dp->vertex) {
        D3D12_QUERY_HEAP_DESC qd{};
        qd.Type = D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS;
        qd.Count = 1;
        if (FAILED(dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&d.stats)))) {
            *why = "its pipeline statistics query could not be created";
            return false;
        }
        cl->BeginQuery(d.stats.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
    }
    // =11 ignores the count buffer here too, or the pool would have no room
    // for the commands it held back, and their nodes would draw nothing.
    const bool noCount = SplitPoison() == 11;
    // One command of a root-argument signature (0.123.0): run alone, whether
    // the count buffer lets it run read below against all of them.
    const bool one = d.cmdIndex >= 0;
    if (d.indirect && !perCommand)
        cl->ExecuteIndirect(d.sig.Get(), d.maxCount, d.argBuf.Get(), d.argOffset,
                            noCount || one ? nullptr : d.countBuf.Get(), noCount || one ? 0 : d.countOffset);
    else
        IssueDraw(cl, d, d.counter.Get());
    if (dp->vertex) {
        cl->EndQuery(d.stats.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
        cl->ResolveQueryData(d.stats.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0, 1, readback, 64);
    }
    SplitUavBarrier(cl);
    if (d.countBuf) {
        if (!dp->RecordCommandCount(cl, dev, one ? d.allCount : d.maxCount, d.countBuf.Get(), d.countOffset,
                                    d.counter->GetGPUVirtualAddress() + 32, why))
            return false;
        SplitUavBarrier(cl);
    }
    SplitTransition(cl, d.counter.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cl->CopyBufferRegion(readback, 0, d.counter.Get(), 0, 36);
    SplitTransition(cl, d.counter.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    return true;
}

// A draw's state kept for submit, its counter and readback, and the query
// part's dispatch with its scene resolved through the bindings it will have:
// the graphics ones on the extended signature, as a compute dispatch sees
// them.
const char* Dxr11CommandList::PrepareDraw(const std::shared_ptr<Dxr11DrawPend>& d, Dxr11DrawPso* stage,
                                          Dxr11PendingDispatch* pd) {
    ID3D12Device5* dev = RealDevice();
    if (!dev) return "no device";
    d->gfx = m_gfx;
    d->gfx.Retain();
    d->heaps = m_bindings.heaps;
    for (auto* h : d->heaps) if (h) h->AddRef();
    d->dp = stage;
    d->carrier = m_gfx.pso;
    // A signature that sets root arguments (0.123.0) is bound to the root
    // signature it was made with: the stage's own on its extended one.
    if (d->indirect && d->cmdIndex >= 0) {
        ID3D12CommandSignature* ps = stage->PassSignature(dev, d->sig.Get());
        if (!ps) return "its signature could not be made again on the shim's root signature";
        d->sig = ps;
    }
    d->counter = stage->Counter(dev, this);
    Microsoft::WRL::ComPtr<ID3D12Resource> readback;
    {
        D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = 256; rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
        rd.Format = DXGI_FORMAT_UNKNOWN; rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST,
                                                nullptr, IID_PPV_ARGS(&readback))))
            readback.Reset();
    }
    if (!d->counter || !readback) return "its counter could not be created";
    Dxr11Bindings qb;
    qb.rootSig = stage->rs;
    qb.heaps = m_bindings.heaps;
    for (UINT i = 0; i < Dxr11Bindings::kMaxRootParams && i < Dxr11GfxState::kMaxRootParams; ++i)
        qb.roots[i] = m_gfx.roots[i];
    pd->rq = stage->q;
    pd->rqRef = stage->qCarrier;
    {
        const Dxr11Bindings app = m_bindings;
        m_bindings = qb;
        pd->rqExact = RayQueryScenes(stage->q, &pd->rqScenes);
        if (pd->rqExact) ScenesSel(stage->q->Scenes(), m_bindings, &pd->rqSel);
        m_bindings = app;
    }
    for (auto sc : pd->rqScenes) {
        pd->rqBuilds.push_back(astrack::LatestBuild(sc));
        if (!pd->rqBuilds.back()) return "its scene was never seen being built";
    }
    pd->rqDirect = true;
    pd->rqDraw = d;
    pd->readback = readback;
    d->readback = readback;
    pd->bindings = qb;
    pd->bindings.Retain();
    return nullptr;
}

void Dxr11CommandList::DrawSplitCommon(std::shared_ptr<Dxr11DrawPend> pend) {
    Dxr11DrawPso* dp = m_drawPso;
    ID3D12Device5* dev = RealDevice();
    if (!dev || !m_allocator) return RefuseDraw("no device or allocator (was Reset called?)");
    if (!m_gfx.rootSig) return RefuseDraw("no graphics root signature bound");
    // A RayQuery vertex shader beside a RayQuery pixel shader (0.101.0): two
    // draws at submit, the vertex stage's (its pass 0 now) and then the pixel
    // stage's, whose pass 0 the vertex stage draws once its query has run.
    std::shared_ptr<Dxr11DrawPend> pixel;
    if (dp->vsStage) {
        pixel = std::make_shared<Dxr11DrawPend>();
        pixel->indexed = pend->indexed;
        std::memcpy(pixel->args, pend->args, sizeof(pend->args));
        pixel->indirect = pend->indirect;
        pixel->sig = pend->sig;
        pixel->argBuf = pend->argBuf;
        // No count buffer: its commands are the vertex stage's, counted then.
        pixel->argOffset = pend->argOffset;
        pixel->countOffset = pend->countOffset;
        pixel->stride = pend->stride;
        pixel->maxCount = pend->maxCount;
        pixel->commands = pend->commands;
        pixel->cmdIndex = pend->cmdIndex;
        pixel->allCount = pend->allCount;
        pixel->rootWords = pend->rootWords;
        pixel->rootCap = pend->rootCap;
        pixel->rootCapBuf = pend->rootCapBuf;
        pixel->rootArgs = pend->rootArgs;
        pixel->afterVs = true;
        pend->then = pixel;
    }
    Dxr11PendingDispatch pd, pdPixel;
    if (const char* w = PrepareDraw(pend, dp->vsStage ? dp->vsStage : dp, &pd)) return RefuseDraw(w);
    if (pixel)
        if (const char* w = PrepareDraw(pixel, dp, &pdPixel)) return RefuseDraw(w);

    // The application's queries open at the draw (0.103.0): pass 0 runs
    // outside them, and the last pass, the draw as the application made it,
    // is counted at submit in a part of the shim's own for each.
    {
        Dxr11DrawPend& last = pixel ? *pixel : *pend;
        for (auto& q : m_queries) {
            auto part = qsplit::New(dev, m_real, q.type, true, this);
            if (!part) continue;
            q.parts.push_back(part);
            last.queryParts.push_back(part);
        }
    }
    SuspendQueries(m_real);
    std::string why;
    const bool ok = RecordPass0(m_real, dev, *pend, pd.readback.Get(), &why);
    // The application's state back, for whatever it records after the draw.
    m_gfx.Replay(m_real);
    if (pend->countBuf) RestoreComputeAfterCapture();
    ResumeQueries(m_real);
    if (!ok) return RefuseDraw(why.c_str());
    m_openPendings.push_back(pd);
    if (pixel) m_openPendings.push_back(pdPixel);
}

// At submit (0.91.0): the pool sized from pass 0's count and set up (the
// header, the list heads 0xFFFFFFFF, node 0 zeros), then pass 1 on the draw's
// state. False when it cannot run, logged and counted.
static bool DrawBefore(ID3D12GraphicsCommandList4* cl, ID3D12Device* dev, Dxr11DrawPend& d, UINT count,
                       const void* owner, ID3D12Resource** out) {
    Dxr11DrawPso* dp = d.dp;
    UINT heads = 1;
    while (heads < count && heads < 0x40000000u) heads <<= 1;
    const UINT cap = count + 1;   // node 0, then one a counted invocation
    const UINT64 stride = 4ull * (dp->K + dp->key);
    const UINT64 nb = 32 + 4ull * heads;
    const UINT64 bytes = nb + (UINT64)(cap + 1) * stride;   // and a spare past the end
    if (bytes > 0xFFFFFFF0ull) {
        RefuseDraw("its node pool would pass 4 GB, past what a 32-bit offset reaches");
        return false;
    }
    ID3D12Resource* scratch = dp->Scratch(dev, bytes, owner);
    ID3D12Resource* ones = dp->Fill(dev, 4ull * heads, true);
    ID3D12Resource* zeros = dp->Fill(dev, stride, false);
    if (!scratch || !ones || !zeros) {
        RefuseDraw("its node pool could not be created");
        return false;
    }
    SplitTransition(cl, scratch, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST);
    cl->CopyBufferRegion(scratch, 32, ones, 0, 4ull * heads);
    cl->CopyBufferRegion(scratch, nb, zeros, 0, stride);
    SplitTransition(cl, scratch, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    // The draw at dword 6 (byte 24) 0: a direct draw is command 0.
    const UINT hdr[7] = { 1, cap, heads - 1, 0, 0, 0, 0 };
    SplitHeader(cl, scratch, 7, hdr);
    d.heads = heads;
    if (!d.heaps.empty()) cl->SetDescriptorHeaps((UINT)d.heaps.size(), d.heaps.data());
    d.gfx.Replay(cl);
    BindDrawPass(cl, d.gfx, dp, scratch, dp->pass1, d.vsPool.Get());
    if (SplitPoison() != 7) IssueDraw(cl, d, scratch);   // =7, for the suite: no pass 1
    SplitUavBarrier(cl);
    if (d.vsPool) gpuhold::Use(d.vsPool.Get(), owner);
    *out = scratch;
    return true;
}

// The vertex stage of a RayQuery vertex shader beside a RayQuery pixel
// shader done (0.101.0): the pixel stage's pass 0, over the vertex stage's
// node pool, in place of a pass 2. Its count is read once this list has run.
static void DrawThen(ID3D12GraphicsCommandList4* cl, Dxr11DrawPend& d, ID3D12Resource* scratch,
                     const void* owner) {
    Dxr11DrawPend& p = *d.then;
    gpuhold::Use(scratch, owner);
    Microsoft::WRL::ComPtr<ID3D12Device> dev;
    cl->GetDevice(IID_PPV_ARGS(&dev));
    // DXR_TIER11_SPLITPOISON=18, for the suite: the vertex stage's lists
    // emptied after its query, so the pixel stage finds none of its nodes.
    if (SplitPoison() == 18 && dev && d.heads) {
        if (ID3D12Resource* ones = d.dp->Fill(dev.Get(), 4ull * d.heads, true)) {
            SplitTransition(cl, scratch, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST);
            cl->CopyBufferRegion(scratch, 32, ones, 0, 4ull * d.heads);
            SplitTransition(cl, scratch, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
    }
    if (!p.heaps.empty()) cl->SetDescriptorHeaps((UINT)p.heaps.size(), p.heaps.data());
    p.gfx.Replay(cl);
    p.vsPool = scratch;
    // An indirect draw: the commands the vertex stage ran, one by one, its
    // part B finding its node by the command.
    p.commands = d.commands;
    std::string why;
    if (!dev || !p.readback || !RecordPass0(cl, dev.Get(), p, p.readback.Get(), &why, true)) {
        p.vsPool.Reset();
        RefuseDraw(why.empty() ? "its pixel stage's pass 0 could not be recorded" : why.c_str());
        return;
    }
    gpuhold::Use(p.counter.Get(), owner);
}

// After the query: pass 2, the draw as recorded with part B.
// With the query in a loop (0.95.0), part B of a round instead, writing
// nothing but the nodes; DrawFinal then draws part F.
static void DrawAfter(ID3D12GraphicsCommandList4* cl, Dxr11DrawPend& d, ID3D12Resource* scratch,
                      const void* owner) {
    SplitUavBarrier(cl);
    d.gfx.Replay(cl);
    if (!d.dp->loops && d.then) return DrawThen(cl, d, scratch, owner);
    BindDrawPass(cl, d.gfx, d.dp, scratch, d.dp->loops ? d.dp->passB : d.dp->pass2, d.vsPool.Get());
    if (!d.dp->loops) CountPass(cl, d, true, owner);
    IssueDraw(cl, d, scratch);
    if (!d.dp->loops) CountPass(cl, d, false, owner);
    SplitUavBarrier(cl);
    gpuhold::Use(scratch, owner);
    if (d.vsPool) gpuhold::Use(d.vsPool.Get(), owner);
    if (!d.dp->loops) dstats::Add(dstats::kDrawSplit);
}

// A later round of a query in a loop (0.95.0): the round at byte 24, the
// "again" flag at 16 cleared, then part A, each invocation finding its node
// and resuming at the loop's header.
static void DrawRound(ID3D12GraphicsCommandList4* cl, Dxr11DrawPend& d, ID3D12Resource* scratch, UINT round,
                      const void* owner) {
    const UINT v[3] = { 0, 0, round };
    SplitHeaderAt(cl, scratch, 4, 3, v);
    if (!d.heaps.empty()) cl->SetDescriptorHeaps((UINT)d.heaps.size(), d.heaps.data());
    d.gfx.Replay(cl);
    BindDrawPass(cl, d.gfx, d.dp, scratch, d.dp->pass1, d.vsPool.Get());
    IssueDraw(cl, d, scratch);
    SplitUavBarrier(cl);
    gpuhold::Use(scratch, owner);
    if (d.vsPool) gpuhold::Use(d.vsPool.Get(), owner);
}

// The last pass of a query in a loop (0.95.0): part F, the draw as the
// application made it, each invocation writing what B left in its node.
static void DrawFinal(ID3D12GraphicsCommandList4* cl, Dxr11DrawPend& d, ID3D12Resource* scratch,
                      const void* owner) {
    if (d.then) return DrawThen(cl, d, scratch, owner);   // a vertex stage (0.101.0)
    if (!d.heaps.empty()) cl->SetDescriptorHeaps((UINT)d.heaps.size(), d.heaps.data());
    d.gfx.Replay(cl);
    BindDrawPass(cl, d.gfx, d.dp, scratch, d.dp->pass2, d.vsPool.Get());
    CountPass(cl, d, true, owner);
    IssueDraw(cl, d, scratch);
    CountPass(cl, d, false, owner);
    SplitUavBarrier(cl);
    gpuhold::Use(scratch, owner);
    if (d.vsPool) gpuhold::Use(d.vsPool.Get(), owner);
    dstats::Add(dstats::kDrawSplit);
}

void Dxr11CommandList::DispatchLowered(UINT x, UINT y, UINT z) {
    {
        // The instance data now says whether the table the shim built can be
        // right for this scene. If it cannot, refuse rather than draw a wrong
        // image: a silently wrong result is the one failure mode this project
        // will not ship.
        std::vector<D3D12_GPU_VIRTUAL_ADDRESS> scenes;
        const bool exact = RayQueryScenes(m_rqPso, &scenes);
        const std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* only = exact ? &scenes : nullptr;
        if (exact && !astrack::Current(scenes)) {
            // What is known about its scene is not the latest build's: GPU-
            // written instances are read back a submission late. Until
            // 0.52.0 an unread scene was refused and a STALE one drawn from
            // the older build's table, wrong after the scene changed. Now
            // the dispatch waits for submit, when that build has run and its
            // instances can be read, exactly as an indirect one does.
            if (!QueueStaleCompute(x, y, z, scenes)) {
                dstats::Add(dstats::kRefusedUnread);
                static LONG onceUnread = 0;
                if (InterlockedCompareExchange(&onceUnread, 1, 0) == 0)
                    ProxyLog("[dxr-tier-11-proxy-log] lowered RayQuery dispatch REFUSED: the "
                             "scene it traces (0x%llX) is not read from its latest build, and the "
                             "dispatch could not be deferred. Nothing is drawn for it.\n",
                             (unsigned long long)scenes[0]);
            }
            return;
        }
        // An instance on a deserialized structure still being decoded: at
        // submit the decode is had (asdecode::Bring, 0.61.0; until then
        // refused as a structure of unknown geometry).
        if (exact && asdecode::Pending() && astrack::AwaitsDecode(scenes) &&
            QueueStaleCompute(x, y, z, scenes))
            return;
        if (!exact && !astrack::LiveCurrent()) {
            dstats::Add(dstats::kRefusedUnread);
            static LONG onceStale = 0;
            if (InterlockedCompareExchange(&onceStale, 1, 0) == 0)
                ProxyLog("[dxr-tier-11-proxy-log] lowered RayQuery dispatch REFUSED: the scene "
                         "it traces is not resolved, and a live scene is not read from its "
                         "latest build. Nothing is drawn for it.\n");
            return;
        }
        std::string why;
        int layout = -1;
        const bool wrong = astrack::TableWouldBeWrong(m_rqPso->CommitsProcedural(), &why, only,
                                                      exact ? &layout : nullptr, m_rqPso->Tracks());
        // A layout the table cannot serve: the shim's own, where every
        // (instance, geometry) has a record (0.61.0; until then refused).
        const bool perQuery = m_rqPso->NeedsOwn();
        if (exact && (perQuery || (wrong ? layout >= 0 : RayQueryOwnForced()))) {
            gidx::SceneSel sel;
            ScenesSel(m_rqPso->Scenes(), m_bindings, &sel);
            const bool own = wrong && layout >= 0;
            if (RayQueryOwn(m_rqPso, m_real, x, y, z, sel, nullptr, this,
                            [this] { RestoreComputeAfterCapture(); }, m_bindings.heaps,
                            own ? layout : perQuery ? (int)dstats::kRefusedPerQuery : -1,
                            own || !perQuery ? why : std::string(kPerQueryWhy)) ||
                wrong || perQuery)
                return;
        } else if (wrong || perQuery) {
            if (!wrong) dstats::Add(dstats::kRefusedPerQuery);
            static LONG once = 0;
            if (InterlockedCompareExchange(&once, 1, 0) == 0)
                ProxyLog("[dxr-tier-11-proxy-log] lowered RayQuery dispatch REFUSED: %s. "
                         "Nothing is drawn for it.\n", wrong ? why.c_str() : kPerQueryUnresolved);
            return;
        }
        // What geometry reaches each hit group record index, read from the
        // instance descriptions. Empty until a top-level structure has been
        // seen, which is the right answer for a scene that has none.
        m_rqPso->DispatchAsRays(m_real, x, y, z, astrack::RecordKinds(only), this, only);
    }
}
void STDMETHODCALLTYPE Dxr11CommandList::CopyBufferRegion(ID3D12Resource* d, UINT64 dof, ID3D12Resource* s, UINT64 sof, UINT64 n) { WorkBarrier(); FWD(CopyBufferRegion(d, dof, s, sof, n)); }
void STDMETHODCALLTYPE Dxr11CommandList::CopyTextureRegion(const D3D12_TEXTURE_COPY_LOCATION* d, UINT x, UINT y, UINT z, const D3D12_TEXTURE_COPY_LOCATION* s, const D3D12_BOX* b) { WorkBarrier(); FWD(CopyTextureRegion(d, x, y, z, s, b)); }
void STDMETHODCALLTYPE Dxr11CommandList::CopyResource(ID3D12Resource* d, ID3D12Resource* s) { WorkBarrier(); FWD(CopyResource(d, s)); }
void STDMETHODCALLTYPE Dxr11CommandList::CopyTiles(ID3D12Resource* r, const D3D12_TILED_RESOURCE_COORDINATE* c, const D3D12_TILE_REGION_SIZE* sz, ID3D12Resource* b, UINT64 off, D3D12_TILE_COPY_FLAGS f) { WorkBarrier(); FWD(CopyTiles(r, c, sz, b, off, f)); }
void STDMETHODCALLTYPE Dxr11CommandList::ResolveSubresource(ID3D12Resource* d, UINT ds, ID3D12Resource* s, UINT ss, DXGI_FORMAT f) { WorkBarrier(); FWD(ResolveSubresource(d, ds, s, ss, f)); }
void STDMETHODCALLTYPE Dxr11CommandList::IASetPrimitiveTopology(D3D12_PRIMITIVE_TOPOLOGY t) {
    m_gfx.hasTopology = true; m_gfx.topology = t;
    FWD(IASetPrimitiveTopology(t));
}
void STDMETHODCALLTYPE Dxr11CommandList::RSSetViewports(UINT n, const D3D12_VIEWPORT* v) {
    if (v) m_gfx.viewports.assign(v, v + n); else m_gfx.viewports.clear();
    FWD(RSSetViewports(n, v));
}
void STDMETHODCALLTYPE Dxr11CommandList::RSSetScissorRects(UINT n, const D3D12_RECT* r) {
    if (r) m_gfx.scissors.assign(r, r + n); else m_gfx.scissors.clear();
    FWD(RSSetScissorRects(n, r));
}
void STDMETHODCALLTYPE Dxr11CommandList::OMSetBlendFactor(const FLOAT f[4]) {
    if (f) { m_gfx.hasBlendFactor = true; std::memcpy(m_gfx.blendFactor, f, sizeof(m_gfx.blendFactor)); }
    FWD(OMSetBlendFactor(f));
}
void STDMETHODCALLTYPE Dxr11CommandList::OMSetStencilRef(UINT s) {
    m_gfx.hasStencilRef = true; m_gfx.stencilRef = s;
    FWD(OMSetStencilRef(s));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetPipelineState(ID3D12PipelineState* p) {
    // Our stand-in is not a real pipeline state and must never reach the
    // driver. Remember it; Dispatch is where it does its work.
    // Remember the lowered query, then bind the carrier as usual. It is a
    // real pipeline state and binding it is harmless: Dispatch replaces the
    // work with SetPipelineState1 and DispatchRays anyway.
    m_rqPso = Dxr11RayQueryPso::From(p);
    m_drawPso = Dxr11DrawPso::From(p);
    if (m_gfx.pso) m_gfx.pso->Release();
    m_gfx.pso = p; if (p) p->AddRef();
    m_lastBoundStateObject = false;
    FWD(SetPipelineState(p));
}
void STDMETHODCALLTYPE Dxr11CommandList::ResourceBarrier(UINT n, const D3D12_RESOURCE_BARRIER* b) { WorkBarrier(); FWD(ResourceBarrier(n, b)); }

// A bundle is created through CreateCommandList too, so it arrives wrapped.
// Unwrap before the runtime sees it. Same problem the queue hook solves, in
// miniature.
void STDMETHODCALLTYPE Dxr11CommandList::ExecuteBundle(ID3D12GraphicsCommandList* pCommandList) {
    WorkBarrier();
    ID3D12CommandList* real = Dxr11CommandList::Unwrap(pCommandList);
    FWD(ExecuteBundle(real ? static_cast<ID3D12GraphicsCommandList*>(real) : pCommandList));
}

// --- binding tracking -------------------------------------------------------
// Recorded so it can be replayed after a split. Every one of these is still a
// faithful forward; the bookkeeping is pure addition.
void STDMETHODCALLTYPE Dxr11CommandList::SetDescriptorHeaps(UINT n, ID3D12DescriptorHeap* const* h) {
    for (auto* old : m_bindings.heaps) if (old) old->Release();
    m_bindings.heaps.assign(h, h + n);
    for (auto* nh : m_bindings.heaps) if (nh) nh->AddRef();
    FWD(SetDescriptorHeaps(n, h));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetComputeRootSignature(ID3D12RootSignature* r) {
    if (m_bindings.rootSig) m_bindings.rootSig->Release();
    m_bindings.rootSig = r;
    if (r) r->AddRef();
    // Setting a root signature clears the parameters, so forget them too.
    for (UINT i = 0; i < Dxr11Bindings::kMaxRootParams; ++i)
        m_bindings.roots[i] = Dxr11RootParam{};
    FWD(SetComputeRootSignature(r));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetGraphicsRootSignature(ID3D12RootSignature* r) {
    if (m_gfx.rootSig) m_gfx.rootSig->Release();
    m_gfx.rootSig = r; if (r) r->AddRef();
    for (UINT i = 0; i < Dxr11GfxState::kMaxRootParams; ++i) m_gfx.roots[i] = Dxr11RootParam{};
    FWD(SetGraphicsRootSignature(r));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetComputeRootDescriptorTable(UINT i, D3D12_GPU_DESCRIPTOR_HANDLE h) {
    if (i < Dxr11Bindings::kMaxRootParams) { m_bindings.roots[i].kind = Dxr11RootParam::Table; m_bindings.roots[i].table = h; }
    FWD(SetComputeRootDescriptorTable(i, h));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetGraphicsRootDescriptorTable(UINT i, D3D12_GPU_DESCRIPTOR_HANDLE h) {
    if (i < Dxr11GfxState::kMaxRootParams) { m_gfx.roots[i].kind = Dxr11RootParam::Table; m_gfx.roots[i].table = h; }
    FWD(SetGraphicsRootDescriptorTable(i, h));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetComputeRoot32BitConstant(UINT i, UINT v, UINT o) {
    if (i < Dxr11Bindings::kMaxRootParams) {
        Dxr11RootParam& r = m_bindings.roots[i];
        r.kind = Dxr11RootParam::Constants;
        if (r.constants.size() < (size_t)o + 1) r.constants.resize((size_t)o + 1, 0);
        r.constants[o] = v;
    }
    FWD(SetComputeRoot32BitConstant(i, v, o));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetGraphicsRoot32BitConstant(UINT i, UINT v, UINT o) {
    if (i < Dxr11GfxState::kMaxRootParams) {
        Dxr11RootParam& r = m_gfx.roots[i];
        r.kind = Dxr11RootParam::Constants;
        if (r.constants.size() < (size_t)o + 1) r.constants.resize((size_t)o + 1, 0);
        r.constants[o] = v;
    }
    FWD(SetGraphicsRoot32BitConstant(i, v, o));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetComputeRoot32BitConstants(UINT i, UINT n, const void* d, UINT o) {
    if (i < Dxr11Bindings::kMaxRootParams && d) {
        Dxr11RootParam& r = m_bindings.roots[i];
        r.kind = Dxr11RootParam::Constants;
        if (r.constants.size() < (size_t)o + n) r.constants.resize((size_t)o + n, 0);
        std::memcpy(r.constants.data() + o, d, (size_t)n * sizeof(UINT));
    }
    FWD(SetComputeRoot32BitConstants(i, n, d, o));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetGraphicsRoot32BitConstants(UINT i, UINT n, const void* d, UINT o) {
    if (i < Dxr11GfxState::kMaxRootParams && d) {
        Dxr11RootParam& r = m_gfx.roots[i];
        r.kind = Dxr11RootParam::Constants;
        if (r.constants.size() < (size_t)o + n) r.constants.resize((size_t)o + n, 0);
        std::memcpy(r.constants.data() + o, d, (size_t)n * sizeof(UINT));
    }
    FWD(SetGraphicsRoot32BitConstants(i, n, d, o));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetComputeRootConstantBufferView(UINT i, D3D12_GPU_VIRTUAL_ADDRESS a) {
    if (i < Dxr11Bindings::kMaxRootParams) { m_bindings.roots[i].kind = Dxr11RootParam::CBV; m_bindings.roots[i].address = a; }
    FWD(SetComputeRootConstantBufferView(i, a));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetGraphicsRootConstantBufferView(UINT i, D3D12_GPU_VIRTUAL_ADDRESS a) {
    if (i < Dxr11GfxState::kMaxRootParams) { m_gfx.roots[i].kind = Dxr11RootParam::CBV; m_gfx.roots[i].address = a; }
    FWD(SetGraphicsRootConstantBufferView(i, a));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetComputeRootShaderResourceView(UINT i, D3D12_GPU_VIRTUAL_ADDRESS a) {
    if (i < Dxr11Bindings::kMaxRootParams) { m_bindings.roots[i].kind = Dxr11RootParam::SRV; m_bindings.roots[i].address = a; }
    FWD(SetComputeRootShaderResourceView(i, a));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetGraphicsRootShaderResourceView(UINT i, D3D12_GPU_VIRTUAL_ADDRESS a) {
    if (i < Dxr11GfxState::kMaxRootParams) { m_gfx.roots[i].kind = Dxr11RootParam::SRV; m_gfx.roots[i].address = a; }
    FWD(SetGraphicsRootShaderResourceView(i, a));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetComputeRootUnorderedAccessView(UINT i, D3D12_GPU_VIRTUAL_ADDRESS a) {
    if (i < Dxr11Bindings::kMaxRootParams) { m_bindings.roots[i].kind = Dxr11RootParam::UAV; m_bindings.roots[i].address = a; }
    FWD(SetComputeRootUnorderedAccessView(i, a));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetGraphicsRootUnorderedAccessView(UINT i, D3D12_GPU_VIRTUAL_ADDRESS a) {
    if (i < Dxr11GfxState::kMaxRootParams) { m_gfx.roots[i].kind = Dxr11RootParam::UAV; m_gfx.roots[i].address = a; }
    FWD(SetGraphicsRootUnorderedAccessView(i, a));
}
void STDMETHODCALLTYPE Dxr11CommandList::IASetIndexBuffer(const D3D12_INDEX_BUFFER_VIEW* v) {
    if (v) { m_gfx.hasIB = true; m_gfx.ib = *v; } else { m_gfx.hasIB = false; }
    FWD(IASetIndexBuffer(v));
}
void STDMETHODCALLTYPE Dxr11CommandList::IASetVertexBuffers(UINT s, UINT n, const D3D12_VERTEX_BUFFER_VIEW* v) {
    for (UINT i = 0; i < n; ++i) {
        const UINT slot = s + i;
        if (slot >= Dxr11GfxState::kMaxVBs) break;
        if (v) { m_gfx.vbs[slot] = v[i]; m_gfx.vbMask |= (1ul << slot); }
        else   { m_gfx.vbMask &= ~(1ul << slot); }
    }
    FWD(IASetVertexBuffers(s, n, v));
}
void STDMETHODCALLTYPE Dxr11CommandList::SOSetTargets(UINT s, UINT n, const D3D12_STREAM_OUTPUT_BUFFER_VIEW* v) {
    // Kept for a split (0.102.0); a null array unbinds the slots.
    m_gfx.hasSO = true;
    for (UINT i = 0; i < n && s + i < D3D12_SO_BUFFER_SLOT_COUNT; ++i)
        m_gfx.so[s + i] = v ? v[i] : D3D12_STREAM_OUTPUT_BUFFER_VIEW{};
    FWD(SOSetTargets(s, n, v));
}
void STDMETHODCALLTYPE Dxr11CommandList::OMSetRenderTargets(UINT n, const D3D12_CPU_DESCRIPTOR_HANDLE* rt, BOOL single, const D3D12_CPU_DESCRIPTOR_HANDLE* ds) {
    m_gfx.hasRTs = true;
    m_gfx.rtsSingleHandle = single;
    m_gfx.numRTs = n;
    // With a single handle the array holds ONE entry describing a contiguous
    // range, so copying n of them would read past the end.
    const UINT copy = single ? (n ? 1u : 0u) : n;
    for (UINT i = 0; i < copy && i < Dxr11GfxState::kMaxRTs; ++i)
        if (rt) m_gfx.rtHandles[i] = rt[i];
    m_gfx.hasDSV = (ds != nullptr);
    if (ds) m_gfx.dsvHandle = *ds;
    FWD(OMSetRenderTargets(n, rt, single, ds));
}
void STDMETHODCALLTYPE Dxr11CommandList::ClearDepthStencilView(D3D12_CPU_DESCRIPTOR_HANDLE v, D3D12_CLEAR_FLAGS f, FLOAT d, UINT8 s, UINT n, const D3D12_RECT* r) { WorkBarrier(); FWD(ClearDepthStencilView(v, f, d, s, n, r)); }
void STDMETHODCALLTYPE Dxr11CommandList::ClearRenderTargetView(D3D12_CPU_DESCRIPTOR_HANDLE v, const FLOAT c[4], UINT n, const D3D12_RECT* r) { WorkBarrier(); FWD(ClearRenderTargetView(v, c, n, r)); }
void STDMETHODCALLTYPE Dxr11CommandList::ClearUnorderedAccessViewUint(D3D12_GPU_DESCRIPTOR_HANDLE g, D3D12_CPU_DESCRIPTOR_HANDLE c, ID3D12Resource* res, const UINT v[4], UINT n, const D3D12_RECT* r) { WorkBarrier(); FWD(ClearUnorderedAccessViewUint(g, c, res, v, n, r)); }
void STDMETHODCALLTYPE Dxr11CommandList::ClearUnorderedAccessViewFloat(D3D12_GPU_DESCRIPTOR_HANDLE g, D3D12_CPU_DESCRIPTOR_HANDLE c, ID3D12Resource* res, const FLOAT v[4], UINT n, const D3D12_RECT* r) { WorkBarrier(); FWD(ClearUnorderedAccessViewFloat(g, c, res, v, n, r)); }
void STDMETHODCALLTYPE Dxr11CommandList::DiscardResource(ID3D12Resource* r, const D3D12_DISCARD_REGION* d) { WorkBarrier(); FWD(DiscardResource(r, d)); }
// The application's queries (0.103.0): kept while open, so the shim can end
// and begin them again around work of its own in this list (query_split.h).
void STDMETHODCALLTYPE Dxr11CommandList::BeginQuery(ID3D12QueryHeap* h, D3D12_QUERY_TYPE t, UINT i) {
    WorkBarrier();
    if (h && qsplit::Tracked(t)) {
        Dxr11ActiveQuery q;
        q.heap = h;
        q.type = t;
        q.index = i;
        m_queries.push_back(q);
    }
    FWD(BeginQuery(h, t, i));
}
void STDMETHODCALLTYPE Dxr11CommandList::EndQuery(ID3D12QueryHeap* h, D3D12_QUERY_TYPE t, UINT i) {
    WorkBarrier();   // a split before it ends its part of the query
    FWD(EndQuery(h, t, i));
    for (size_t k = 0; k < m_queries.size(); ++k)
        if (m_queries[k].heap.Get() == h && m_queries[k].type == t && m_queries[k].index == i) {
            qsplit::Remember(h, i, m_queries[k].parts);
            m_queries.erase(m_queries.begin() + k);
            break;
        }
}

// Before work of the shim's own on `cl`, or a cut: each open query ended and
// resolved into a part. DXR_TIER11_SPLITPOISON=23, for the suite: left open,
// as before 0.103.0 (the segment's Close fails).
void Dxr11CommandList::SuspendQueries(ID3D12GraphicsCommandList4* cl) {
    if (m_queries.empty() || SplitPoison() == 23) return;
    ID3D12Device5* dev = RealDevice();
    for (auto& q : m_queries) {
        cl->EndQuery(q.heap.Get(), q.type, q.index);
        auto part = dev ? qsplit::New(dev, cl, q.type, false, this, false) : nullptr;
        if (!part) {
            static LONG once = 0;
            if (InterlockedCompareExchange(&once, 1, 0) == 0)
                ProxyLog("[dxr-tier-11-proxy-log] an application query across the shim's work: a part could not be "
                         "made, so the query misses what came before it\n");
            continue;
        }
        cl->ResolveQueryData(q.heap.Get(), q.type, q.index, 1, part->buf.Get(), 0);
        q.parts.push_back(part);
    }
}
// After it: each begun again.
void Dxr11CommandList::ResumeQueries(ID3D12GraphicsCommandList4* cl) {
    if (SplitPoison() == 23) return;
    for (auto& q : m_queries) cl->BeginQuery(q.heap.Get(), q.type, q.index);
}
// A query cut into parts (0.103.0): the parts added into what it resolves.
// DXR_TIER11_SPLITPOISON=24, for the suite: not added.
void STDMETHODCALLTYPE Dxr11CommandList::ResolveQueryData(ID3D12QueryHeap* h, D3D12_QUERY_TYPE t, UINT s, UINT n, ID3D12Resource* d, UINT64 o) {
    WorkBarrier();
    FWD(ResolveQueryData(h, t, s, n, d, o));
    if (!h || !d || !qsplit::Tracked(t) || SplitPoison() == 24) return;
    ID3D12Device5* dev = RealDevice();
    bool added = false;
    for (UINT k = 0; k < n && dev; ++k) {
        const qsplit::Parts parts = qsplit::Recall(h, s + k);
        if (parts.empty()) continue;
        const char* why = nullptr;
        if (!qsplit::Add(m_real, dev, h, t, s + k, parts, d, o + (UINT64)k * qsplit::Bytes(t), this, &why)) {
            static LONG once = 0;
            if (InterlockedCompareExchange(&once, 1, 0) == 0)
                ProxyLog("[dxr-tier-11-proxy-log] an application query across the shim's work REFUSED: %s, so it "
                         "reads only its last part\n", why ? why : "?");
            continue;
        }
        added = true;
    }
    if (added) RestoreComputeAfterCapture();
}
void STDMETHODCALLTYPE Dxr11CommandList::SetPredication(ID3D12Resource* b, UINT64 o, D3D12_PREDICATION_OP op) { WorkBarrier(); FWD(SetPredication(b, o, op)); }
void STDMETHODCALLTYPE Dxr11CommandList::SetMarker(UINT m, const void* d, UINT s) { FWD(SetMarker(m, d, s)); }
void STDMETHODCALLTYPE Dxr11CommandList::BeginEvent(UINT m, const void* d, UINT s) { FWD(BeginEvent(m, d, s)); }
void STDMETHODCALLTYPE Dxr11CommandList::EndEvent() { FWD(EndEvent()); }

// The seat this whole wrapper exists to create.
//
// A signature the runtime built is forwarded untouched. One of our DISPATCH_RAYS
// stand-ins has to be serviced here, because Tier 1.0 has no indirect ray
// dispatch at all.
//
// PARTIAL. Only the case where the argument buffer is CPU-visible and already
// final at record time is implemented. That is enough to prove the whole chain,
// signature through to a real dispatch, and it is NOT the case Unreal uses:
// Unreal builds its argument buffer on the GPU immediately before the dispatch,
// so nothing in it is valid yet at this point. That needs the command list
// split, which is the next piece of work. Until then the GPU-written case
// refuses loudly rather than dispatching something wrong.
void STDMETHODCALLTYPE Dxr11CommandList::ExecuteIndirect(ID3D12CommandSignature* sig, UINT maxCount, ID3D12Resource* args, UINT64 argOffset, ID3D12Resource* countBuf, UINT64 countOffset) {
    Dxr11CommandSignature* ours = Dxr11CommandSignature::From(sig);
    if (!ours && m_drawPso) {
        // An indirect draw of a RayQuery pixel shader (0.93.0).
        WorkBarrier();
        DrawSplitIndirect(sig, maxCount, args, argOffset, countBuf, countOffset);
        return;
    }
    if (!ours && m_rqPso) {
        // A compute DispatchIndirect with a lowered RayQuery pipeline bound.
        // Forwarding it would run the carrier, which does nothing, silently.
        // That is how Unreal dispatches most of its Lumen and MegaLights
        // inline passes. See proxy/group_count.h.
        UINT stride = 0;
        const groupcount::Shape shape = groupcount::SignatureShape(sig, &stride);
        const char* refuse = nullptr;
        if (shape != groupcount::Shape::kDispatch)
            refuse = shape == groupcount::Shape::kUnsupported
                ? "its signature has other arguments or a root signature besides the DISPATCH"
                : "its signature is not a DISPATCH signature this shim saw created";
        else if (countBuf) refuse = "a count buffer is not supported";
        else if (!args) refuse = "the argument buffer is null";
        if (refuse) {
            if (m_rqPso->Split()) dstats::Add(dstats::kRefusedSplit);
            static LONG once = 0;
            if (InterlockedCompareExchange(&once, 1, 0) == 0)
                ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect on a lowered RayQuery pipeline "
                         "NOT EMULATED: %s. Nothing is drawn for it.\n", refuse);
            return;
        }
        if (!stride) stride = (UINT)sizeof(D3D12_DISPATCH_ARGUMENTS);

        D3D12_HEAP_PROPERTIES heap{};
        D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_NONE;
        const bool cpuVisible =
            SUCCEEDED(args->GetHeapProperties(&heap, &heapFlags)) &&
            (heap.Type == D3D12_HEAP_TYPE_UPLOAD || heap.Type == D3D12_HEAP_TYPE_READBACK);
        for (UINT i = 0; i < maxCount; ++i) {
            const UINT64 offset = argOffset + (UINT64)i * stride;
            if (cpuVisible) {
                // The arguments exist already: read them and take the direct
                // path, which is exactly what a Dispatch would do.
                D3D12_DISPATCH_ARGUMENTS da{};
                uint8_t* p = nullptr;
                D3D12_RANGE readRange{ (SIZE_T)offset, (SIZE_T)(offset + sizeof(da)) };
                if (FAILED(args->Map(0, &readRange, (void**)&p)) || !p) {
                    ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect(DISPATCH) on a lowered "
                             "RayQuery pipeline: could not map the argument buffer, "
                             "dispatch SKIPPED\n");
                    return;
                }
                std::memcpy(&da, p + offset, sizeof(da));
                D3D12_RANGE noWrite{ 0, 0 };
                args->Unmap(0, &noWrite);
                static LONG onceCpu = 0;
                if (InterlockedCompareExchange(&onceCpu, 1, 0) == 0)
                    ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect(DISPATCH) on a lowered "
                             "RayQuery pipeline -> DispatchRays, %ux%ux%u groups read from a "
                             "CPU-visible argument buffer at record time\n",
                             da.ThreadGroupCountX, da.ThreadGroupCountY, da.ThreadGroupCountZ);
                if (da.ThreadGroupCountX && da.ThreadGroupCountY && da.ThreadGroupCountZ)
                    Dispatch(da.ThreadGroupCountX, da.ThreadGroupCountY, da.ThreadGroupCountZ);
                continue;
            }
            if (!QueueIndirectCompute(sig, args, offset)) {
                ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect(DISPATCH) on a lowered RayQuery "
                         "pipeline: group count capture failed, dispatch SKIPPED\n");
                return;
            }
        }
        return;
    }
    if (!ours) {
        WorkBarrier();
        FWD(ExecuteIndirect(sig, maxCount, args, argOffset, countBuf, countOffset));
        return;
    }

    if (countBuf) {
        ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect(DISPATCH_RAYS): a count buffer is not "
                 "supported yet, dispatch SKIPPED\n");
        return;
    }
    if (!args) {
        ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect(DISPATCH_RAYS): null argument buffer\n");
        return;
    }

    // Can the CPU see the arguments at all? A DEFAULT heap means they are
    // produced on the GPU and do not exist yet, which is Unreal's case and needs
    // the command list split.
    D3D12_HEAP_PROPERTIES heap{};
    D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_NONE;
    const bool cpuVisible =
        SUCCEEDED(args->GetHeapProperties(&heap, &heapFlags)) &&
        (heap.Type == D3D12_HEAP_TYPE_UPLOAD || heap.Type == D3D12_HEAP_TYPE_READBACK);

    if (!cpuVisible) {
        if (maxCount != 1) {
            ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect(DISPATCH_RAYS): MaxCommandCount=%u with a "
                     "GPU-written argument buffer is not supported, dispatch SKIPPED\n", maxCount);
            return;
        }
        if (!QueueSplit(args, argOffset)) {
            ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect(DISPATCH_RAYS): split failed, "
                     "dispatch SKIPPED\n");
        }
        return;
    }

    const UINT stride = ours->ByteStride() ? ours->ByteStride()
                                           : (UINT)sizeof(D3D12_DISPATCH_RAYS_DESC);
    for (UINT i = 0; i < maxCount; ++i) {
        D3D12_DISPATCH_RAYS_DESC desc{};
        uint8_t* p = nullptr;
        const UINT64 offset = argOffset + (UINT64)i * stride;
        D3D12_RANGE readRange{ (SIZE_T)offset, (SIZE_T)(offset + sizeof(desc)) };
        if (FAILED(args->Map(0, &readRange, (void**)&p)) || !p) {
            ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect(DISPATCH_RAYS): could not map the "
                     "argument buffer, dispatch SKIPPED\n");
            return;
        }
        std::memcpy(&desc, p + offset, sizeof(desc));
        D3D12_RANGE noWrite{ 0, 0 };
        args->Unmap(0, &noWrite);

        static LONG once = 0;
        if (InterlockedCompareExchange(&once, 1, 0) == 0)
            ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect(DISPATCH_RAYS) -> direct DispatchRays "
                     "%ux%ux%u, read from a CPU-visible argument buffer at record time\n",
                     desc.Width, desc.Height, desc.Depth);

        // Through the shim's own DispatchRays, so a GeometryIndex() pipeline
        // gets its table; forwarding drew it without one until 0.50.0.
        if (desc.Width && desc.Height && desc.Depth) DispatchRays(&desc);
    }
}

void STDMETHODCALLTYPE Dxr11CommandList::AtomicCopyBufferUINT(ID3D12Resource* d, UINT64 dof, ID3D12Resource* s, UINT64 sof, UINT n, ID3D12Resource* const* dep, const D3D12_SUBRESOURCE_RANGE_UINT64* ranges) { WorkBarrier(); FWD(AtomicCopyBufferUINT(d, dof, s, sof, n, dep, ranges)); }
void STDMETHODCALLTYPE Dxr11CommandList::AtomicCopyBufferUINT64(ID3D12Resource* d, UINT64 dof, ID3D12Resource* s, UINT64 sof, UINT n, ID3D12Resource* const* dep, const D3D12_SUBRESOURCE_RANGE_UINT64* ranges) { WorkBarrier(); FWD(AtomicCopyBufferUINT64(d, dof, s, sof, n, dep, ranges)); }
void STDMETHODCALLTYPE Dxr11CommandList::OMSetDepthBounds(FLOAT a, FLOAT b) {
    m_gfx.hasDepthBounds = true; m_gfx.depthMin = a; m_gfx.depthMax = b;
    FWD(OMSetDepthBounds(a, b));
}
void STDMETHODCALLTYPE Dxr11CommandList::SetSamplePositions(UINT a, UINT b, D3D12_SAMPLE_POSITION* p) { FWD(SetSamplePositions(a, b, p)); }
void STDMETHODCALLTYPE Dxr11CommandList::ResolveSubresourceRegion(ID3D12Resource* d, UINT ds, UINT x, UINT y, ID3D12Resource* s, UINT ss, D3D12_RECT* r, DXGI_FORMAT f, D3D12_RESOLVE_MODE m) { WorkBarrier(); FWD(ResolveSubresourceRegion(d, ds, x, y, s, ss, r, f, m)); }
void STDMETHODCALLTYPE Dxr11CommandList::SetViewInstanceMask(UINT m) {
    m_gfx.hasViewInstanceMask = true; m_gfx.viewInstanceMask = m;
    FWD(SetViewInstanceMask(m));
}
void STDMETHODCALLTYPE Dxr11CommandList::WriteBufferImmediate(UINT c, const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER* p, const D3D12_WRITEBUFFERIMMEDIATE_MODE* m) { WorkBarrier(); FWD(WriteBufferImmediate(c, p, m)); }
void STDMETHODCALLTYPE Dxr11CommandList::SetProtectedResourceSession(ID3D12ProtectedResourceSession* s) { FWD(SetProtectedResourceSession(s)); }
void STDMETHODCALLTYPE Dxr11CommandList::BeginRenderPass(UINT n, const D3D12_RENDER_PASS_RENDER_TARGET_DESC* rt, const D3D12_RENDER_PASS_DEPTH_STENCIL_DESC* ds, D3D12_RENDER_PASS_FLAGS f) { WorkBarrier(); FWD(BeginRenderPass(n, rt, ds, f)); }
void STDMETHODCALLTYPE Dxr11CommandList::EndRenderPass() { WorkBarrier(); FWD(EndRenderPass()); }
void STDMETHODCALLTYPE Dxr11CommandList::InitializeMetaCommand(ID3D12MetaCommand* m, const void* d, SIZE_T s) { WorkBarrier(); FWD(InitializeMetaCommand(m, d, s)); }
void STDMETHODCALLTYPE Dxr11CommandList::ExecuteMetaCommand(ID3D12MetaCommand* m, const void* d, SIZE_T s) { WorkBarrier(); FWD(ExecuteMetaCommand(m, d, s)); }
void STDMETHODCALLTYPE Dxr11CommandList::BuildRaytracingAccelerationStructure(const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC* d, UINT n, const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC* p) {
    WorkBarrier();
    // Bottom-level geometry descriptions arrive as CPU memory, so the geometry
    // type of every structure can be learned here for nothing. The shader
    // table needs it: a record has to match the geometry that resolves to it.
    astrack::NoteBuild(d);
    if (d && d->Inputs.Type == D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL)
        CaptureInstances(d);
    // Every bottom-level geometry gets NO_DUPLICATE_ANYHIT_INVOCATION, the
    // same as in the prebuild query; see astrack::NoDuplicateAnyHit.
    if (d) {
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in2;
        std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geoms;
        const auto* in = astrack::NoDuplicateAnyHit(&d->Inputs, &in2, &geoms);
        if (in != &d->Inputs) {
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d2 = *d;
            d2.Inputs = *in;
            FWD(BuildRaytracingAccelerationStructure(&d2, n, p));
            return;
        }
    }
    FWD(BuildRaytracingAccelerationStructure(d, n, p));
    if (!d || d->Inputs.Type != D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL) return;
    // GPU-written instances are saved, verbatim, so the shim's copy of this
    // exact build can be made later, by a pipeline created after it; the CPU
    // keeps the ones it can see (CaptureInstances). And while a variant
    // pipeline needs it, the copy itself, built here from the instance
    // buffer the application just built from. See proxy/shim_scene.h.
    shimscene::NoteBuild(d->DestAccelerationStructureData);
    const restrack::Found src = restrack::Find(d->Inputs.InstanceDescs);
    const bool cpuVisible = src.resource &&
        (src.heap == D3D12_HEAP_TYPE_UPLOAD || src.heap == D3D12_HEAP_TYPE_READBACK);
    ID3D12Device5* dev = RealDevice();
    bool replaced = false;
    if (!cpuVisible && dev && d->Inputs.NumDescs) {
        std::string why;
        replaced = true;
        ID3D12Resource* rb = nullptr;
        if (!shimscene::Save(m_real, dev, *d, this, &rb, &why)) {
            static LONG k = 0;
            if (InterlockedIncrement(&k) <= 8)
                ProxyLog("[dxr-tier-11-proxy-log] top-level AS: instances not saved: %s\n",
                         why.c_str());
        }
        // Every build's instances, readable once it has run: read a
        // submission late, or at a split on demand (astrack::BringToBuild).
        if (rb) {
            astrack::NotePendingInstances(d->DestAccelerationStructureData, rb,
                                          d->Inputs.NumDescs, this);
            rb->Release();
        }
    }
    if (shimscene::Active()) {
        std::string why;
        replaced = true;
        if (!dev || !shimscene::Record(m_real, dev, *d, this, &why)) {
            static LONG k = 0;
            if (InterlockedIncrement(&k) <= 8)
                ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex(): scene copy not built: %s\n",
                         why.empty() ? "no device" : why.c_str());
        }
    }
    if (replaced) RestoreComputeAfterCapture();
}
void STDMETHODCALLTYPE Dxr11CommandList::EmitRaytracingAccelerationStructurePostbuildInfo(const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC* d, UINT n, const D3D12_GPU_VIRTUAL_ADDRESS* a) { WorkBarrier(); FWD(EmitRaytracingAccelerationStructurePostbuildInfo(d, n, a)); }
// A copy makes a structure the shim did not see built: what it is has to be
// followed, or an instance on a compacted structure is misread (0.53.0).
void STDMETHODCALLTYPE Dxr11CommandList::CopyRaytracingAccelerationStructure(D3D12_GPU_VIRTUAL_ADDRESS d, D3D12_GPU_VIRTUAL_ADDRESS s, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE m) {
    WorkBarrier();
    astrack::NoteCopy(d, s, m);
    const bool deser = m == D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_DESERIALIZE;
    // A deserialized structure may be a top-level one: a new build of it,
    // whose instances the decode gives (0.61.0).
    if (deser)
        shimscene::NoteBuild(d);
    else if (m != D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_SERIALIZE &&
             m != D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_VISUALIZATION_DECODE_FOR_TOOLS)
        shimscene::NoteCopy(d, s, m == D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_CLONE ||
                                  m == D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT);
    FWD(CopyRaytracingAccelerationStructure(d, s, m));
    // What it holds, asked of the driver once it has run (proxy/as_decode.h).
    if (deser) asdecode::Note(m_real, RealDevice(), d, this, (UINT)m_segments.size());
}
void STDMETHODCALLTYPE Dxr11CommandList::SetPipelineState1(ID3D12StateObject* s) {
    if (m_bindings.stateObject) m_bindings.stateObject->Release();
    m_bindings.stateObject = s;
    if (s) s->AddRef();
    m_lastBoundStateObject = true;
    FWD(SetPipelineState1(s));
}
namespace {
// The compute root arguments as bound, for gidx.
std::vector<gidx::BoundRoot> RootsOf(const Dxr11Bindings& bb) {
    std::vector<gidx::BoundRoot> roots(Dxr11Bindings::kMaxRootParams);
    for (UINT i = 0; i < Dxr11Bindings::kMaxRootParams; ++i) {
        const auto& r = bb.roots[i];
        if (r.kind == Dxr11RootParam::SRV) roots[i].srv = r.address;
        if (r.kind == Dxr11RootParam::CBV) roots[i].cbv = r.address;
        if (r.kind == Dxr11RootParam::Table) roots[i].table = r.table.ptr;
        if (r.kind == Dxr11RootParam::Constants) {
            roots[i].constants = r.constants.data();
            roots[i].numConstants = (UINT)r.constants.size();
        }
    }
    return roots;
}
}  // namespace

bool Dxr11CommandList::ResolveBoundScenes(const gidx::Scenes& sc,
                                          std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* out,
                                          std::string* why, const Dxr11Bindings* with,
                                          const gidx::LocalRecord* local, bool* needsLocal,
                                          std::vector<std::pair<UINT, D3D12_GPU_VIRTUAL_ADDRESS>>* keys) {
    const Dxr11Bindings& bb = with ? *with : m_bindings;
    return gidx::ResolveScenes(sc, bb.rootSig, RootsOf(bb), bb.heaps.data(), (UINT)bb.heaps.size(),
                               out, why, local, needsLocal, keys);
}

namespace {
// How much of a raygen record is read: all of it, up to the largest local
// root arguments a record can carry, in whole words.
UINT RaygenRecordBytes(const D3D12_DISPATCH_RAYS_DESC& d) {
    return (UINT)((std::min)(d.RayGenerationShaderRecord.SizeInBytes, (UINT64)4096) & ~3ull);
}
bool ReadBackBytes(ID3D12Resource* rb, UINT bytes, std::vector<uint8_t>* out) {
    void* p = nullptr;
    D3D12_RANGE all{ 0, bytes };
    if (!rb || FAILED(rb->Map(0, &all, &p)) || !p) return false;
    out->assign(static_cast<uint8_t*>(p), static_cast<uint8_t*>(p) + bytes);
    D3D12_RANGE none{ 0, 0 };
    rb->Unmap(0, &none);
    return true;
}
}  // namespace

namespace {
// Range k of a dispatch's records: 0 the raygen record, 1 the miss table, 2
// the hit group table. A table is read whole, up to what one copy can move.
void RecordRange(const D3D12_DISPATCH_RAYS_DESC& d, int k, D3D12_GPU_VIRTUAL_ADDRESS* at, UINT* bytes) {
    if (k == 0) { *at = d.RayGenerationShaderRecord.StartAddress; *bytes = RaygenRecordBytes(d); return; }
    const auto& t = k == 1 ? d.MissShaderTable : d.HitGroupTable;
    *at = t.StartAddress;
    *bytes = (UINT)((std::min)(t.SizeInBytes, (UINT64)(16u << 20)) & ~3ull);
}
// 1 read from CPU-visible memory, 2 not (GPU memory, or not a tracked buffer).
int ReadRange(D3D12_GPU_VIRTUAL_ADDRESS at, UINT bytes, std::vector<uint8_t>* out) {
    const restrack::Found f = restrack::Find(at);
    if (!f.resource || (f.heap != D3D12_HEAP_TYPE_UPLOAD && f.heap != D3D12_HEAP_TYPE_READBACK))
        return 2;
    const UINT64 width = f.resource->GetDesc().Width;
    if (f.offset >= width) return 2;
    if (f.offset + bytes > width) bytes = (UINT)((width - f.offset) & ~3ull);
    uint8_t* p = nullptr;
    D3D12_RANGE rr{ (SIZE_T)f.offset, (SIZE_T)(f.offset + bytes) };
    if (FAILED(f.resource->Map(0, &rr, reinterpret_cast<void**>(&p))) || !p) return 2;
    out->assign(p + f.offset, p + f.offset + bytes);
    D3D12_RANGE none{ 0, 0 };
    f.resource->Unmap(0, &none);
    return 1;
}
}  // namespace

namespace {
// The TraceRay argument pairs a GeometryIndex() dispatch can use: the
// constants its arguments are computed from read as `b` binds them, and for
// a raygen's calls from its record when the CPU can read it (0.57.0).
std::vector<std::pair<UINT, UINT>> DispatchPairs(gidx::Info& gi, const Dxr11Bindings& b,
                                                 const D3D12_DISPATCH_RAYS_DESC& d) {
    if (targs::Literal(gi.args)) return gi.traceArgs;
    std::vector<uint8_t> rec;
    gidx::LocalRecord lr;
    const gidx::LocalRecord* raygen = nullptr;
    UINT recursion = 0;
    std::string why;
    if (RaygenRecordBytes(d) >= D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES &&
        gidx::PrepareRecordLocals(gi, b.stateObject, &recursion, &why) &&
        ReadRange(d.RayGenerationShaderRecord.StartAddress, RaygenRecordBytes(d), &rec) == 1 &&
        rec.size() >= D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES) {
        const gidx::RecordLocal* x = gidx::RecordLocalOf(gi, rec.data());
        if (x && x->why.empty() && x->desc) {
            lr.desc = x->desc;
            lr.record = rec.data();
            lr.size = (UINT)rec.size();
            raygen = &lr;
        }
    }
    return gidx::TracePairs(gi, b.rootSig, RootsOf(b), raygen);
}
}  // namespace

int Dxr11CommandList::ReadRecords(const D3D12_DISPATCH_RAYS_DESC& d, bool all,
                                  std::vector<uint8_t> out[3], std::string* why) {
    if (RaygenRecordBytes(d) < D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES) {
        *why = "the raygen record is shorter than a shader identifier";
        return 0;
    }
    int r = 1;
    for (int k = 0; k < (all ? 3 : 1); ++k) {
        D3D12_GPU_VIRTUAL_ADDRESS at = 0;
        UINT bytes = 0;
        RecordRange(d, k, &at, &bytes);
        if (bytes && ReadRange(at, bytes, &out[k]) == 2) r = 2;
    }
    return r;
}

void Dxr11CommandList::GlobalSel(gidx::Info& gi, const Dxr11Bindings& b, gidx::SceneSel* sel) {
    ScenesSel(gi.scenes, b, sel);
}

void Dxr11CommandList::ScenesSel(const gidx::Scenes& scenes, const Dxr11Bindings& b,
                                 gidx::SceneSel* sel) {
    *sel = gidx::SceneSel{};
    sel->valid = true;
    const auto slots = gidx::SceneSlots(scenes);
    sel->global.assign(slots.size(), {});
    sel->perRecord.assign(slots.size(), false);
    for (size_t j = 0; j < slots.size(); ++j) {
        std::vector<D3D12_GPU_VIRTUAL_ADDRESS> s;
        std::vector<std::pair<UINT, D3D12_GPU_VIRTUAL_ADDRESS>> keys;
        std::string w;
        bool needs = false;
        if (ResolveBoundScenes(slots[j], &s, &w, &b, nullptr, &needs, &keys)) {
            // A scene picked by key: every scene each key names (0.60.0;
            // until then refused).
            if (gidx::KeyedSlot(slots[j])) {
                sel->global[j].keyed = true;
                sel->global[j].keys = keys;
            } else if (s.size() == 1) {
                sel->global[j].scene = s[0];
            } else {
                sel->valid = false;
                sel->why = "a scene slot not picked by key resolves to several scenes";
                return;
            }
            continue;
        }
        if (needs) { sel->perRecord[j] = true; continue; }
        sel->valid = false;
        sel->why = w;
        return;
    }
    const std::vector<std::vector<gidx::SlotScenes>> none[3];
    gidx::BuildSel(sel->global, sel->perRecord, none, sel);
}

bool Dxr11CommandList::RecordScenes(gidx::Info& gi, const Dxr11Bindings& b,
                                    const D3D12_DISPATCH_RAYS_DESC& d, bool all,
                                    const std::vector<uint8_t> rec[3],
                                    std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* srvs, std::string* why,
                                    gidx::SceneSel* sel) {
    static const uint8_t kNull[D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES] = {};
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> scenes;
    std::set<std::string> seen;
    // One record: its signature, and the scenes it names. At a recursion
    // depth above 1 every record is lenient: a register one shader does not
    // declare is another shader's.
    auto one = [&](const uint8_t* r, UINT size, bool lenient) -> bool {
        if (size < D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES) {
            *why = "a record shorter than a shader identifier";
            return false;
        }
        if (!std::memcmp(r, kNull, sizeof(kNull))) return true;   // a null record runs nothing
        if (!seen.insert(std::string(reinterpret_cast<const char*>(r), size)).second) return true;
        const gidx::RecordLocal* rl = gidx::RecordLocalOf(gi, r);
        if (!rl) { *why = "a record whose identifier is not one of the pipeline's"; return false; }
        if (!rl->why.empty()) { *why = rl->why; return false; }
        gidx::LocalRecord lr;
        lr.desc = rl->desc;
        lr.record = r;
        lr.size = size;
        lr.lenient = lenient;
        std::vector<D3D12_GPU_VIRTUAL_ADDRESS> s;
        if (!ResolveBoundScenes(gi.scenes, &s, why, &b, &lr, nullptr)) return false;
        for (auto a : s)
            if (std::find(scenes.begin(), scenes.end(), a) == scenes.end()) scenes.push_back(a);
        return true;
    };
    if (!one(rec[0].data(), (UINT)rec[0].size(), all)) return false;
    for (int k = 1; all && k < 3; ++k) {
        const UINT64 size = rec[k].size();
        UINT64 stride = (k == 1 ? d.MissShaderTable : d.HitGroupTable).StrideInBytes;
        if (!stride || stride > size) stride = size;
        for (UINT64 off = 0; off + D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES <= size; off += stride)
            if (!one(rec[k].data() + off, (UINT)(std::min)(stride, size - off), true)) return false;
    }
    if (scenes.empty()) { *why = "no record names a scene"; return false; }
    *srvs = scenes;
    // Per record, the scene of every slot the global root signature leaves
    // to the records: a record carries its own (0.59.0), and with a keyed
    // slot the scene of each key (0.60.0).
    if (sel && sel->valid) {
        const auto slots = gidx::SceneSlots(gi.scenes);
        const size_t S = slots.size();
        bool any = false;
        for (size_t j = 0; j < S && j < sel->perRecord.size(); ++j) any = any || sel->perRecord[j];
        std::vector<std::vector<gidx::SlotScenes>> rows[3];
        for (int k = 0; any && k < (all ? 3 : 1); ++k) {
            const UINT64 size = rec[k].size();
            UINT64 stride = k == 0 ? size : (k == 1 ? d.MissShaderTable : d.HitGroupTable).StrideInBytes;
            if (!stride || stride > size) stride = size;
            for (UINT64 off = 0; stride && off + D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES <= size; off += stride) {
                const uint8_t* r = rec[k].data() + off;
                std::vector<gidx::SlotScenes> row(S);
                const gidx::RecordLocal* rl =
                    std::memcmp(r, kNull, sizeof(kNull)) ? gidx::RecordLocalOf(gi, r) : nullptr;
                if (rl && rl->why.empty() && rl->desc) {
                    gidx::LocalRecord lr;
                    lr.desc = rl->desc;
                    lr.record = r;
                    lr.size = (UINT)(std::min)(stride, size - off);
                    lr.lenient = true;
                    for (size_t j = 0; j < S; ++j) {
                        if (!sel->perRecord[j]) continue;
                        std::vector<D3D12_GPU_VIRTUAL_ADDRESS> s;
                        std::vector<std::pair<UINT, D3D12_GPU_VIRTUAL_ADDRESS>> keys;
                        std::string w;
                        if (!ResolveBoundScenes(slots[j], &s, &w, &b, &lr, nullptr, &keys)) {
                            sel->valid = false;
                            sel->why = w;
                            return true;
                        }
                        if (gidx::KeyedSlot(slots[j])) {
                            row[j].keyed = true;
                            row[j].keys = keys;
                        } else if (s.size() == 1) {
                            row[j].scene = s[0];
                        } else if (s.size() > 1) {
                            sel->valid = false;
                            sel->why = "a scene slot not picked by key resolves to several scenes";
                            return true;
                        }
                    }
                }
                rows[k].push_back(row);
            }
        }
        if (any) gidx::BuildSel(sel->global, sel->perRecord, rows, sel);
    }
    return true;
}

bool Dxr11CommandList::QueueLocalRays(gidx::Info& gi, const D3D12_DISPATCH_RAYS_DESC& d) {
    ID3D12Device5* dev = RealDevice();
    UINT recursion = 0;
    std::string why;
    if (!dev || !m_allocator || RaygenRecordBytes(d) < D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES ||
        !gidx::PrepareRecordLocals(gi, m_bindings.stateObject, &recursion, &why))
        return false;
    Dxr11PendingDispatch pend;
    // A copy of each range in GPU memory, recorded before the dispatch; the
    // CPU-visible ones are read at submit.
    for (int k = 0; k < (recursion != 1 ? 3 : 1); ++k) {
        D3D12_GPU_VIRTUAL_ADDRESS at = 0;
        UINT bytes = 0;
        RecordRange(d, k, &at, &bytes);
        std::vector<uint8_t> probe;
        if (!bytes || ReadRange(at, bytes, &probe) == 1) continue;
        if (!shimscene::CopyBytes(m_real, dev, at, bytes, &pend.giRecord[k], &pend.giRecordScratch[k], &why)) {
            ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex(): a shader record range could not be "
                     "copied (%s)\n", why.c_str());
            RestoreComputeAfterCapture();
            return false;
        }
    }
    RestoreComputeAfterCapture();
    pend.giScenesSet = true;
    pend.giLocal = true;
    pend.giSerial = astrack::SerialNow();
    pend.giDirect = true;
    pend.giDesc = d;
    pend.bindings = m_bindings;
    pend.bindings.Retain();
    m_openPendings.push_back(pend);
    static LONG once = 0;
    if (InterlockedCompareExchange(&once, 1, 0) == 0)
        ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex() dispatch deferred to submit: its scene "
                 "is in shader records in GPU memory\n");
    return true;
}

bool Dxr11CommandList::FillRecordsNow(ID3D12CommandQueue* queue, SubmitFn submit, HANDLE evt,
                                      const D3D12_DISPATCH_RAYS_DESC& d, bool all,
                                      std::vector<uint8_t> rec[3], std::string* why) {
    ID3D12Device5* dev = RealDevice();
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> al;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> cl;
    Microsoft::WRL::ComPtr<ID3D12Resource> rb[3], scratch[3];
    UINT sizes[3] = { 0, 0, 0 };
    bool any = false;
    for (int k = 0; k < (all ? 3 : 1); ++k) {
        D3D12_GPU_VIRTUAL_ADDRESS at = 0;
        UINT bytes = 0;
        RecordRange(d, k, &at, &bytes);
        if (!bytes || !rec[k].empty() || ReadRange(at, bytes, &rec[k]) == 1) continue;
        if (!cl && (!dev || FAILED(dev->CreateCommandAllocator(m_real->GetType(), IID_PPV_ARGS(&al))) ||
                    FAILED(dev->CreateCommandList(0, m_real->GetType(), al.Get(), nullptr,
                                                  IID_PPV_ARGS(&cl))))) {
            *why = "could not create a list to read the shader records";
            return false;
        }
        if (!shimscene::CopyBytes(cl.Get(), dev, at, bytes, &rb[k], &scratch[k], why)) return false;
        sizes[k] = bytes;
        any = true;
    }
    if (!any) return true;
    if (FAILED(cl->Close())) { *why = "could not close the record copy"; return false; }
    ID3D12CommandList* one[] = { cl.Get() };
    submit(queue, 1, one);
    ++m_fenceValue;
    queue->Signal(m_fence.Get(), m_fenceValue);
    if (m_fence->GetCompletedValue() < m_fenceValue) {
        m_fence->SetEventOnCompletion(m_fenceValue, evt);
        WaitForSingleObject(evt, INFINITE);
    }
    for (int k = 0; k < 3; ++k)
        if (sizes[k] && !ReadBackBytes(rb[k].Get(), sizes[k], &rec[k])) {
            *why = "could not read the record copy";
            return false;
        }
    static LONG once = 0;
    if (InterlockedCompareExchange(&once, 1, 0) == 0)
        ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex(): shader records in GPU memory with "
                 "GPU-written arguments, read at submit with one extra wait\n");
    return true;
}

// The scene a lowered RayQuery dispatch traces. Resolved, its table is built
// from that scene alone; otherwise from every live one, as before 0.49.0,
// which can refuse a dispatch two live scenes disagree about but never draws
// one wrong.
// The root arguments one command of an indirect draw set (0.123.0), read
// from the capture into the query part's bindings: a constants argument into
// its parameter's values, a root view's address. Then the scene resolved
// again through them: a scene the command's own arguments change from the
// one resolved when it was recorded is refused by name, since its build was
// taken then. DXR_TIER11_SPLITPOISON, for the suite: =43 no command's
// arguments set (the values bound before the ExecuteIndirect); =44 command
// 0's set for every command.
bool Dxr11CommandList::PatchRootArgs(Dxr11PendingDispatch& pend, Dxr11DrawPend& d) {
    if (SplitPoison() == 43 || !d.rootCap) return true;
    const UINT k = SplitPoison() == 44 ? 0 : (UINT)d.cmdIndex;
    const UINT n = Dxr11DrawPso::kRootArgsRecord;
    std::vector<UINT> rec(n, 0);
    void* mp = nullptr;
    D3D12_RANGE rr{ 4ull * n * k, 4ull * n * (k + 1) };
    if (FAILED(d.rootCap->Map(0, &rr, &mp)) || !mp) {
        RefuseDraw("the root arguments its command set could not be read");
        return false;
    }
    std::memcpy(rec.data(), static_cast<const char*>(mp) + rr.Begin, 4ull * n);
    D3D12_RANGE nw{ 0, 0 };
    d.rootCap->Unmap(0, &nw);
    if (!rec[0]) return true;   // the command ran nothing: its passes draw nothing either
    // The bindings of the compute parts, and the graphics state of the
    // draws a split issues at submit (a mesh split's part B or F, the pixel
    // stage's passes beside it), which set no root arguments of their own.
    std::vector<Dxr11RootParam*> sets = { pend.bindings.roots, d.gfx.roots };
    if (d.then) sets.push_back(d.then->gfx.roots);
    for (Dxr11RootParam* roots : sets) {
    UINT w = 4;
    for (const auto& a : d.rootArgs) {
        if (a.Type == D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT) {
            const UINT p = a.Constant.RootParameterIndex;
            if (p >= Dxr11Bindings::kMaxRootParams) return true;
            Dxr11RootParam& r = roots[p];
            const UINT end = a.Constant.DestOffsetIn32BitValues + a.Constant.Num32BitValuesToSet;
            if (r.kind != Dxr11RootParam::Constants) { r = Dxr11RootParam(); r.kind = Dxr11RootParam::Constants; }
            if (r.constants.size() < end) r.constants.resize(end, 0);
            std::memcpy(r.constants.data() + a.Constant.DestOffsetIn32BitValues, rec.data() + w,
                        4ull * a.Constant.Num32BitValuesToSet);
            w += a.Constant.Num32BitValuesToSet;
        } else if (a.Type == D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT_BUFFER_VIEW ||
                   a.Type == D3D12_INDIRECT_ARGUMENT_TYPE_SHADER_RESOURCE_VIEW ||
                   a.Type == D3D12_INDIRECT_ARGUMENT_TYPE_UNORDERED_ACCESS_VIEW) {
            // The three descs share the layout of their root parameter index.
            const UINT p = a.ConstantBufferView.RootParameterIndex;
            if (p >= Dxr11Bindings::kMaxRootParams) return true;
            Dxr11RootParam r;
            r.kind = a.Type == D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT_BUFFER_VIEW ? Dxr11RootParam::CBV
                   : a.Type == D3D12_INDIRECT_ARGUMENT_TYPE_SHADER_RESOURCE_VIEW ? Dxr11RootParam::SRV
                                                                                 : Dxr11RootParam::UAV;
            r.address = (D3D12_GPU_VIRTUAL_ADDRESS)rec[w] | ((D3D12_GPU_VIRTUAL_ADDRESS)rec[w + 1] << 32);
            roots[p] = r;
            w += 2;
        }
    }
    }
    if (!pend.rq) return true;
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> sc;
    std::string why;
    const Dxr11Bindings app = m_bindings;
    m_bindings = pend.bindings;
    const bool exact = ResolveBoundScenes(pend.rq->Scenes(), &sc, &why);
    m_bindings = app;
    if (!exact) sc.clear();
    if (exact != pend.rqExact || sc != pend.rqScenes) {
        RefuseDraw("a command of it sets root arguments that change the scene its RayQuery shader "
                   "traces (the next part of plan step 6)");
        return false;
    }
    return true;
}

bool Dxr11CommandList::RayQueryScenes(Dxr11RayQueryPso* rq,
                                      std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* out) {
    std::string why;
    if (ResolveBoundScenes(rq->Scenes(), out, &why)) {
        dstats::Add(dstats::kSceneResolved);
        return true;
    }
    out->clear();
    dstats::Add(dstats::kSceneUnresolved);
    static LONG n = 0;
    if (InterlockedIncrement(&n) <= 8)
        ProxyLog("[dxr-tier-11-proxy-log] lowered RayQuery dispatch: the scene it traces is not "
                 "resolved (%s); judged over every live scene\n", why.c_str());
    return false;
}

// A pipeline whose hit shaders read GeometryIndex() dispatches against the
// shim's copy of the hit group table, which carries each record's geometry
// index; see proxy/geom_index_so.h. A dispatch that copy cannot serve is NOT
// recorded, and says so: drawing it against the application's table would
// run hit shaders with no geometry index at all.
// Records one GeometryIndex() dispatch into `cl`: the shim's table, or the
// variant in the shim's own layout, or nothing, logged. `b` are the bindings
// the application left, `restore` gives them back after the shim's own
// passes. Shared by DispatchRays and by an indirect DispatchRays, CPU-visible
// or issued at submit (0.50.0; until then both drew against the
// application's table, without the geometry index).
static void DispatchGeometryIndex(ID3D12GraphicsCommandList4* cl, ID3D12Device5* dev,
                                  gidx::Info& gi, ID3D12StateObject* so,
                                  const std::vector<D3D12_GPU_VIRTUAL_ADDRESS>& srvs, bool exact,
                                  const gidx::SceneSel& sel,
                                  const std::vector<std::pair<UINT, UINT>>& pairs,
                                  const void* owner, const D3D12_DISPATCH_RAYS_DESC& d,
                                  const std::vector<ID3D12DescriptorHeap*>& heaps,
                                  const std::function<void()>& restore) {
    D3D12_DISPATCH_RAYS_DESC mine = d;
    std::string why;
    bool shared = false;
    if (!dev || !gidx::RecordTable(cl, dev, gi, pairs, d.HitGroupTable, &mine.HitGroupTable,
                                   srvs, exact, owner, &shared, &why)) {
        // A record several geometries reach: the shim's own layout, through
        // the variant pipeline and the shim's copy of the scene.
        std::string vwhy;
        std::shared_ptr<gidx::Variant> var;
        std::vector<ID3D12DescriptorHeap*> bind;
        if (dev && shared && gidx::EnsureVariant(dev, gi, so, sel.need, &var, &vwhy) &&
            gidx::RecordVariant(cl, dev, gi, *var, pairs, d, &mine, srvs, exact, sel, owner, heaps, &bind,
                                &vwhy)) {
            restore();
            // A variant in a table form, with no CBV/SRV/UAV heap bound: the
            // shim's own, for this dispatch (0.63.0).
            if (!bind.empty()) cl->SetDescriptorHeaps((UINT)bind.size(), bind.data());
            cl->SetPipelineState1(var->so.Get());
            cl->DispatchRays(&mine);
            cl->SetPipelineState1(so);
            if (!bind.empty() && !heaps.empty()) cl->SetDescriptorHeaps((UINT)heaps.size(), heaps.data());
            static LONG firstVariant = 0;
            if (InterlockedCompareExchange(&firstVariant, 1, 0) == 0)
                ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex(): first dispatch in the shim's own "
                         "layout (%s), %llu hit group records\n", why.c_str(),
                         (unsigned long long)(mine.HitGroupTable.SizeInBytes /
                                              mine.HitGroupTable.StrideInBytes));
            return;
        }
        if (shared) why += "; the shim's own layout could not serve it either: " + vwhy;
        static LONG n = 0;
        if (InterlockedIncrement(&n) <= 16)
            ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex() dispatch NOT DRAWN: %s\n",
                     why.empty() ? "no device" : why.c_str());
        restore();
        return;
    }
    restore();
    static LONG first = 0;
    if (InterlockedCompareExchange(&first, 1, 0) == 0)
        ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex(): first dispatch against the shim's "
                 "table, %llu records at stride %llu (the application's: stride %llu)\n",
                 (unsigned long long)(mine.HitGroupTable.SizeInBytes /
                                      mine.HitGroupTable.StrideInBytes),
                 (unsigned long long)mine.HitGroupTable.StrideInBytes,
                 (unsigned long long)d.HitGroupTable.StrideInBytes);
    cl->DispatchRays(&mine);
}

// The scene a GeometryIndex() dispatch traces: resolved through the bound
// root signature when every TraceRay's scene can be, root SRV, descriptor
// table or heap index. Otherwise every live scene, which can refuse a layout
// that was fine but never draws wrong. (Until 0.48.0 a bound root SRV that
// was a known scene counted as THE scene; wrong when the shader traces
// another one, a heap-indexed one say, beside it.)
bool Dxr11CommandList::GeometryIndexScenes(gidx::Info& gi,
                                           std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* srvs,
                                           const D3D12_DISPATCH_RAYS_DESC* d, bool* defer,
                                           gidx::SceneSel* sel) {
    std::string swhy;
    bool needsLocal = false;
    if (defer) *defer = false;
    if (sel) GlobalSel(gi, m_bindings, sel);
    if (ResolveBoundScenes(gi.scenes, srvs, &swhy, nullptr, nullptr, &needsLocal)) return true;
    // Not in the global root signature: the records' local ones, read now
    // when they are in CPU-visible memory, else at submit. The raygen's
    // (0.55.0), and at a recursion depth above 1 every miss and hit group
    // record too, whose shaders can trace (0.56.0).
    UINT recursion = 0;
    if (needsLocal && gidx::PrepareRecordLocals(gi, m_bindings.stateObject, &recursion, &swhy)) {
        const bool all = recursion != 1;
        std::vector<uint8_t> rec[3];
        const int k = d ? ReadRecords(*d, all, rec, &swhy) : 2;
        if (k == 1 && RecordScenes(gi, m_bindings, *d, all, rec, srvs, &swhy, sel)) return true;
        if (k == 2 && defer) {
            *defer = true;
            srvs->clear();
            return false;
        }
    }
    srvs->clear();
    static LONG n = 0;
    if (InterlockedIncrement(&n) <= 4)
        ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex(): the scene this dispatch traces is not "
                 "resolved (%s); judged over every live scene\n", swhy.c_str());
    return false;
}

// A pipeline whose raygen uses RayQuery (0.81.0, proxy/rg_query.h): drawn
// through the shim's tables, or not at all, logged. Shared by DispatchRays and
// by an indirect one issued at submit, on `cl`.
void Dxr11CommandList::DispatchRaygenQuery(ID3D12GraphicsCommandList4* cl, const rgq::Info& info,
                                           const Dxr11Bindings& b, const D3D12_DISPATCH_RAYS_DESC& d,
                                           const void* owner, const std::function<void()>& restore) {
    std::string why;
    // Reaching no hosted shader (0.82.0: none is a closest-hit or miss, and
    // the raygen is another one): the application's own dispatch.
    if (rgq::Untouched(info, d)) { cl->DispatchRays(&d); return; }
    if (gidx::Get(b.stateObject)) {
        why = "GeometryIndex() in the hit shaders of a pipeline with a RayQuery DXR shader";
    } else {
        std::vector<gidx::SceneSel> sels(info.hosted.size());
        for (size_t k = 0; k < sels.size(); ++k) ScenesSel(info.hosted[k].scenes, b, &sels[k]);
        if (rgq::Dispatch(cl, RealDevice(), info, d, sels, owner, restore, &why)) {
            dstats::Add(dstats::kRgqDrawn);
            return;
        }
    }
    dstats::Add(dstats::kRgqNotDrawn);
    static LONG n = 0;
    if (InterlockedIncrement(&n) <= 16)
        ProxyLog("[dxr-tier-11-proxy-log] RayQuery DXR shader dispatch NOT DRAWN: %s\n", why.c_str());
}

void STDMETHODCALLTYPE Dxr11CommandList::DispatchRays(const D3D12_DISPATCH_RAYS_DESC* d) {
    WorkBarrier();
    if (d)
        if (std::shared_ptr<rgq::Info> rq = rgq::Get(m_bindings.stateObject)) {
            if (QueueStaleRaygenQuery(*rq, *d)) return;
            DispatchRaygenQuery(m_real, *rq, m_bindings, *d, this, [this] { RestoreComputeAfterCapture(); });
            return;
        }
    std::shared_ptr<gidx::Info> gi = d ? gidx::Get(m_bindings.stateObject) : nullptr;
    if (!gi) { FWD(DispatchRays(d)); return; }
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> srvs;
    bool defer = false;
    gidx::SceneSel sel;
    const bool exact = GeometryIndexScenes(*gi, &srvs, d, &defer, &sel);
    // Its scene in its raygen record, in GPU memory: read at submit (0.55.0).
    if (defer && QueueLocalRays(*gi, *d)) return;
    // Its scene not read from its latest build: at submit that build has run
    // and is read exactly, as a RayQuery dispatch has been since 0.52.0.
    // Until 0.54.0 the variant drew it from the GPU copy without knowing
    // which bottom-level structures the instances point at, so one of
    // unknown geometry (deserialized) spilled into the next instance's
    // records, silently.
    if (exact && !astrack::Current(srvs) && QueueStaleRays(*d, srvs, sel)) return;
    // An instance on a deserialized structure still being decoded (0.61.0).
    if (exact && asdecode::Pending() && astrack::AwaitsDecode(srvs) &&
        QueueStaleRays(*d, srvs, sel))
        return;
    DispatchGeometryIndex(m_real, RealDevice(), *gi, m_bindings.stateObject, srvs, exact, sel,
                          DispatchPairs(*gi, m_bindings, *d), this, *d, m_bindings.heaps,
                          [this] { RestoreComputeAfterCapture(); });
}

// DXR_TIER11_RGQ_NODEFER=1: refuse at record time, as before 0.112.0 (the
// sensitivity check of the deferral).
static bool RaygenQueryStalePoison() {
    static const bool p = [] {
        char b[4] = {};
        return GetEnvironmentVariableA("DXR_TIER11_RGQ_NODEFER", b, sizeof(b)) && b[0] == '1';
    }();
    return p;
}

// Until 0.112.0 such a dispatch was refused at record time whenever its
// scene's instances are written on the GPU and their read, a submission
// late, had not landed yet: nothing drawn, logged once among many lines,
// counted nowhere. Whether it had landed was timing, so `gitest --rgquery
// --gpuinst` lost whole layouts in some full suite runs and none alone.
bool Dxr11CommandList::QueueStaleRaygenQuery(const rgq::Info& info, const D3D12_DISPATCH_RAYS_DESC& d) {
    if (rgq::Untouched(info, d) || gidx::Get(m_bindings.stateObject)) return false;
    if (RaygenQueryStalePoison()) return false;
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> scenes;
    for (const auto& h : info.hosted) {
        gidx::SceneSel sel;
        ScenesSel(h.scenes, m_bindings, &sel);
        if (!sel.valid) return false;   // refused by name at the dispatch
        for (auto a : sel.scenes)
            if (a && std::find(scenes.begin(), scenes.end(), a) == scenes.end()) scenes.push_back(a);
    }
    // The same test rgq::Dispatch refuses on.
    bool stale = false;
    for (auto a : scenes) {
        std::vector<D3D12_RAYTRACING_INSTANCE_DESC> descs;
        std::vector<astrack::TlasInfo::Row> rows;
        const UINT64 b = astrack::LatestBuild(a);
        if (b && astrack::InstancesAt(a, b, &descs, &rows)) continue;
        if (!astrack::Current({ a }) || !astrack::Rows(a, &rows)) stale = true;
    }
    if (!stale || !RealDevice() || !m_allocator) return false;
    Dxr11PendingDispatch pend;
    for (auto a : scenes) {
        const UINT64 b = astrack::LatestBuild(a);
        if (!b) return false;   // never seen being built: refused by name at the dispatch
        pend.rgqScenes.push_back(a);
        pend.rgqBuilds.push_back(b);
    }
    pend.giDirect = true;
    pend.giDesc = d;
    pend.bindings = m_bindings;
    pend.bindings.Retain();
    m_openPendings.push_back(pend);
    static LONG once = 0;
    if (InterlockedCompareExchange(&once, 1, 0) == 0)
        ProxyLog("[dxr-tier-11-proxy-log] RayQuery DXR shader dispatch deferred to submit: a "
                 "scene its queries trace is not read from its latest build yet\n");
    return true;
}

bool Dxr11CommandList::QueueStaleRays(const D3D12_DISPATCH_RAYS_DESC& d,
                                      const std::vector<D3D12_GPU_VIRTUAL_ADDRESS>& scenes,
                                      const gidx::SceneSel& sel) {
    if (!RealDevice() || !m_allocator || scenes.empty()) return false;
    Dxr11PendingDispatch pend;
    pend.giScenesSet = true;
    pend.giExact = true;
    pend.giScenes = scenes;
    pend.giSel = sel;
    for (auto a : scenes) {
        pend.giBuilds.push_back(astrack::LatestBuild(a));
        if (!pend.giBuilds.back()) return false;   // never seen being built
    }
    pend.giDirect = true;
    pend.giDesc = d;
    pend.bindings = m_bindings;
    pend.bindings.Retain();
    m_openPendings.push_back(pend);
    static LONG once = 0;
    if (InterlockedCompareExchange(&once, 1, 0) == 0)
        ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex() dispatch deferred to submit: its "
                 "scene's latest build is not read yet\n");
    return true;
}

// --- ID3D12GraphicsCommandList5 / 6 -----------------------------------------
// Only reachable when QueryInterface handed the interface out, which it does
// only when the corresponding pointer exists. The null checks are belt and
// braces.

void STDMETHODCALLTYPE Dxr11CommandList::RSSetShadingRate(D3D12_SHADING_RATE r, const D3D12_SHADING_RATE_COMBINER* c) {
    if (m_real5) m_real5->RSSetShadingRate(r, c);
}
void STDMETHODCALLTYPE Dxr11CommandList::RSSetShadingRateImage(ID3D12Resource* img) {
    if (m_real5) m_real5->RSSetShadingRateImage(img);
}
void STDMETHODCALLTYPE Dxr11CommandList::DispatchMesh(UINT x, UINT y, UINT z) { WorkBarrier();
    if (m_drawPso && m_drawPso->mesh) return DispatchMeshSplit(x, y, z);   // 0.104.0
    if (m_drawPso && m_drawPso->meshDraw) return DrawSplitMesh(x, y, z);   // 0.108.0
    if (m_real6) m_real6->DispatchMesh(x, y, z);
}

// --- splitting ---------------------------------------------------------------

ID3D12Device5* Dxr11CommandList::RealDevice() {
    if (!m_device) {
        // Ask the REAL list, so this never re-enters the device wrapper.
        m_real->GetDevice(__uuidof(ID3D12Device5), (void**)m_device.GetAddressOf());
    }
    return m_device.Get();
}

void Dxr11CommandList::CaptureInstances(
        const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC* desc) {
    const auto& in = desc->Inputs;
    // Whatever the previous build of this structure was, it is not this one.
    astrack::DropSnapshot(desc->DestAccelerationStructureData);
    if (!in.NumDescs) {
        astrack::NoteEmpty(desc->DestAccelerationStructureData);
        return;
    }
    if (!in.InstanceDescs) return;

    if (in.DescsLayout != D3D12_ELEMENTS_LAYOUT_ARRAY) {
        static LONG once = 0;
        if (InterlockedCompareExchange(&once, 1, 0) == 0)
            ProxyLog("[dxr-tier-11-proxy-log] top-level AS: ARRAY_OF_POINTERS instance "
                     "descriptions are not read (each pointer is itself a GPU "
                     "address, needing a second dependent copy).\n");
        return;
    }

    // Upload-heap descriptions are read in place, at record time, for free. The
    // heap type was recorded when the resource was created, so deciding this
    // calls into nothing that may since have been freed.
    const restrack::Found src = restrack::Find(in.InstanceDescs);
    const bool cheap = src.resource &&
        (src.heap == D3D12_HEAP_TYPE_UPLOAD || src.heap == D3D12_HEAP_TYPE_READBACK);

    // Produced on the GPU: every build's are read back by the save pass
    // right after it (BuildRaytracingAccelerationStructure, 0.52.0). Until
    // then they were copied out here every 8 builds, so what was known could
    // be an older build's.
    if (!cheap) return;
    if (!astrack::WantInstances(desc->DestAccelerationStructureData, in.NumDescs, cheap))
        return;

    if (cheap) {
        const UINT64 bytes =
            static_cast<UINT64>(in.NumDescs) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
        uint8_t* p = nullptr;
        D3D12_RANGE readRange{ static_cast<SIZE_T>(src.offset),
                               static_cast<SIZE_T>(src.offset + bytes) };
        if (SUCCEEDED(src.resource->Map(0, &readRange, (void**)&p)) && p) {
            astrack::NoteInstances(
                desc->DestAccelerationStructureData,
                reinterpret_cast<const D3D12_RAYTRACING_INSTANCE_DESC*>(p + src.offset),
                in.NumDescs);
            D3D12_RANGE noWrite{ 0, 0 };
            src.resource->Unmap(0, &noWrite);
        }
        return;
    }

}

void Dxr11CommandList::RestoreComputeAfterCapture() {
    // A capture replaced the compute root signature, which clears every root
    // parameter, and the pipeline. Give the application both back, the
    // pipeline it bound LAST last, since a state object and a pipeline state
    // replace each other.
    m_bindings.Replay(m_real);
    if (m_lastBoundStateObject) {
        if (m_bindings.stateObject) m_real->SetPipelineState1(m_bindings.stateObject);
    } else if (m_gfx.pso) {
        m_real->SetPipelineState(m_gfx.pso);
    }
}

bool Dxr11CommandList::QueueSplit(ID3D12Resource* args, UINT64 argOffset) {
    ID3D12Device5* dev = RealDevice();
    if (!dev || !m_allocator) {
        ProxyLog("[dxr-tier-11-proxy-log] split: no device or allocator (was Reset called?)\n");
        return false;
    }

    // Somewhere to put the arguments once the GPU has produced them.
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = sizeof(D3D12_DISPATCH_RAYS_DESC);
    rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_UNKNOWN; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    Microsoft::WRL::ComPtr<ID3D12Resource> readback;
    if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)))) {
        ProxyLog("[dxr-tier-11-proxy-log] split: could not create the readback buffer\n");
        return false;
    }

    // The barriers are NOT optional. D3D12 requires the argument buffer to be in
    // INDIRECT_ARGUMENT state at an ExecuteIndirect, and whatever wrote it needs
    // an execution dependency before this read. Without them the copy returns
    // stale contents, which showed up as dimensions of 0x0x0.
    D3D12_RESOURCE_BARRIER toCopy{};
    toCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    toCopy.Transition.pResource = args;
    toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    toCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    m_real->ResourceBarrier(1, &toCopy);

    m_real->CopyBufferRegion(readback.Get(), 0, args, argOffset, sizeof(D3D12_DISPATCH_RAYS_DESC));

    D3D12_RESOURCE_BARRIER back = toCopy;
    back.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    back.Transition.StateAfter = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    m_real->ResourceBarrier(1, &back);

    // Queue it, but do NOT close the segment yet. If the next thing the
    // application records is another indirect ray dispatch, both land in this
    // same segment and share a single sync.
    Dxr11PendingDispatch pend;
    pend.readback = readback;
    pend.bindings = m_bindings;
    pend.bindings.Retain();
    if (std::shared_ptr<gidx::Info> gi = gidx::Get(m_bindings.stateObject)) {
        pend.giScenesSet = true;
        pend.giExact = GeometryIndexScenes(*gi, &pend.giScenes, nullptr, &pend.giLocal, &pend.giSel);
        pend.giSerial = astrack::SerialNow();
        for (auto a : pend.giScenes) pend.giBuilds.push_back(astrack::LatestBuild(a));
    }
    m_openPendings.push_back(pend);
    return true;
}

bool Dxr11CommandList::QueueIndirectCompute(ID3D12CommandSignature* sig,
                                            ID3D12Resource* args, UINT64 argOffset) {
    ID3D12Device5* dev = RealDevice();
    if (!dev || !m_allocator) {
        ProxyLog("[dxr-tier-11-proxy-log] split: no device or allocator (was Reset called?)\n");
        return false;
    }
    groupcount::Capture cap;
    std::string why;
    if (!groupcount::Record(m_real, dev, sig, args, argOffset, &cap, &why)) {
        ProxyLog("[dxr-tier-11-proxy-log] group count capture: %s\n", why.c_str());
        return false;
    }
    // The capture replaced the compute root signature, which clears every root
    // parameter, and the pipeline state. Give the application both back, since
    // it may record more work into this segment before the split closes.
    RestoreComputeAfterCapture();

    // Queued like an indirect DispatchRays: consecutive ones share a segment
    // and one sync.
    Dxr11PendingDispatch pend;
    pend.readback = cap.readback;
    pend.counts = cap.counts;
    pend.rq = m_rqPso;
    pend.rqRef = static_cast<ID3D12PipelineState*>(m_rqPso);
    // Resolved now, from the bindings as recorded; judged at submit, from the
    // builds that are the latest now.
    if (m_rqPso) pend.rqExact = RayQueryScenes(m_rqPso, &pend.rqScenes);
    if (pend.rqExact) ScenesSel(m_rqPso->Scenes(), m_bindings, &pend.rqSel);
    for (auto a : pend.rqScenes) pend.rqBuilds.push_back(astrack::LatestBuild(a));
    // Split at its query (0.84.0): A, Q and B all issued at submit, once the
    // group counts are read back, since the scratch buffer's size and header
    // need them.
    pend.rqSplit = m_rqPso && m_rqPso->Split();
    pend.bindings = m_bindings;
    pend.bindings.Retain();
    m_openPendings.push_back(pend);
    return true;
}

// A direct Dispatch of a lowered pipeline whose scene is not read from its
// latest build: queued like an indirect one, so at submit that build has run
// and its instances can be read (0.52.0).
// A direct dispatch of a split pipeline in a loop (0.88.0): queued like an
// indirect one, its group counts known, and drawn at submit in rounds.
bool Dxr11CommandList::QueueSplitLoop(UINT x, UINT y, UINT z) {
    if (!RealDevice() || !m_allocator || !m_rqPso) return false;
    Dxr11PendingDispatch pend;
    pend.rq = m_rqPso;
    pend.rqRef = static_cast<ID3D12PipelineState*>(m_rqPso);
    pend.rqExact = RayQueryScenes(m_rqPso, &pend.rqScenes);
    if (pend.rqExact) ScenesSel(m_rqPso->Scenes(), m_bindings, &pend.rqSel);
    for (auto a : pend.rqScenes) {
        pend.rqBuilds.push_back(astrack::LatestBuild(a));
        if (!pend.rqBuilds.back()) return false;   // never seen being built
    }
    pend.rqDirect = true;
    pend.rqGroups[0] = x; pend.rqGroups[1] = y; pend.rqGroups[2] = z;
    pend.rqSplit = true;
    pend.bindings = m_bindings;
    pend.bindings.Retain();
    m_openPendings.push_back(pend);
    return true;
}

bool Dxr11CommandList::QueueStaleCompute(UINT x, UINT y, UINT z,
                                         const std::vector<D3D12_GPU_VIRTUAL_ADDRESS>& scenes) {
    if (!RealDevice() || !m_allocator || !m_rqPso) return false;
    Dxr11PendingDispatch pend;
    pend.rq = m_rqPso;
    pend.rqRef = static_cast<ID3D12PipelineState*>(m_rqPso);
    pend.rqExact = true;
    pend.rqScenes = scenes;
    ScenesSel(m_rqPso->Scenes(), m_bindings, &pend.rqSel);
    for (auto a : scenes) pend.rqBuilds.push_back(astrack::LatestBuild(a));
    for (auto b : pend.rqBuilds)
        if (!b) return false;   // never seen being built
    pend.rqDirect = true;
    pend.rqGroups[0] = x; pend.rqGroups[1] = y; pend.rqGroups[2] = z;
    pend.bindings = m_bindings;
    pend.bindings.Retain();
    m_openPendings.push_back(pend);
    static LONG once = 0;
    if (InterlockedCompareExchange(&once, 1, 0) == 0)
        ProxyLog("[dxr-tier-11-proxy-log] lowered RayQuery dispatch deferred to submit: its "
                 "scene's latest build is not read yet\n");
    return true;
}

void Dxr11CommandList::FlushQueuedSplit() {
    if (m_openPendings.empty()) return;
    ID3D12Device5* dev = RealDevice();
    if (!dev || !m_allocator) return;

    // An application query open across the cut (0.103.0): ended here, begun
    // again in the continuation, the parts added when it is resolved.
    SuspendQueries(m_real);
    if (FAILED(m_real->Close())) {
        ProxyLog("[dxr-tier-11-proxy-log] split: Close failed on the segment\n");
        return;
    }

    Dxr11Segment seg;
    seg.list = m_real;                    // keeps its reference
    seg.pendings.swap(m_openPendings);
    m_segments.push_back(seg);

    // Open the continuation on the SAME allocator. Legal because the previous
    // list is closed; only one list per allocator may be recording at a time.
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> next;
    if (FAILED(dev->CreateCommandList(0, m_real->GetType(), m_allocator.Get(), nullptr,
                                      IID_PPV_ARGS(&next)))) {
        ProxyLog("[dxr-tier-11-proxy-log] split: could not open the continuation segment\n");
        return;
    }

    if (m_real10) { m_real10->Release(); m_real10 = nullptr; }
    if (m_real9) { m_real9->Release(); m_real9 = nullptr; }
    if (m_real8) { m_real8->Release(); m_real8 = nullptr; }
    if (m_real7) { m_real7->Release(); m_real7 = nullptr; }
    if (m_real6) { m_real6->Release(); m_real6 = nullptr; }
    if (m_real5) { m_real5->Release(); m_real5 = nullptr; }
    m_real = next.Detach();
    m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList5), (void**)&m_real5);
    m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList6), (void**)&m_real6);
    m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList7), (void**)&m_real7);
    m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList8), (void**)&m_real8);
    m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList9), (void**)&m_real9);
    m_real->QueryInterface(__uuidof(ID3D12GraphicsCommandList10), (void**)&m_real10);

    // A fresh list has no state at all, so give the application back everything
    // it had set. The dispatch-only list gets only the compute half, since that
    // is all DispatchRays uses; the continuation needs the graphics half too,
    // because the app carries on recording draws into it.
    m_bindings.Replay(m_real);
    m_gfx.Replay(m_real);
    ResumeQueries(m_real);
}

bool Dxr11CommandList::SubmitSegmented(ID3D12CommandQueue* queue, SubmitFn submit) {
    ID3D12Device5* dev = RealDevice();
    if (!dev || !queue || !submit) return false;

    if (!m_fence) {
        if (FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)))) {
            ProxyLog("[dxr-tier-11-proxy-log] split submit: could not create a fence\n");
            return false;
        }
    }

    HANDLE evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!evt) return false;

    for (size_t i = 0; i < m_segments.size(); ++i) {
        Dxr11Segment& seg = m_segments[i];
        ID3D12CommandList* one[] = { seg.list.Get() };
        submit(queue, 1, one);
        if (seg.pendings.empty()) continue;

        // ONE sync for the whole run of dispatches queued against this segment.
        // Their arguments were all produced by work inside it, so a single wait
        // makes every one of them readable.
        ++m_fenceValue;
        queue->Signal(m_fence.Get(), m_fenceValue);
        if (m_fence->GetCompletedValue() < m_fenceValue) {
            m_fence->SetEventOnCompletion(m_fenceValue, evt);
            WaitForSingleObject(evt, INFINITE);
        }
        // Deserialized structures whose size query has run: decoded now,
        // before anything below judges a scene (0.61.0).
        asdecode::Bring(queue, submit, this, (UINT)i);

        for (Dxr11PendingDispatch& pend : seg.pendings) {
            D3D12_DISPATCH_RAYS_DESC desc{};
            // A lowered RayQuery dispatch in the shim's own record layout
            // (0.61.0), and why the ordinary one could not serve it.
            bool rqOwn = false;
            int rqLayout = -1;
            std::string rqConflict;
            UINT groups[3] = { 0, 0, 0 };
            UINT drawCount = 0;   // a pixel shader's draw (0.91.0): pass 0's count
            // A mesh shader behind an amplification shader (0.113.0): its mesh
            // groups (asN; A over asNx x asNy, rounded up) and the tables T
            // and P, written after the split's region.
            std::vector<UINT> asTable;
            UINT asN = 0, asNx = 0, asNy = 0;
            // The capture's readback (0.120.0: a local, not pend.readback, which
            // an indirect command's args are read from again when the list is
            // executed again).
            Microsoft::WRL::ComPtr<ID3D12Resource> asCapRb = pend.readback;
            // A command of a root-argument signature (0.123.0, a mesh or
            // amplification shader's split 0.124.0): its bindings and its
            // draws' graphics state take the root arguments it set, before
            // anything of it runs, and its scene is resolved again.
            if (Dxr11DrawPend* rd = pend.rqDraw ? pend.rqDraw.get() : pend.meshF.get())
                if (rd->cmdIndex >= 0 && !PatchRootArgs(pend, *rd)) continue;
            // A command of an indirect DispatchMesh behind an amplification
            // shader (0.114.0): its amplification grid, read back, and (whether
            // a count buffer let it run) as a command of 0.107.0's; then the
            // amplification shader's capture over that grid, on a list of the
            // shim's, waited for. DXR_TIER11_SPLITPOISON=31 and 11 as there.
            if (pend.rq && pend.meshAsFed && pend.meshAsFedIndirect && pend.meshF) {
                const UINT cmd = SplitPoison() == 31 ? 0 : pend.meshCmd;
                UINT g3[3] = { 0, 0, 0 }, ran = 0xFFFFFFFFu;
                void* gp = nullptr;
                D3D12_RANGE gr{ 0, 16 + 12 * (SIZE_T)(cmd + 1) };
                if (!pend.readback || FAILED(pend.readback->Map(0, &gr, &gp)) || !gp) continue;
                std::memcpy(g3, static_cast<const char*>(gp) + 16 + 12 * (size_t)cmd, 12);
                if (pend.meshCounted && SplitPoison() != 11) std::memcpy(&ran, gp, 4);
                D3D12_RANGE gnw{ 0, 0 };
                pend.readback->Unmap(0, &gnw);
                if (pend.meshCmd >= ran || !g3[0] || !g3[1] || !g3[2]) continue;
                for (int k = 0; k < 3; ++k) pend.meshF->args[k] = g3[k];
                if (pend.meshF->capFrom) {
                    // A RayQuery amplification shader's (0.120.0): its stage's
                    // pending, just before, captured over this grid.
                    asCapRb = pend.meshF->capFrom->readback;
                    pend.meshF->capFrom->readback.Reset();
                    if (!asCapRb) continue;
                } else {
                Dxr11DrawPso* adp = pend.meshF->dp;
                const UINT64 cbytes = 16 + (UINT64)g3[0] * g3[1] * g3[2] * (16 + (UINT64)adp->payBytes);
                Microsoft::WRL::ComPtr<ID3D12CommandAllocator> cal;
                Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> ccl;
                Microsoft::WRL::ComPtr<ID3D12Resource> crb;
                ID3D12Resource* cap = nullptr;
                bool ok = cbytes <= 0xFFFFFFF0ull &&
                          SUCCEEDED(dev->CreateCommandAllocator(m_real->GetType(), IID_PPV_ARGS(&cal))) &&
                          SUCCEEDED(dev->CreateCommandList(0, m_real->GetType(), cal.Get(), nullptr, IID_PPV_ARGS(&ccl)));
                if (ok) cap = adp->Scratch(dev, cbytes, ccl.Get());
                if (ok && cap) {
                    D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK;
                    D3D12_RESOURCE_DESC rd{};
                    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                    rd.Width = cbytes; rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
                    rd.Format = DXGI_FORMAT_UNKNOWN; rd.SampleDesc.Count = 1;
                    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                    ok = SUCCEEDED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                                IID_PPV_ARGS(&crb)));
                }
                if (!ok || !cap) {
                    dstats::Add(dstats::kRefusedSplit);
                    static LONG onceCap = 0;
                    if (InterlockedCompareExchange(&onceCap, 1, 0) == 0)
                        ProxyLog("[dxr-tier-11-proxy-log] split RayQuery mesh dispatch behind an amplification "
                                 "shader REFUSED at submit: its capture could not be made. Nothing is drawn for "
                                 "it.\n");
                    continue;
                }
                Dxr11Bindings cext = pend.bindings;
                Dxr11RootParam cu;
                cu.kind = Dxr11RootParam::UAV;
                cu.address = cap->GetGPUVirtualAddress();
                cext.roots[adp->param] = cu;
                const UINT chdr[4] = { g3[0], g3[1], g3[2], 0 };
                SplitHeader(ccl.Get(), cap, 4, chdr);
                cext.Replay(ccl.Get());
                ccl->SetPipelineState(adp->asCapture);
                ccl->Dispatch(g3[0], g3[1], g3[2]);
                SplitUavBarrier(ccl.Get());
                SplitTransition(ccl.Get(), cap, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
                ccl->CopyBufferRegion(crb.Get(), 0, cap, 0, cbytes);
                SplitTransition(ccl.Get(), cap, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                gpuhold::Use(cap, ccl.Get());
                if (FAILED(ccl->Close())) {
                    gpuhold::Detach(ccl.Get());
                    continue;
                }
                ID3D12CommandList* cdl[] = { ccl.Get() };
                submit(queue, 1, cdl);
                gpuhold::SubmittedOnce(queue, ccl.Get());
                ++m_fenceValue;
                queue->Signal(m_fence.Get(), m_fenceValue);
                if (m_fence->GetCompletedValue() < m_fenceValue) {
                    m_fence->SetEventOnCompletion(m_fenceValue, evt);
                    WaitForSingleObject(evt, INFINITE);
                }
                asCapRb = crb;
                }
            }
            if (pend.rq && pend.meshAsFed && pend.meshF) {
                const UINT ax = pend.meshF->args[0], ay = pend.meshF->args[1], az = pend.meshF->args[2];
                const UINT64 nA = (UINT64)ax * ay * az;
                const UINT64 RB = 16 + (UINT64)pend.meshF->dp->payBytes;
                const UINT64 bytes = 16 + nA * RB;
                void* mp = nullptr;
                D3D12_RANGE rr{ 0, (SIZE_T)bytes };
                if (!asCapRb || FAILED(asCapRb->Map(0, &rr, &mp)) || !mp) continue;
                const UINT* cw = static_cast<const UINT*>(mp);
                std::vector<UINT> T, P((size_t)(4 + nA * RB / 4));
                P[0] = ax; P[1] = ay; P[2] = az; P[3] = (UINT)nA;
                UINT64 n = 0;
                const UINT64 kMax = (1ull << 30) / (pend.meshF->dp->NT ? pend.meshF->dp->NT : 1);
                bool over = false;
                for (UINT64 a = 0; a < nA && !over; ++a) {
                    const UINT* rec = cw + (16 + a * RB) / 4;
                    UINT* dst = P.data() + 4 + a * RB / 4;
                    std::memcpy(dst, rec, (size_t)RB);
                    // DXR_TIER11_SPLITPOISON, for the suite (0.113.0): =35
                    // every group's first mesh group 0, so B finds another
                    // group's records; =37 the captured payload zeroed.
                    dst[3] = SplitPoison() == 35 ? 0u : (UINT)n;
                    if (SplitPoison() == 37) std::memset(dst + 4, 0, (size_t)(RB - 16));
                    const UINT64 cnt = (UINT64)rec[0] * rec[1] * rec[2];
                    if (n + cnt > kMax) { over = true; break; }
                    // =36: every mesh group's id 0, 0, 0 in A and the query.
                    const bool p36 = SplitPoison() == 36;
                    for (UINT gz = 0; gz < rec[2]; ++gz)
                        for (UINT gy = 0; gy < rec[1]; ++gy)
                            for (UINT gx = 0; gx < rec[0]; ++gx) {
                                T.push_back((UINT)a);
                                T.push_back(p36 ? 0u : gx);
                                T.push_back(p36 ? 0u : gy);
                                T.push_back(p36 ? 0u : gz);
                            }
                    n += cnt;
                }
                D3D12_RANGE nw{ 0, 0 };
                asCapRb->Unmap(0, &nw);
                if (over) {
                    dstats::Add(dstats::kRefusedSplit);
                    static LONG onceOver = 0;
                    if (InterlockedCompareExchange(&onceOver, 1, 0) == 0)
                        ProxyLog("[dxr-tier-11-proxy-log] split RayQuery mesh dispatch behind an amplification "
                                 "shader REFUSED at submit: more mesh groups than one DispatchRays reaches. Nothing "
                                 "is drawn for it.\n");
                    continue;
                }
                // No mesh group: the amplification shader ran (its capture), and
                // nothing is drawn, as on hardware.
                if (!n) continue;
                asN = (UINT)n;
                asNx = asN < 65535u ? asN : 65535u;
                asNy = (asN + asNx - 1) / asNx;
                asTable = T;
                asTable.insert(asTable.end(), P.begin(), P.end());
                pend.rqDirect = true;
                pend.rqGroups[0] = asN; pend.rqGroups[1] = 1; pend.rqGroups[2] = 1;
                // Its query in a loop (0.115.0): A, the query part and B all
                // over A's grid, every round, each leaving past N.
                if (pend.meshF->dp->loops) {
                    pend.rqGroups[0] = asNx; pend.rqGroups[1] = asNy;
                }
            }
            if (pend.rq) {
                // An indirect compute dispatch of a lowered pipeline. Zeros are
                // a legitimately empty dispatch: no group ran, nothing to do.
                groupcount::Capture cap; cap.readback = pend.readback;
                if (pend.rqDirect) std::memcpy(groups, pend.rqGroups, sizeof(groups));
                if (pend.rqDraw) {
                    // A vertex stage (0.101.0): its pixel stage runs only if
                    // this one hands off to it, below.
                    if (pend.rqDraw->then) pend.rqDraw->then->vsPool.Reset();
                    // A pixel stage after a vertex stage (0.101.0): its pass 0
                    // ran on the vertex stage's last list, submitted just now.
                    if (pend.rqDraw->afterVs) {
                        if (!pend.rqDraw->vsPool) continue;
                        if (m_fence->GetCompletedValue() < m_fenceValue) {
                            m_fence->SetEventOnCompletion(m_fenceValue, evt);
                            WaitForSingleObject(evt, INFINITE);
                        }
                    }
                    // A draw of a RayQuery pixel shader (0.91.0): pass 0's count
                    // of its invocations, so a node each, 64 a group of the query.
                    void* mp = nullptr;
                    D3D12_RANGE rr{ 0, 72 };
                    if (SUCCEEDED(pend.readback->Map(0, &rr, &mp)) && mp) {
                        std::memcpy(&drawCount, mp, 4);
                        // A vertex shader (plan step 6 c): the vertices the
                        // draw read, at most one invocation each.
                        if (pend.rqDraw->dp->vertex) {
                            UINT64 ia = 0;
                            std::memcpy(&ia, static_cast<const char*>(mp) + 64, 8);
                            drawCount = ia > 0x7FFFFFFFull ? 0x7FFFFFFFu : (UINT)ia;
                        }
                        // An indirect draw (0.93.0): the commands a count
                        // buffer let run, dword 8.
                        Dxr11DrawPend& dd = *pend.rqDraw;
                        // DXR_TIER11_SPLITPOISON=11, for the suite: the
                        // count buffer ignored, every command run.
                        if (dd.indirect && dd.countBuf && SplitPoison() != 11) {
                            UINT ran = 0;
                            std::memcpy(&ran, static_cast<const char*>(mp) + 32, 4);
                            // One command of a root-argument signature (0.123.0).
                            if (dd.cmdIndex >= 0) dd.commands = ran > (UINT)dd.cmdIndex ? 1 : 0;
                            else dd.commands = ran < dd.maxCount ? ran : dd.maxCount;
                        }
                        D3D12_RANGE nw{ 0, 0 };
                        pend.readback->Unmap(0, &nw);
                    }
                    // No invocation: pass 2 would draw nothing either, unless
                    // it writes stream output (0.102.0), which its stages before
                    // the rasterizer write whatever reaches a pixel. Then a pool
                    // of one node, the passes run, and none finds one.
                    if (!drawCount) {
                        // A query open at it too (0.103.0): its other stages count.
                        if ((!pend.rqDraw->dp->so || !pend.rqDraw->gfx.hasSO) && pend.rqDraw->queryParts.empty())
                            continue;
                        drawCount = 1;
                    }
                    groups[0] = (drawCount + 63) / 64; groups[1] = 1; groups[2] = 1;
                }
                // A command of an indirect DispatchMesh (0.107.0): its groups,
                // and whether a count buffer let it run. DXR_TIER11_SPLITPOISON=31,
                // for the suite: every command reads command 0's groups; =11:
                // the count buffer ignored.
                if (pend.meshIndirect) {
                    const UINT cmd = SplitPoison() == 31 ? 0 : pend.meshCmd;
                    const UINT end = 16 + 12 * (cmd + 1);
                    UINT ran = 0xFFFFFFFFu;
                    void* mp = nullptr;
                    D3D12_RANGE rr{ 0, end };
                    if (!pend.readback || FAILED(pend.readback->Map(0, &rr, &mp)) || !mp) continue;
                    std::memcpy(groups, static_cast<const char*>(mp) + 16 + 12 * cmd, 12);
                    if (pend.meshCounted && SplitPoison() != 11) std::memcpy(&ran, mp, 4);
                    D3D12_RANGE nw{ 0, 0 };
                    pend.readback->Unmap(0, &nw);
                    if (pend.meshCmd >= ran) continue;
                    pend.rqDirect = true;
                    std::memcpy(pend.rqGroups, groups, sizeof(groups));
                    for (int k = 0; k < 3; ++k) pend.meshF->args[k] = groups[k];
                }
                if ((!pend.rqDirect && !groupcount::Read(cap, groups)) ||
                    !groups[0] || !groups[1] || !groups[2]) {
                    dstats::Add(dstats::kIndirectEmpty);
                    static LONG onceEmpty = 0;
                    if (InterlockedCompareExchange(&onceEmpty, 1, 0) == 0)
                        ProxyLog("[dxr-tier-11-proxy-log] split: an indirect compute dispatch "
                                 "read back as %ux%ux%u groups, so nothing ran for it\n",
                                 groups[0], groups[1], groups[2]);
                    continue;
                }
                const std::vector<D3D12_GPU_VIRTUAL_ADDRESS>* only =
                    pend.rqExact ? &pend.rqScenes : nullptr;
                // The segment has run, so the build each scene had when the
                // dispatch was recorded has too: its table comes from exactly
                // those instances.
                bool haveBuilds = true;
                for (size_t k = 0; only && k < pend.rqScenes.size(); ++k)
                    haveBuilds = haveBuilds && k < pend.rqBuilds.size() &&
                                 astrack::BringToBuild(pend.rqScenes[k], pend.rqBuilds[k], this);
                if (!haveBuilds || (!only && !astrack::LiveCurrent())) {
                    dstats::Add(dstats::kRefusedUnread);
                    static LONG onceNoBuild = 0;
                    if (InterlockedCompareExchange(&onceNoBuild, 1, 0) == 0)
                        ProxyLog("[dxr-tier-11-proxy-log] lowered RayQuery dispatch REFUSED at "
                                 "submit: the instances of the build its scene had could not be "
                                 "read. Nothing is drawn for it.\n");
                    continue;
                }
                std::string why;
                int layout = -1;
                const bool wrong = astrack::TableWouldBeWrong(pend.rq->CommitsProcedural(), &why,
                                                              only, only ? &layout : nullptr,
                                                              pend.rq->Tracks());
                const bool perQuery = pend.rq->NeedsOwn();
                if (only && (perQuery || (wrong ? layout >= 0 : RayQueryOwnForced()))) {
                    const bool own = wrong && layout >= 0;
                    rqOwn = true;
                    rqLayout = own ? layout : perQuery ? (int)dstats::kRefusedPerQuery : -1;
                    rqConflict = own || !perQuery ? why : std::string(kPerQueryWhy);
                } else if (wrong || perQuery) {
                    if (!wrong) dstats::Add(dstats::kRefusedPerQuery);
                    static LONG onceWrong = 0;
                    if (InterlockedCompareExchange(&onceWrong, 1, 0) == 0)
                        ProxyLog("[dxr-tier-11-proxy-log] lowered RayQuery dispatch REFUSED: %s. "
                                 "Nothing is drawn for it.\n", wrong ? why.c_str() : kPerQueryUnresolved);
                    continue;
                }
            } else if (pend.giDirect) {
                desc = pend.giDesc;
            } else {
            void* p = nullptr;
            D3D12_RANGE readAll{ 0, sizeof(desc) };
            if (SUCCEEDED(pend.readback->Map(0, &readAll, &p)) && p) {
                std::memcpy(&desc, p, sizeof(desc));
                D3D12_RANGE noWrite{ 0, 0 };
                pend.readback->Unmap(0, &noWrite);
            }
            }
            // Its scene in the raygen record (0.55.0): the segment has run, so
            // the copy recorded before it, or the record itself, can be read.
            if (!pend.rq && pend.giScenesSet && pend.giLocal) {
                std::shared_ptr<gidx::Info> gi = gidx::Get(pend.bindings.stateObject);
                std::vector<uint8_t> rec[3];
                std::string lw;
                UINT recursion = 0;
                bool have = gi && gidx::PrepareRecordLocals(*gi, pend.bindings.stateObject, &recursion, &lw);
                const bool all = recursion != 1;
                for (int k = 0; have && k < 3; ++k)
                    if (pend.giRecord[k])
                        have = ReadBackBytes(pend.giRecord[k].Get(),
                                             (UINT)pend.giRecord[k]->GetDesc().Width, &rec[k]);
                have = have && FillRecordsNow(queue, submit, evt, desc, all, rec, &lw);
                std::vector<D3D12_GPU_VIRTUAL_ADDRESS> srvs;
                if (have) GlobalSel(*gi, pend.bindings, &pend.giSel);
                if (have && RecordScenes(*gi, pend.bindings, desc, all, rec, &srvs, &lw, &pend.giSel)) {
                    bool later = false;
                    pend.giScenes = srvs;
                    pend.giExact = true;
                    pend.giBuilds.clear();
                    for (auto a : srvs) {
                        const UINT64 b = astrack::LatestBuild(a);
                        later = later || b > pend.giSerial;
                        pend.giBuilds.push_back(b);
                    }
                    if (later) {
                        static LONG n = 0;
                        if (InterlockedIncrement(&n) <= 16)
                            ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex() dispatch NOT DRAWN at "
                                     "submit: its scene was built again after it was recorded, "
                                     "before it was submitted\n");
                        continue;
                    }
                } else {
                    pend.giScenes.clear();
                    pend.giExact = false;
                    static LONG n = 0;
                    if (InterlockedIncrement(&n) <= 4)
                        ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex(): the scene in the shader "
                                 "records is not resolved at submit (%s); judged over every live "
                                 "scene\n", lw.empty() ? "the record could not be read" : lw.c_str());
                }
            }
            // A RayQuery DXR shader's dispatch deferred for its scene
            // (0.112.0): the segment has run, so every build it was recorded
            // against has too, and is read now.
            if (!pend.rq && !pend.rgqScenes.empty()) {
                bool ok = pend.rgqBuilds.size() == pend.rgqScenes.size();
                for (size_t k = 0; ok && k < pend.rgqScenes.size(); ++k)
                    ok = pend.rgqBuilds[k] &&
                         astrack::BringToBuild(pend.rgqScenes[k], pend.rgqBuilds[k], this);
                if (!ok) {
                    dstats::Add(dstats::kRgqNotDrawn);
                    static LONG n = 0;
                    if (InterlockedIncrement(&n) <= 16)
                        ProxyLog("[dxr-tier-11-proxy-log] RayQuery DXR shader dispatch NOT DRAWN at "
                                 "submit: the instances of the build its scene had could not be "
                                 "read\n");
                    continue;
                }
            }
            // A GeometryIndex() dispatch: the segment has run, so the build
            // its scene had when it was recorded has too, and is read now.
            // A build recorded after it, not yet run, would make the read
            // not the latest: named, not drawn from the wrong one.
            if (!pend.rq && pend.giScenesSet && pend.giExact) {
                bool ok = pend.giBuilds.size() == pend.giScenes.size();
                for (size_t k = 0; ok && k < pend.giScenes.size(); ++k)
                    ok = pend.giBuilds[k] &&
                         astrack::BringToBuild(pend.giScenes[k], pend.giBuilds[k], this);
                const bool current = ok && astrack::Current(pend.giScenes);
                if (!current) {
                    static LONG n = 0;
                    if (InterlockedIncrement(&n) <= 16)
                        ProxyLog("[dxr-tier-11-proxy-log] GeometryIndex() dispatch NOT DRAWN at "
                                 "submit: %s\n", ok ? "its scene was built again after it was "
                                 "recorded, before it was submitted"
                                 : "the instances of the build its scene had could not be read");
                    continue;
                }
            }
            if (!pend.rq && (!desc.Width || !desc.Height || !desc.Depth)) {
                ProxyLog("[dxr-tier-11-proxy-log] split: dimensions read back as %ux%ux%u, "
                         "dispatch skipped\n", desc.Width, desc.Height, desc.Depth);
                continue;
            }

            // Take a dispatch list the GPU has finished with, or make a new one.
            // Nothing blocks here: the pool is checked against the fence value
            // recorded when each list was last submitted. An index, since a
            // split in a loop takes more than one (0.88.0) and the pool grows.
            auto takeSlot = [&]() -> int {
                int si = -1;
                const UINT64 done = m_fence->GetCompletedValue();
                for (size_t k = 0; k < m_dispatchPool.size(); ++k)
                    if (m_dispatchPool[k].fenceValue <= done) { si = (int)k; break; }
                if (si < 0) {
                    Dxr11DispatchList fresh;
                    if (FAILED(dev->CreateCommandAllocator(m_real->GetType(), IID_PPV_ARGS(&fresh.alloc)))) {
                        ProxyLog("[dxr-tier-11-proxy-log] split submit: allocator creation failed\n");
                        return -1;
                    }
                    m_dispatchPool.push_back(fresh);
                    si = (int)m_dispatchPool.size() - 1;
                }
                Dxr11DispatchList& s = m_dispatchPool[si];
                s.list.Reset();
                if (FAILED(s.alloc->Reset()) ||
                    FAILED(dev->CreateCommandList(0, m_real->GetType(), s.alloc.Get(),
                                                  nullptr, IID_PPV_ARGS(&s.list)))) {
                    ProxyLog("[dxr-tier-11-proxy-log] split submit: dispatch list creation failed\n");
                    return -1;
                }
                return si;
            };
            int si = takeSlot();
            if (si < 0) continue;
            Dxr11DispatchList* slot = &m_dispatchPool[si];

            // An indirect dispatch of a split pipeline (0.84.0): A before the
            // query part and B after it, all on this list, the query part on
            // the extended bindings.
            const std::shared_ptr<Dxr11RayQueryPso::SplitParts> sp =
                pend.meshF ? pend.meshF->dp->meshSplit : pend.rq && pend.rqSplit ? pend.rq->Split() : nullptr;
            // A looping RayQuery amplification stage (0.119.0): its rounds,
            // then part F the capture. DXR_TIER11_SPLITPOISON, for the suite:
            // =39 no part A of it, =40 no query part of it.
            const bool asStageRun = pend.meshF && pend.meshF->capStage;
            Dxr11Bindings ext;
            ID3D12Resource* scratch = sp ? SplitScratch(dev, *sp, pend.bindings, groups[0], groups[1],
                                                        groups[2], slot->list.Get(), &ext, 4ull * asTable.size())
                                         : nullptr;
            // A draw (0.91.0): pass 1 before the query, whose bindings are the
            // graphics ones with the node pool appended.
            Dxr11Bindings dext;
            ID3D12Resource* pool = nullptr;
            if (pend.rqDraw) {
                if (!DrawBefore(slot->list.Get(), dev, *pend.rqDraw, drawCount, slot->list.Get(), &pool)) {
                    if (SUCCEEDED(slot->list->Close())) gpuhold::Detach(slot->list.Get());
                    continue;
                }
                dext = pend.bindings;
                Dxr11RootParam u;
                u.kind = Dxr11RootParam::UAV;
                u.address = pool->GetGPUVirtualAddress();
                dext.roots[pend.rqDraw->dp->param] = u;
            }
            const Dxr11Bindings& pq = sp ? ext : pend.rqDraw ? dext : pend.bindings;
            if (sp && scratch && asN) {
                // Behind an amplification shader (0.113.0): the tables and N,
                // A over asNx x asNy (its groups past N leave), then the query
                // part over the N mesh groups.
                SplitWords(slot->list.Get(), scratch, 32 + 4ull * asN * (sp->NT * sp->K + sp->G), asTable);
                SplitHeaderAt(slot->list.Get(), scratch, 5, 1, &asN);
                SplitBefore(slot->list.Get(), *sp, scratch, ext, asNx, asNy, 1, 0);
                SplitHeader(slot->list.Get(), scratch, 3, groups);
            } else if (sp && scratch) SplitBefore(slot->list.Get(), *sp, scratch, ext, groups[0], groups[1], groups[2], 0,
                                                  asStageRun ? 39 : 2);
            else pq.Replay(slot->list.Get());
            if (pend.rq && !pend.rqDirect) dstats::Add(dstats::kIndirect);
            // The query part, or the dispatch itself, on list `ql`.
            auto issue = [&](ID3D12GraphicsCommandList4* ql) {
                // DXR_TIER11_SPLITPOISON=28, for the suite: a mesh stage's query
                // part not run at submit either (0.109.0).
                if (pend.meshF && SplitPoison() == (asStageRun ? 40 : 28)) return;
                if (sp && !scratch) {
                    // Refused, logged: nothing is drawn for it.
                } else if (pend.rq && rqOwn) {
                    ID3D12GraphicsCommandList4* sl = ql;
                    const Dxr11Bindings& pb = pq;
                    std::vector<std::pair<D3D12_GPU_VIRTUAL_ADDRESS, UINT64>> builds;
                    for (size_t k = 0; k < pend.rqScenes.size() && k < pend.rqBuilds.size(); ++k)
                        builds.push_back({ pend.rqScenes[k], pend.rqBuilds[k] });
                    if (!RayQueryOwn(pend.rq, sl, groups[0], groups[1], groups[2], pend.rqSel, &builds,
                                     sl, [sl, &pb] { pb.Replay(sl); }, pb.heaps, rqLayout, rqConflict) &&
                        rqLayout < 0)
                        pend.rq->DispatchAsRays(sl, groups[0], groups[1], groups[2],
                                                astrack::RecordKinds(&pend.rqScenes), sl, &pend.rqScenes);
                } else if (pend.rq)
                    pend.rq->DispatchAsRays(ql, groups[0], groups[1], groups[2],
                                            astrack::RecordKinds(pend.rqExact ? &pend.rqScenes : nullptr),
                                            ql, pend.rqExact ? &pend.rqScenes : nullptr);
                else if (std::shared_ptr<gidx::Info> gi =
                             pend.giScenesSet ? gidx::Get(pend.bindings.stateObject) : nullptr) {
                    Microsoft::WRL::ComPtr<ID3D12Device5> dev5;
                    slot->list->GetDevice(IID_PPV_ARGS(&dev5));
                    ID3D12GraphicsCommandList4* sl = ql;
                    const Dxr11Bindings& pb = pend.bindings;
                    DispatchGeometryIndex(sl, dev5.Get(), *gi, pb.stateObject, pend.giScenes,
                                          pend.giExact, pend.giSel, DispatchPairs(*gi, pb, desc), sl, desc,
                                          pb.heaps,
                                          [sl, &pb] { pb.Replay(sl); });
                } else if (std::shared_ptr<rgq::Info> rgi = rgq::Get(pend.bindings.stateObject)) {
                    // An indirect dispatch of a RayQuery raygen's pipeline (0.81.0).
                    ID3D12GraphicsCommandList4* sl = ql;
                    const Dxr11Bindings& pb = pend.bindings;
                    DispatchRaygenQuery(sl, *rgi, pb, desc, sl, [sl, &pb] { pb.Replay(sl); });
                } else {
                    slot->list->DispatchRays(&desc);
                }
            };
            issue(slot->list.Get());
            // In a loop (0.88.0) every round's B says whether another is wanted:
            // read back once the round has run.
            const bool rounds = sp && scratch && sp->loops;
            // A draw's query in a loop (0.95.0): the same rounds over its passes.
            const bool drawRounds = pend.rqDraw && pool && pend.rqDraw->dp->loops;
            Microsoft::WRL::ComPtr<ID3D12Resource> again;
            auto copyAgain = [&](ID3D12GraphicsCommandList4* ql, ID3D12Resource* from) {
                D3D12_RESOURCE_BARRIER br{};
                br.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                br.Transition.pResource = from;
                br.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                br.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                br.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                ql->ResourceBarrier(1, &br);
                ql->CopyBufferRegion(again.Get(), 0, from, 16, 4);
                std::swap(br.Transition.StateBefore, br.Transition.StateAfter);
                ql->ResourceBarrier(1, &br);
            };
            if (rounds || drawRounds) {
                D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK;
                D3D12_RESOURCE_DESC rd{};
                rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                rd.Width = 256; rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
                rd.Format = DXGI_FORMAT_UNKNOWN; rd.SampleDesc.Count = 1;
                rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&again))))
                    again.Reset();
            }
            if (sp && scratch && sp->b)
                SplitAfter(slot->list.Get(), *sp, scratch, ext, groups[0], groups[1], groups[2], slot->list.Get());
            if (pend.rqDraw) DrawAfter(slot->list.Get(), *pend.rqDraw, pool, slot->list.Get());
            if (rounds && again) copyAgain(slot->list.Get(), scratch);
            if (drawRounds && again) copyAgain(slot->list.Get(), pool);
            if (FAILED(slot->list->Close())) {
                gpuhold::Detach(slot->list.Get());   // never submitted
                continue;
            }

            ID3D12CommandList* d[] = { slot->list.Get() };
            submit(queue, 1, d);
            gpuhold::SubmittedOnce(queue, slot->list.Get());

            // Signal WITHOUT waiting. This is only lifetime bookkeeping, so the
            // CPU carries on and the pool reclaims the list later.
            ++m_fenceValue;
            queue->Signal(m_fence.Get(), m_fenceValue);
            slot->fenceValue = m_fenceValue;

            // More rounds (0.88.0): wait for the one submitted, and while its B
            // sent a thread round the loop, run A, Q and B again.
            if ((rounds || drawRounds) && !again) {
                dstats::Add(dstats::kRefusedSplit);
                ProxyLog("[dxr-tier-11-proxy-log] split RayQuery dispatch in a loop: its readback could not "
                         "be created, so only its first round is drawn\n");
            }
            for (UINT round = 1; (rounds || drawRounds) && again; ++round) {
                if (m_fence->GetCompletedValue() < m_fenceValue) {
                    m_fence->SetEventOnCompletion(m_fenceValue, evt);
                    WaitForSingleObject(evt, INFINITE);
                }
                UINT flag = 0;
                void* mp = nullptr;
                D3D12_RANGE rr{ 0, 4 };
                if (SUCCEEDED(again->Map(0, &rr, &mp)) && mp) {
                    std::memcpy(&flag, mp, 4);
                    D3D12_RANGE nw{ 0, 0 };
                    again->Unmap(0, &nw);
                }
                if (!flag || SplitPoison() == 6) break;   // =6, for the suite: no round after the first
                if (round >= kSplitRounds) {
                    dstats::Add(dstats::kRefusedSplit);
                    ProxyLog("[dxr-tier-11-proxy-log] split RayQuery dispatch in a loop REFUSED past round %u: "
                             "threads still go round. What is drawn stops there.\n", round);
                    break;
                }
                si = takeSlot();
                if (si < 0) break;
                Dxr11DispatchList& s = m_dispatchPool[si];
                if (drawRounds) {
                    // Part A resuming, the query, part B (0.95.0).
                    DrawRound(s.list.Get(), *pend.rqDraw, pool, round, s.list.Get());
                    dext.Replay(s.list.Get());
                    issue(s.list.Get());
                    DrawAfter(s.list.Get(), *pend.rqDraw, pool, s.list.Get());
                    copyAgain(s.list.Get(), pool);
                } else {
                    SplitBefore(s.list.Get(), *sp, scratch, ext, groups[0], groups[1], groups[2], round,
                                asStageRun ? 39 : 2);
                    issue(s.list.Get());
                    SplitAfter(s.list.Get(), *sp, scratch, ext, groups[0], groups[1], groups[2], s.list.Get());
                    copyAgain(s.list.Get(), scratch);
                }
                if (FAILED(s.list->Close())) {
                    gpuhold::Detach(s.list.Get());
                    break;
                }
                ID3D12CommandList* dl[] = { s.list.Get() };
                submit(queue, 1, dl);
                gpuhold::SubmittedOnce(queue, s.list.Get());
                ++m_fenceValue;
                queue->Signal(m_fence.Get(), m_fenceValue);
                s.fenceValue = m_fenceValue;
            }

            // A mesh shader's query in a loop (0.106.0): part F, the
            // application's DispatchMesh with F, writing the mesh ops the
            // rounds logged, inside its queries' parts. Ordered after the last
            // round on the queue. Without a loop, an indirect DispatchMesh's
            // command (0.107.0): B, after A and the query.
            if (pend.meshF && sp && scratch) {
                const int fi = takeSlot();
                Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList6> l6;
                if (fi >= 0 && SUCCEEDED(m_dispatchPool[fi].list.As(&l6))) {
                    Dxr11DispatchList& s = m_dispatchPool[fi];
                    Dxr11DrawPend& d = *pend.meshF;
                    ID3D12GraphicsCommandList4* fl = s.list.Get();
                    SplitUavBarrier(fl);
                    if (d.capStage && d.capAtSubmit) {
                        // An indirect command's (0.120.0): its capture now,
                        // its grid read.
                        d.capBuf.Reset();
                        d.readback.Reset();
                        d.capBytes = 16 + (UINT64)d.args[0] * d.args[1] * d.args[2] * (16 + (UINT64)d.dp->payBytes);
                        ID3D12Resource* c = d.capBytes <= 0xFFFFFFF0ull ? d.dp->Scratch(dev, d.capBytes, fl) : nullptr;
                        Microsoft::WRL::ComPtr<ID3D12Resource> rb;
                        if (c) {
                            D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK;
                            D3D12_RESOURCE_DESC rd{};
                            rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                            rd.Width = d.capBytes; rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
                            rd.Format = DXGI_FORMAT_UNKNOWN; rd.SampleDesc.Count = 1;
                            rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                            if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                                    IID_PPV_ARGS(&rb))))
                                rb.Reset();
                        }
                        if (c && rb) {
                            d.capBuf = c;
                            d.readback = rb;
                        } else {
                            dstats::Add(dstats::kRefusedSplit);
                            static LONG onceCapS = 0;
                            if (InterlockedCompareExchange(&onceCapS, 1, 0) == 0)
                                ProxyLog("[dxr-tier-11-proxy-log] split RayQuery amplification shader in front of a "
                                         "RayQuery mesh shader REFUSED at submit: its capture could not be made. "
                                         "Nothing is drawn for it.\n");
                        }
                    }
                    if (d.capStage && !d.capBuf) {
                        // Refused just above, logged: nothing is drawn for it.
                    } else if (d.capStage) {
                        // A looping RayQuery amplification stage (0.119.0):
                        // part F the capture, over its scratch buffer (u1)
                        // into the capture buffer (u0), read back. Without a
                        // loop (0.120.0), part B the capture.
                        Dxr11Bindings cext = ext;
                        Dxr11RootParam cu;
                        cu.kind = Dxr11RootParam::UAV;
                        cu.address = d.capBuf->GetGPUVirtualAddress();
                        cext.roots[d.dp->capParam] = cu;
                        const UINT chdr[4] = { d.args[0], d.args[1], d.args[2], 0 };
                        SplitHeader(fl, d.capBuf.Get(), 4, chdr);
                        cext.Replay(fl);
                        fl->SetPipelineState(d.dp->asCapture);
                        fl->Dispatch(d.args[0], d.args[1], d.args[2]);
                        SplitUavBarrier(fl);
                        SplitTransition(fl, d.capBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                        D3D12_RESOURCE_STATE_COPY_SOURCE);
                        fl->CopyBufferRegion(d.readback.Get(), 0, d.capBuf.Get(), 0, d.capBytes);
                        SplitTransition(fl, d.capBuf.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE,
                                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                        gpuhold::Use(d.capBuf.Get(), fl);
                    } else if (d.then) {
                        // Beside a RayQuery pixel shader (0.109.0): the pixel
                        // stage's pass 0 over this stage's scratch buffer, its
                        // groups this dispatch's; its passes follow.
                        Dxr11DrawPend& px = *d.then;
                        for (int k = 0; k < 3; ++k) px.args[k] = d.args[k];
                        if (!px.heaps.empty()) fl->SetDescriptorHeaps((UINT)px.heaps.size(), px.heaps.data());
                        px.gfx.Replay(fl);
                        px.vsPool = scratch;
                        std::string why;
                        if (!px.readback || !RecordPass0(fl, dev, px, px.readback.Get(), &why)) {
                            px.vsPool.Reset();
                            RefuseDraw(why.empty() ? "its pixel stage's pass 0 could not be recorded" : why.c_str());
                        }
                        gpuhold::Use(px.counter.Get(), fl);
                    } else {
                        if (!d.heaps.empty()) fl->SetDescriptorHeaps((UINT)d.heaps.size(), d.heaps.data());
                        d.gfx.Replay(fl);
                        BindMeshPart(fl, d.gfx, d.dp, scratch);
                        CountPass(fl, d, true, fl);
                        l6->DispatchMesh(d.args[0], d.args[1], d.args[2]);
                        CountPass(fl, d, false, fl);
                    }
                    SplitUavBarrier(fl);
                    gpuhold::Use(scratch, fl);
                    dstats::Add(dstats::kSplit);
                    if (SUCCEEDED(fl->Close())) {
                        ID3D12CommandList* dl[] = { fl };
                        submit(queue, 1, dl);
                        gpuhold::SubmittedOnce(queue, fl);
                        ++m_fenceValue;
                        queue->Signal(m_fence.Get(), m_fenceValue);
                        s.fenceValue = m_fenceValue;
                        // The mesh stage's pending, next, reads the capture.
                        if (d.capStage && m_fence->GetCompletedValue() < m_fenceValue) {
                            m_fence->SetEventOnCompletion(m_fenceValue, evt);
                            WaitForSingleObject(evt, INFINITE);
                        }
                    } else {
                        gpuhold::Detach(fl);
                    }
                    static LONG onceMesh = 0;
                    if (InterlockedCompareExchange(&onceMesh, 1, 0) == 0)
                        ProxyLog("[dxr-tier-11-proxy-log] RayQuery mesh dispatch at submit%s: %s issued, %ux%ux%u "
                                 "groups\n", pend.meshIndirect ? " (an indirect command)" : "",
                                 sp->loops ? "rounds and part F" : "A, the query and B", d.args[0], d.args[1],
                                 d.args[2]);
                }
            }
            // The last pass of a draw's query in a loop (0.95.0): part F, the
            // draw as made, writing what B left in each node. Ordered after
            // the last round on the queue.
            if (drawRounds) {
                const int fi = takeSlot();
                if (fi >= 0) {
                    Dxr11DispatchList& s = m_dispatchPool[fi];
                    DrawFinal(s.list.Get(), *pend.rqDraw, pool, s.list.Get());
                    if (SUCCEEDED(s.list->Close())) {
                        ID3D12CommandList* dl[] = { s.list.Get() };
                        submit(queue, 1, dl);
                        gpuhold::SubmittedOnce(queue, s.list.Get());
                        ++m_fenceValue;
                        queue->Signal(m_fence.Get(), m_fenceValue);
                        s.fenceValue = m_fenceValue;
                    } else {
                        gpuhold::Detach(s.list.Get());
                    }
                }
            }
            static LONG once = 0, onceRq = 0;
            if (pend.rqDraw) {
                static LONG onceDraw = 0;
                if (InterlockedCompareExchange(&onceDraw, 1, 0) == 0)
                    ProxyLog("[dxr-tier-11-proxy-log] draw of a RayQuery pixel shader split: %u invocations "
                             "counted, pass 1, the query and pass 2 issued at submit\n", drawCount);
            } else if (pend.rq && !pend.meshF) {
                if (InterlockedCompareExchange(&onceRq, 1, 0) == 0)
                    ProxyLog("[dxr-tier-11-proxy-log] ExecuteIndirect(DISPATCH) on a lowered "
                             "RayQuery pipeline -> DispatchRays, %ux%ux%u groups read back "
                             "from the GPU\n", groups[0], groups[1], groups[2]);
            } else if (InterlockedCompareExchange(&once, 1, 0) == 0) {
                ProxyLog("[dxr-tier-11-proxy-log] split dispatch issued: %ux%ux%u, dimensions "
                         "read back from the GPU\n", desc.Width, desc.Height, desc.Depth);
            }
        }
        // One line per segment, whatever its size, so a test can tell "two
        // dispatches behind one sync" apart from "one dispatch, twice". Bounded,
        // because a real application splits on every frame.
        static LONG segLogs = 0;
        if (InterlockedIncrement(&segLogs) <= 8)
            ProxyLog("[dxr-tier-11-proxy-log] split: one sync for %zu dispatch%s\n",
                     seg.pendings.size(), seg.pendings.size() == 1 ? "" : "es");
    }

    // Finally the tail, the part recorded after the last split.
    ID3D12CommandList* tail[] = { m_real };
    submit(queue, 1, tail);

    CloseHandle(evt);
    return true;
}

// --- ID3D12GraphicsCommandList7 to 10 ---------------------------------------
//
// Forwarding, but they exist for the same reason the device's higher
// interfaces do: Unreal asks a command list for ID3D12GraphicsCommandList10,
// and handing over the real list means every command it records afterwards
// bypasses this shim.
//
// Barrier and DispatchGraph go through WorkBarrier because they record work
// that must be ordered after a queued indirect dispatch. The other four are
// state.
//
// NOT replayed across a split, alongside the stream output targets,
// predication, sample positions and shading rate already listed in the header:
// SetProgram, the depth bias, the stencil refs and the strip cut value.
// Nothing tested sets one across a split, and a work graph sharing a recording
// with an indirect ray dispatch would be a remarkable thing to find.

void STDMETHODCALLTYPE Dxr11CommandList::Barrier(UINT32 NumBarrierGroups, const D3D12_BARRIER_GROUP* pBarrierGroups) {
    WorkBarrier();
    if (m_real7) m_real7->Barrier(NumBarrierGroups, pBarrierGroups);
}

void STDMETHODCALLTYPE Dxr11CommandList::OMSetFrontAndBackStencilRef(UINT FrontStencilRef, UINT BackStencilRef) {
    if (m_real8) m_real8->OMSetFrontAndBackStencilRef(FrontStencilRef, BackStencilRef);
}

void STDMETHODCALLTYPE Dxr11CommandList::RSSetDepthBias(FLOAT DepthBias, FLOAT DepthBiasClamp, FLOAT SlopeScaledDepthBias) {
    if (m_real9) m_real9->RSSetDepthBias(DepthBias, DepthBiasClamp, SlopeScaledDepthBias);
}

void STDMETHODCALLTYPE Dxr11CommandList::IASetIndexBufferStripCutValue(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE IBStripCutValue) {
    if (m_real9) m_real9->IASetIndexBufferStripCutValue(IBStripCutValue);
}

void STDMETHODCALLTYPE Dxr11CommandList::SetProgram(const D3D12_SET_PROGRAM_DESC* pDesc) {
    if (m_real10) m_real10->SetProgram(pDesc);
}

void STDMETHODCALLTYPE Dxr11CommandList::DispatchGraph(const D3D12_DISPATCH_GRAPH_DESC* pDesc) {
    WorkBarrier();
    if (m_real10) m_real10->DispatchGraph(pDesc);
}

// See the declaration. The pointer handed back by WrapList is our wrapper, so
// this is a static rather than a friend reaching into another object.
void Dxr11CommandList::AdoptAllocator(void* wrappedList, ID3D12CommandAllocator* a) {
    if (!wrappedList || !a) return;
    static_cast<Dxr11CommandList*>(
        static_cast<ID3D12GraphicsCommandList*>(wrappedList))->m_allocator = a;
}

void Dxr11CommandList::AdoptRayQueryPso(void* wrappedList, Dxr11RayQueryPso* rq,
                                        ID3D12PipelineState* initial) {
    if (!wrappedList) return;
    Dxr11CommandList* self = static_cast<Dxr11CommandList*>(
        static_cast<ID3D12GraphicsCommandList*>(wrappedList));
    self->m_rqPso = rq;
    self->m_drawPso = Dxr11DrawPso::From(initial);
    // The initial state is the bound pipeline state, and a group count capture
    // has to be able to restore it.
    if (initial && !self->m_gfx.pso) { self->m_gfx.pso = initial; initial->AddRef(); }
}