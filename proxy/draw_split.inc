// --- a RayQuery pixel shader, split across its draw (0.91.0, plan step 6) ---
// Included at the end of rq_pipeline.cpp, whose helpers it uses (the split's
// assembly and root signature extension).

#include "draw_count_cs.h"
#include "group_count_ms.h"
#include "group_count_as.h"
#include "group_count_asms.h"
#include "root_args_vs.h"
#include "root_args_ms.h"
#include "pso_stream.h"
#include "tess_order.h"
#include <functional>

const GUID IID_Dxr11DrawPso =
    { 0x3d9a6f21, 0x7c4b, 0x4e85, { 0xb1, 0xd0, 0x5a, 0x2e, 0x8c, 0x47, 0xf9, 0x13 } };

static std::mutex g_drawLock;
static std::map<ID3D12PipelineState*, Dxr11DrawPso*> g_draws;

Dxr11DrawPso* Dxr11DrawPso::From(ID3D12PipelineState* p) {
    if (!p) return nullptr;
    std::lock_guard<std::mutex> g(g_drawLock);
    auto it = g_draws.find(p);
    return it == g_draws.end() ? nullptr : it->second;
}

HRESULT STDMETHODCALLTYPE Dxr11DrawPso::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == IID_Dxr11DrawPso) {
        *ppv = static_cast<IUnknown*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}
ULONG STDMETHODCALLTYPE Dxr11DrawPso::AddRef() { return (ULONG)InterlockedIncrement(&m_refs); }
ULONG STDMETHODCALLTYPE Dxr11DrawPso::Release() {
    const LONG n = InterlockedDecrement(&m_refs);
    if (n == 0) delete this;
    return (ULONG)n;
}

Dxr11DrawPso::~Dxr11DrawPso() {
    {
        std::lock_guard<std::mutex> g(g_drawLock);
        for (auto it = g_draws.begin(); it != g_draws.end(); ++it)
            if (it->second == this) { g_draws.erase(it); break; }
    }
    for (auto& e : m_pool) e.first->Release();
    for (auto& e : m_counters) e.first->Release();
    for (auto& v : m_fills) for (auto* r : v) r->Release();
    for (auto* r : m_countArgs) r->Release();
    for (auto* v : { &m_passSigs, &m_capSigs })
        for (auto& e : *v) { e.first->Release(); e.second->Release(); }
    if (m_capVs) m_capVs->Release();
    if (m_capMs) m_capMs->Release();
    if (m_capRs) m_capRs->Release();
    if (m_countSig) m_countSig->Release();
    if (m_countPso) m_countPso->Release();
    if (m_countRs) m_countRs->Release();
    if (meshCount) meshCount->Release();
    if (meshCountRs) meshCountRs->Release();
    if (asCapture) asCapture->Release();
    if (asA) asA->Release();
    if (asQCarrier) asQCarrier->Release();
    if (pass1) pass1->Release();
    if (pass2) pass2->Release();
    if (passB) passB->Release();
    if (qCarrier) qCarrier->Release();
    if (vsStage) vsStage->Release();
    if (asStage) asStage->Release();
    if (rs) rs->Release();
}

static ID3D12Resource* DrawBuffer(ID3D12Device* dev, UINT64 bytes, D3D12_HEAP_TYPE heap) {
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = heap;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = (bytes + 65535) & ~65535ull;
    rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_UNKNOWN; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags = heap == D3D12_HEAP_TYPE_DEFAULT ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS
                                               : D3D12_RESOURCE_FLAG_NONE;
    ID3D12Resource* r = nullptr;
    const D3D12_RESOURCE_STATES st = heap == D3D12_HEAP_TYPE_DEFAULT ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS
                                                                     : D3D12_RESOURCE_STATE_GENERIC_READ;
    return SUCCEEDED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, st, nullptr, IID_PPV_ARGS(&r)))
               ? r : nullptr;
}

static ID3D12Resource* PoolTake(std::vector<std::pair<ID3D12Resource*, const void*>>& pool, ID3D12Device* dev,
                                UINT64 bytes, const void* owner) {
    // The list's own buffer again (its uses are ordered by barriers), or one
    // nothing can still read.
    for (auto& e : pool)
        if (e.first->GetDesc().Width >= bytes && (e.second == owner || !gpuhold::Busy(e.first))) {
            e.second = owner;
            gpuhold::Use(e.first, owner);
            return e.first;
        }
    for (size_t i = 0; i < pool.size(); ++i)
        if (!gpuhold::Busy(pool[i].first)) {   // too small: give way
            pool[i].first->Release();
            pool.erase(pool.begin() + i);
            break;
        }
    ID3D12Resource* r = DrawBuffer(dev, bytes, D3D12_HEAP_TYPE_DEFAULT);
    if (!r) return nullptr;
    pool.emplace_back(r, owner);
    gpuhold::Use(r, owner);
    return r;
}

ID3D12Resource* Dxr11DrawPso::Scratch(ID3D12Device* dev, UINT64 bytes, const void* owner) {
    std::lock_guard<std::mutex> g(m_lock);
    return PoolTake(m_pool, dev, bytes, owner);
}

ID3D12Resource* Dxr11DrawPso::Counter(ID3D12Device* dev, const void* owner) {
    std::lock_guard<std::mutex> g(m_lock);
    return PoolTake(m_counters, dev, 64, owner);
}

ID3D12Resource* Dxr11DrawPso::Fill(ID3D12Device* dev, UINT64 bytes, bool ones) {
    std::lock_guard<std::mutex> g(m_lock);
    auto& v = m_fills[ones ? 1 : 0];
    if (!v.empty() && v.back()->GetDesc().Width >= bytes) return v.back();
    ID3D12Resource* r = DrawBuffer(dev, bytes, D3D12_HEAP_TYPE_UPLOAD);
    if (!r) return nullptr;
    void* p = nullptr;
    D3D12_RANGE none{ 0, 0 };
    if (FAILED(r->Map(0, &none, &p)) || !p) { r->Release(); return nullptr; }
    std::memset(p, ones ? 0xFF : 0, (size_t)r->GetDesc().Width);
    r->Unmap(0, nullptr);
    // The smaller ones stay too: a list recorded against one may still run.
    v.push_back(r);
    return r;
}

// --- an indirect draw (0.93.0) ---

// {8E41C2B7-5D06-4F93-A1E8-6B27D90C3F54}
static const GUID kDrawSignatureTag =
    { 0x8e41c2b7, 0x5d06, 0x4f93, { 0xa1, 0xe8, 0x6b, 0x27, 0xd9, 0x0c, 0x3f, 0x54 } };

struct DrawSigTag {
    UINT stride;
    UINT rootArgs;
    UINT mesh;   // a DISPATCH_MESH signature (0.107.0)
    UINT args;   // its arguments, after this (0.123.0)
};

// The tag and its arguments (0.123.0).
static bool ReadSigTag(ID3D12CommandSignature* sig, DrawSigTag* t, std::vector<D3D12_INDIRECT_ARGUMENT_DESC>* args) {
    UINT size = 0;
    if (!sig || FAILED(sig->GetPrivateData(kDrawSignatureTag, &size, nullptr)) || size < sizeof(DrawSigTag)) return false;
    std::vector<uint8_t> b(size);
    if (FAILED(sig->GetPrivateData(kDrawSignatureTag, &size, b.data()))) return false;
    std::memcpy(t, b.data(), sizeof(*t));
    if (size != sizeof(*t) + t->args * sizeof(D3D12_INDIRECT_ARGUMENT_DESC)) return false;
    if (args) {
        args->resize(t->args);
        if (t->args) std::memcpy(args->data(), b.data() + sizeof(*t), t->args * sizeof(D3D12_INDIRECT_ARGUMENT_DESC));
    }
    return true;
}

void Dxr11DrawPso::TagSignature(ID3D12CommandSignature* sig, const D3D12_COMMAND_SIGNATURE_DESC* desc,
                                ID3D12RootSignature* rootSig) {
    if (!sig || !desc) return;
    bool draw = false, roots = false, mesh = false;
    for (UINT i = 0; i < desc->NumArgumentDescs; ++i)
        switch (desc->pArgumentDescs[i].Type) {
        case D3D12_INDIRECT_ARGUMENT_TYPE_DRAW:
        case D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED: draw = true; break;
        case D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH: draw = mesh = true; break;
        case D3D12_INDIRECT_ARGUMENT_TYPE_VERTEX_BUFFER_VIEW:
        case D3D12_INDIRECT_ARGUMENT_TYPE_INDEX_BUFFER_VIEW: break;   // the vertex stage's input only
        default: roots = true; break;   // constants or a root view: the pipeline's root arguments
        }
    if (!draw) return;
    DrawSigTag t{ desc->ByteStride, (roots || rootSig) ? 1u : 0u, mesh ? 1u : 0u, desc->NumArgumentDescs };
    std::vector<uint8_t> b(sizeof(t) + t.args * sizeof(D3D12_INDIRECT_ARGUMENT_DESC));
    std::memcpy(b.data(), &t, sizeof(t));
    if (t.args) std::memcpy(b.data() + sizeof(t), desc->pArgumentDescs, t.args * sizeof(D3D12_INDIRECT_ARGUMENT_DESC));
    sig->SetPrivateData(kDrawSignatureTag, (UINT)b.size(), b.data());
}

bool Dxr11DrawPso::DrawSignature(ID3D12CommandSignature* sig, UINT* stride, bool* rootArgs, bool* mesh) {
    DrawSigTag t{};
    if (!ReadSigTag(sig, &t, nullptr)) return false;
    *stride = t.stride;
    *rootArgs = t.rootArgs != 0;
    if (mesh) *mesh = t.mesh != 0;
    return true;
}

// An indirect DispatchMesh (0.107.0): every command's group counts, captured
// as an indirect compute dispatch's are (proxy/group_count.h), never touching
// the application's argument buffer: each command of the application's
// ExecuteIndirect replayed alone, the application's signature, buffer and
// offset, on `meshCount` (its mesh pipeline with the capture mesh shader,
// proxy/group_count_ms.hlsl), into bytes 16 + 12 k; dword 0 the commands a
// count buffer lets run. All of it into `*counts` and, copied, `*readback`.
// Replaces the graphics root signature and pipeline, and with a count buffer
// the compute ones: the caller restores them.
bool Dxr11DrawPso::RecordMeshCounts(ID3D12GraphicsCommandList4* cl, ID3D12Device* dev, ID3D12CommandSignature* sig,
                                    UINT maxCount, ID3D12Resource* args, UINT64 argOffset, UINT stride,
                                    ID3D12Resource* countBuf, UINT64 countOffset,
                                    Microsoft::WRL::ComPtr<ID3D12Resource>* counts,
                                    Microsoft::WRL::ComPtr<ID3D12Resource>* readback, std::string* why) {
    if (!meshCount || !meshCountRs) {
        *why = "its group count capture pipeline was not created";
        return false;
    }
    const UINT64 bytes = 16 + 12ull * maxCount;
    // Created zeroed, which the atomic max relies on (a command of no groups
    // reads back as zeros), in the UAV state.
    counts->Attach(DrawBuffer(dev, bytes, D3D12_HEAP_TYPE_DEFAULT));
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = bytes;
    rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_UNKNOWN; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (!*counts || FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST,
                                                        nullptr, IID_PPV_ARGS(readback->ReleaseAndGetAddressOf())))) {
        *why = "its group count buffers could not be created";
        return false;
    }
    const D3D12_GPU_VIRTUAL_ADDRESS base = (*counts)->GetGPUVirtualAddress();
    cl->SetGraphicsRootSignature(meshCountRs);
    cl->SetPipelineState(meshCount);
    for (UINT k = 0; k < maxCount; ++k) {
        cl->SetGraphicsRootUnorderedAccessView(0, base + 16 + 12ull * k);
        cl->ExecuteIndirect(sig, 1, args, argOffset + (UINT64)k * stride, nullptr, 0);
    }
    if (countBuf && !RecordCommandCount(cl, dev, maxCount, countBuf, countOffset, base, why)) return false;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = counts->Get();
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    cl->ResourceBarrier(1, &b);
    cl->CopyBufferRegion(readback->Get(), 0, counts->Get(), 0, bytes);
    return true;
}

bool Dxr11DrawPso::RecordCommandCount(ID3D12GraphicsCommandList4* cl, ID3D12Device* dev, UINT maxCount,
                                      ID3D12Resource* countBuf, UINT64 countOffset, D3D12_GPU_VIRTUAL_ADDRESS out,
                                      std::string* why) {
    std::lock_guard<std::mutex> g(m_lock);
    if (!m_countPso) {
        if (FAILED(dev->CreateRootSignature(0, g_drawCountCS, sizeof(g_drawCountCS), IID_PPV_ARGS(&m_countRs)))) {
            *why = "its command count capture's root signature could not be created";
            return false;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};
        pd.pRootSignature = m_countRs;
        pd.CS = { g_drawCountCS, sizeof(g_drawCountCS) };
        if (FAILED(dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&m_countPso)))) {
            *why = "its command count capture's pipeline could not be created";
            return false;
        }
        D3D12_INDIRECT_ARGUMENT_DESC ad[2] = {};
        ad[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
        ad[0].Constant.RootParameterIndex = 0;
        ad[0].Constant.DestOffsetIn32BitValues = 0;
        ad[0].Constant.Num32BitValuesToSet = 1;
        ad[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
        D3D12_COMMAND_SIGNATURE_DESC sd{ 16, 2, ad, 0 };
        if (FAILED(dev->CreateCommandSignature(&sd, m_countRs, IID_PPV_ARGS(&m_countSig)))) {
            *why = "its command count capture's signature could not be created";
            return false;
        }
    }
    // The arguments, {k + 1, 1, 1, 1} for command k, in an upload buffer
    // (always in a state an ExecuteIndirect reads).
    if (m_countArgs.empty() || m_countArgs.back()->GetDesc().Width < 16ull * maxCount) {
        ID3D12Resource* r = DrawBuffer(dev, 16ull * maxCount, D3D12_HEAP_TYPE_UPLOAD);
        void* p = nullptr;
        D3D12_RANGE none{ 0, 0 };
        if (!r || FAILED(r->Map(0, &none, &p)) || !p) {
            if (r) r->Release();
            *why = "its command count capture's arguments could not be created";
            return false;
        }
        const UINT64 n = r->GetDesc().Width / 16;
        auto* u = static_cast<UINT*>(p);
        for (UINT64 k = 0; k < n; ++k) { u[4 * k] = (UINT)k + 1; u[4 * k + 1] = 1; u[4 * k + 2] = 1; u[4 * k + 3] = 1; }
        r->Unmap(0, nullptr);
        m_countArgs.push_back(r);
    }
    cl->SetComputeRootSignature(m_countRs);
    cl->SetPipelineState(m_countPso);
    cl->SetComputeRootUnorderedAccessView(1, out);
    cl->ExecuteIndirect(m_countSig, maxCount, m_countArgs.back(), 0, countBuf, countOffset);
    return true;
}

// --- an indirect draw whose signature sets root arguments (0.123.0) ---

bool Dxr11DrawPso::SignatureArgs(ID3D12CommandSignature* sig, std::vector<D3D12_INDIRECT_ARGUMENT_DESC>* out) {
    DrawSigTag t{};
    return ReadSigTag(sig, &t, out);
}

// The passes run on the extended root signature, and a signature that sets
// root arguments is bound to the root signature it was made with: the same
// arguments on `rs`, whose parameters keep the application's indices.
ID3D12CommandSignature* Dxr11DrawPso::PassSignature(ID3D12Device* dev, ID3D12CommandSignature* sig) {
    std::lock_guard<std::mutex> g(m_lock);
    for (auto& e : m_passSigs) if (e.first == sig) return e.second;
    DrawSigTag t{};
    std::vector<D3D12_INDIRECT_ARGUMENT_DESC> ad;
    if (!ReadSigTag(sig, &t, &ad)) return nullptr;
    D3D12_COMMAND_SIGNATURE_DESC sd{ t.stride, (UINT)ad.size(), ad.data(), 0 };
    ID3D12CommandSignature* s = nullptr;
    if (FAILED(dev->CreateCommandSignature(&sd, rs, IID_PPV_ARGS(&s)))) return nullptr;
    sig->AddRef();
    m_passSigs.push_back({ sig, s });
    return s;
}

namespace {
template <D3D12_PIPELINE_STATE_SUBOBJECT_TYPE T, typename V>
struct alignas(void*) CapSub {
    D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type = T;
    V v{};
};
}  // namespace

// Each command's root arguments, read without touching the application's
// argument buffer: each command replayed alone, the application's buffer and
// offset, with a signature of the shim's reading the same bytes, every root
// argument as root constants into b0 of the capture's root signature (a root
// view's address as two), every other argument as it is; the capture pipeline
// (a vertex shader alone, drawing points, or a mesh shader) writes them.
bool Dxr11DrawPso::RecordRootArgs(ID3D12GraphicsCommandList4* cl, ID3D12Device* dev, ID3D12CommandSignature* sig,
                                  bool meshSig, UINT maxCount, ID3D12Resource* args, UINT64 argOffset, UINT stride,
                                  Microsoft::WRL::ComPtr<ID3D12Resource>* buf,
                                  Microsoft::WRL::ComPtr<ID3D12Resource>* readback, UINT* words, std::string* why,
                                  ID3D12Resource* countBuf, UINT64 countOffset,
                                  Microsoft::WRL::ComPtr<ID3D12Resource>* counts,
                                  Microsoft::WRL::ComPtr<ID3D12Resource>* countsReadback) {
    DrawSigTag t{};
    std::vector<D3D12_INDIRECT_ARGUMENT_DESC> ad;
    if (!ReadSigTag(sig, &t, &ad)) {
        *why = "its signature's arguments were not kept when it was created";
        return false;
    }
    std::vector<D3D12_INDIRECT_ARGUMENT_DESC> cap;
    UINT n = 0;
    for (const auto& a : ad) {
        D3D12_INDIRECT_ARGUMENT_DESC c = a;
        switch (a.Type) {
        case D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT:
            c.Constant.RootParameterIndex = 0;
            c.Constant.DestOffsetIn32BitValues = n;
            n += a.Constant.Num32BitValuesToSet;
            break;
        case D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT_BUFFER_VIEW:
        case D3D12_INDIRECT_ARGUMENT_TYPE_SHADER_RESOURCE_VIEW:
        case D3D12_INDIRECT_ARGUMENT_TYPE_UNORDERED_ACCESS_VIEW:
            c = {};
            c.Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
            c.Constant.RootParameterIndex = 0;
            c.Constant.DestOffsetIn32BitValues = n;
            c.Constant.Num32BitValuesToSet = 2;
            n += 2;
            break;
        default: break;
        }
        cap.push_back(c);
    }
    if (n > kRootArgsRecord - 4) {
        *why = "it sets more than 62 dwords of root arguments, past the capture's root constants";
        return false;
    }
    ID3D12CommandSignature* capSig = nullptr;
    ID3D12PipelineState* pso = nullptr;
    {
        std::lock_guard<std::mutex> g(m_lock);
        if (!m_capRs && FAILED(dev->CreateRootSignature(0, g_rootArgsVS, sizeof(g_rootArgsVS), IID_PPV_ARGS(&m_capRs)))) {
            *why = "its root argument capture's root signature could not be created";
            return false;
        }
        if (!meshSig && !m_capVs) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = m_capRs;
            pd.VS = { g_rootArgsVS, sizeof(g_rootArgsVS) };
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pd.RasterizerState.DepthClipEnable = TRUE;
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
            pd.SampleDesc.Count = 1;
            if (FAILED(dev->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&m_capVs)))) {
                *why = "its root argument capture's pipeline could not be created";
                return false;
            }
        }
        if (meshSig && !m_capMs) {
            Microsoft::WRL::ComPtr<ID3D12Device2> d2;
            struct {
                CapSub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE, ID3D12RootSignature*> rs;
                CapSub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS, D3D12_SHADER_BYTECODE> ms;
                CapSub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL, D3D12_DEPTH_STENCIL_DESC> ds;
                CapSub<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS, D3D12_RT_FORMAT_ARRAY> rt;
            } st;
            st.rs.v = m_capRs;
            st.ms.v = { g_rootArgsMS, sizeof(g_rootArgsMS) };
            st.ds.v.DepthEnable = FALSE;
            D3D12_PIPELINE_STATE_STREAM_DESC sd{ sizeof(st), &st };
            if (FAILED(dev->QueryInterface(IID_PPV_ARGS(&d2))) ||
                FAILED(d2->CreatePipelineState(&sd, IID_PPV_ARGS(&m_capMs)))) {
                *why = "its root argument capture's mesh pipeline could not be created";
                return false;
            }
        }
        pso = meshSig ? m_capMs : m_capVs;
        for (auto& e : m_capSigs) if (e.first == sig) capSig = e.second;
        if (!capSig) {
            D3D12_COMMAND_SIGNATURE_DESC sd{ t.stride, (UINT)cap.size(), cap.data(), 0 };
            if (FAILED(dev->CreateCommandSignature(&sd, m_capRs, IID_PPV_ARGS(&capSig)))) {
                *why = "its root argument capture's signature could not be created";
                return false;
            }
            sig->AddRef();
            m_capSigs.push_back({ sig, capSig });
        }
    }
    *words = n;
    // A record of kRootArgsRecord dwords a command: 1 if it ran, its group
    // counts (a mesh shader's, 0.124.0), then 62 values, the first n its own.
    const UINT64 rec = 4ull * kRootArgsRecord;
    const UINT64 bytes = rec * maxCount;
    buf->Attach(DrawBuffer(dev, bytes, D3D12_HEAP_TYPE_DEFAULT));
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = bytes;
    rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_UNKNOWN; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (!*buf || FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST,
                                                     nullptr, IID_PPV_ARGS(readback->ReleaseAndGetAddressOf())))) {
        *why = "its root argument capture's buffers could not be created";
        return false;
    }
    // A RayQuery mesh or amplification shader's split (0.124.0): the group
    // counts in RecordMeshCounts's layout (the application's signature runs
    // on no root signature but its own, so not by that capture), copied out
    // of the records, and a count buffer's commands at dword 0.
    const UINT64 cbytes = 16 + 12ull * maxCount;
    if (counts) {
        counts->Attach(DrawBuffer(dev, cbytes, D3D12_HEAP_TYPE_DEFAULT));
        rd.Width = cbytes;
        if (!*counts || FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                            IID_PPV_ARGS(countsReadback->ReleaseAndGetAddressOf())))) {
            *why = "its group count buffers could not be created";
            return false;
        }
    }
    // Cleared every execution: a closed list can run again, and a command
    // that ran nothing this time must not read as having run last time (nor
    // keep last time's grid under the atomic max).
    ID3D12Resource* zeros = Fill(dev, bytes, false);
    if (!zeros) {
        *why = "its root argument capture's buffers could not be created";
        return false;
    }
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    auto to = [&](ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES c) {
        b.Transition.pResource = r;
        b.Transition.StateBefore = a;
        b.Transition.StateAfter = c;
        cl->ResourceBarrier(1, &b);
    };
    const auto UAV = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, SRC = D3D12_RESOURCE_STATE_COPY_SOURCE,
               DST = D3D12_RESOURCE_STATE_COPY_DEST;
    to(buf->Get(), UAV, DST);
    cl->CopyBufferRegion(buf->Get(), 0, zeros, 0, bytes);
    to(buf->Get(), DST, UAV);
    // No render target or depth: the capture writes none, and its pipeline
    // declares none.
    cl->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
    cl->SetGraphicsRootSignature(m_capRs);
    cl->SetPipelineState(pso);
    if (!meshSig) cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
    for (UINT k = 0; k < maxCount; ++k) {
        cl->SetGraphicsRootUnorderedAccessView(1, (*buf)->GetGPUVirtualAddress() + rec * k);
        cl->ExecuteIndirect(capSig, 1, args, argOffset + (UINT64)k * stride, nullptr, 0);
    }
    to(buf->Get(), UAV, SRC);
    if (counts) {
        to(counts->Get(), UAV, DST);
        for (UINT k = 0; k < maxCount; ++k) cl->CopyBufferRegion(counts->Get(), 16 + 12ull * k, buf->Get(), rec * k + 4, 12);
        to(counts->Get(), DST, UAV);
        if (countBuf && !RecordCommandCount(cl, dev, maxCount, countBuf, countOffset,
                                            (*counts)->GetGPUVirtualAddress(), why))
            return false;
        to(counts->Get(), UAV, SRC);
        cl->CopyBufferRegion(countsReadback->Get(), 0, counts->Get(), 0, cbytes);
        to(counts->Get(), SRC, UAV);
    }
    cl->CopyBufferRegion(readback->Get(), 0, buf->Get(), 0, bytes);
    to(buf->Get(), SRC, UAV);
    return true;
}

// What the split needs of a pipeline, whichever way it was made, and how to
// make one of its passes (0.97.0: the struct form and the stream form).
// Kind 0: nothing written but the nodes, nothing tested; 1: the application's
// state; 2: the application's own pipeline without its pixel shader (the
// carrier: its root signature and vertex shader as they were); 4 (a vertex
// shader, plan step 6 c): kind 0 with the vertex shader alone, drawing points,
// no stream output. Stream output (0.102.0) is declared as the application
// declared it in every kind but 4, and written only by the last pass: the
// others run with its targets unbound (BindDrawPass).
struct DrawStages {
    D3D12_SHADER_BYTECODE vs{}, hs{}, ds{}, gs{}, ps{};
    D3D12_SHADER_BYTECODE ms{};   // a mesh shader before the pixel shader (0.108.0)
    D3D12_SHADER_BYTECODE as{};   // the shim's amplification shader before it (0.117.0)
};
struct DrawIn {
    ID3D12RootSignature* rs = nullptr;
    D3D12_SHADER_BYTECODE vs{}, ps{};
    D3D12_SHADER_BYTECODE gs{};       // a geometry shader before the pixel shader (0.98.0)
    D3D12_SHADER_BYTECODE hs{}, ds{};  // tessellation (0.99.0)
    bool otherStage = false;          // mesh or amplification
    D3D12_SHADER_BYTECODE ms{}, as{};  // 0.108.0
    UINT soEntries = 0;
    UINT soRasterized = 0;   // 0.102.0
    UINT nodeMask = 0;
};
using DrawMake = std::function<HRESULT(int kind, ID3D12RootSignature* rs, const DrawStages& st,
                                       ID3D12PipelineState** out)>;

// A RayQuery vertex shader beside a RayQuery pixel shader (0.101.0): what the
// pixel stage is built over. Its vertex shader is the vertex stage's part B
// (or F), node pool at u1; its root signature the one both stages share.
struct PixelOver {
    // The vertex stage's part B (or F); for a RayQuery mesh shader beside a
    // RayQuery pixel shader (0.109.0), the mesh stage's, the mesh shader the
    // pixel stage's passes run.
    std::string vsText;
    ID3D12RootSignature* rs = nullptr;
    UINT param = 0, drawParam = 0, vsParam = 0;
    Dxr11DrawPso* vsStage = nullptr;
    // A mesh stage behind an amplification shader (0.117.0): the shim's own,
    // replaying its capture, in every pass in place of the application's.
    D3D12_SHADER_BYTECODE as{};
    // A RayQuery amplification shader's split with a mesh shader that is not
    // (0.122.0): its part B (or F), the amplification shader of every pass,
    // keyed as the application's would be; the mesh shader the application's.
    std::string asText;
};

struct Dxr11DrawMaker {
// A RayQuery VERTEX shader (plan step 6 c), split across its draw as a pixel
// shader is, on the same nodes: keyed by SV_VertexID, SV_InstanceID and the
// draw. Passes 0 and 1 draw part A alone over the same vertices as a point
// list (a vertex shader may run more than once per vertex anyway, so a repeat
// is legal), the query runs over the nodes, and pass 2 is the application's
// pipeline with part B as its vertex shader: the only pass with its later
// stages.
static ID3D12PipelineState* TryCreateVertexDraw(ID3D12Device5* dev, const DrawIn& in, const DrawMake& make,
                                                std::string* why) {
    auto fail = [&](const std::string& w) -> ID3D12PipelineState* {
        *why = "a RayQuery vertex shader, split across its draw: " + w;
        return nullptr;
    };
    if (in.otherStage) return fail("in a mesh pipeline");
    // Stream output (0.102.0): pass 2 writes it, the passes before it declare
    // none (kind 4); beside a RayQuery pixel shader, the pixel stage's last
    // pass.
    // Beside a RayQuery pixel shader (0.101.0): this is the vertex stage, its
    // node pool at u1, and the pixel shader is split over its part B (or F).
    const bool both =
        in.ps.pShaderBytecode && Dxr11ContainerUsesRayQuery(in.ps.pShaderBytecode, (SIZE_T)in.ps.BytecodeLength);
    std::string text, folded, err;
    if (!dxch::Disassemble(in.vs.pShaderBytecode, (size_t)in.vs.BytecodeLength, &text, &err))
        return fail("it could not be disassembled: " + err);
    if (!rq::FoldNvapi(llm::Normalize(text), &folded, &err)) return fail(err);
    const rq::SplitResult s = rq::SplitAtQuery(folded);
    if (!s.ok) return fail(s.error);
    if (!s.vertex) return fail("the split did not take it for a vertex shader");
    std::string ta = s.a, tb = s.b, tf = s.f, tq = s.q;
    if (both && (!rq::ScratchRegister(s.a, 1, &ta, &err) || !rq::ScratchRegister(s.b, 1, &tb, &err) ||
                 (s.loops && !rq::ScratchRegister(s.f, 1, &tf, &err)) || !rq::ScratchRegister(s.q, 1, &tq, &err)))
        return fail(err);
    std::vector<uint8_t> a, b, qb, fpart;
    if (!AssembleParts(ta, &a, &err)) return fail("the part before the query does not assemble: " + err);
    if (!AssembleParts(tb, &b, &err)) return fail("the part after the query does not assemble: " + err);
    if (s.loops && !AssembleParts(tf, &fpart, &err))
        return fail("the part writing the outputs does not assemble: " + err);
    if (!AssembleParts(tq, &qb, &err)) return fail("the query part does not assemble: " + err);

    auto* self = new (std::nothrow) Dxr11DrawPso();
    if (!self) return fail("out of memory");
    auto bail = [&](const std::string& w) { self->Release(); return fail(w); };
    UINT pixelParam = 0, vsParam = 0;
    if (!ExtendForSplit(dev, in.rs, &self->rs, both ? &pixelParam : &self->param, &err, &self->drawParam,
                        both ? &vsParam : nullptr))
        return bail(err);
    if (both) self->param = vsParam;
    self->K = s.K;
    self->key = s.nodeKey;
    self->vertex = true;
    self->so = in.soEntries != 0;
    D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
    cd.pRootSignature = self->rs;
    cd.CS.pShaderBytecode = qb.data();
    cd.CS.BytecodeLength = qb.size();
    cd.NodeMask = in.nodeMask;
    std::string qwhy;
    self->qCarrier = Dxr11RayQueryPso::TryCreate(dev, &cd, &qwhy);
    self->q = Dxr11RayQueryPso::From(self->qCarrier);
    if (!self->qCarrier || !self->q) return bail("the query part was not lowered: " + qwhy);
    auto hrText = [](const char* what, HRESULT hr) {
        char bf[112];
        std::snprintf(bf, sizeof(bf), "the driver did not create %s (hr=0x%08X)", what, (unsigned)hr);
        return std::string(bf);
    };
    DrawStages pts;
    pts.vs = D3D12_SHADER_BYTECODE{ a.data(), a.size() };
    HRESULT hr = make(4, self->rs, pts, &self->pass1);
    if (FAILED(hr)) return bail(hrText("its first pass", hr));
    self->loops = s.loops;
    if (s.loops) {
        // The query in a loop (0.95.0): B every round, as points, writing
        // nothing but the nodes.
        pts.vs = D3D12_SHADER_BYTECODE{ b.data(), b.size() };
        hr = make(4, self->rs, pts, &self->passB);
        if (FAILED(hr)) return bail(hrText("its rounds' second pass", hr));
    }
    if (both) {
        // The pixel stage (0.101.0): the pixel shader's split over the draw as
        // made with part B (or F) as its vertex shader, on the same root
        // signature. It holds this stage; the application holds its carrier.
        PixelOver over;
        over.vsText = s.loops ? tf : tb;
        over.rs = self->rs;
        over.param = pixelParam;
        over.drawParam = self->drawParam;
        over.vsParam = vsParam;
        over.vsStage = self;
        std::string pwhy;
        ID3D12PipelineState* carrier = TryCreateDraw(dev, in, make, &pwhy, &over);
        self->Release();
        if (!carrier) return fail("its pixel shader: " + pwhy);
        ProxyLog("[dxr-tier-11-proxy-log] RayQuery vertex shader SPLIT across its draw beside a RayQuery pixel "
                 "shader: %u dwords a node (%u values carried past the query)%s; the pixel shader split over its "
                 "second part\n", s.K, s.stored,
                 s.loops ? ", the query in a loop: drawn in rounds, its outputs written by a last pass" : "");
        return carrier;
    }
    DrawStages app;
    app.vs = s.loops ? D3D12_SHADER_BYTECODE{ fpart.data(), fpart.size() } : D3D12_SHADER_BYTECODE{ b.data(), b.size() };
    app.hs = in.hs;
    app.ds = in.ds;
    app.gs = in.gs;
    app.ps = in.ps;
    hr = make(1, self->rs, app, &self->pass2);
    if (FAILED(hr)) return bail(hrText("its second pass", hr));
    // What the application holds, never drawn with: its own pipeline cannot be
    // made (its vertex shader is the Tier 1.1 one), so pass 2's, again.
    ID3D12PipelineState* carrier = nullptr;
    hr = make(1, self->rs, app, &carrier);
    if (FAILED(hr) || !carrier) return bail(hrText("the carrier pipeline state", hr));
    {
        std::lock_guard<std::mutex> g(g_drawLock);
        g_draws[carrier] = self;
    }
    carrier->SetPrivateDataInterface(IID_Dxr11DrawPso, self);
    self->Release();
    ProxyLog("[dxr-tier-11-proxy-log] RayQuery vertex shader SPLIT across its draw: %u dwords a node "
             "(%u values carried past the query)%s\n", s.K, s.stored,
             s.loops ? ", the query in a loop: drawn in rounds, its outputs written by a last pass" : "");
    return carrier;
}

static ID3D12PipelineState* TryCreateDraw(ID3D12Device5* dev, const DrawIn& in, const DrawMake& make,
                                          std::string* why, const PixelOver* over = nullptr) {
    auto fail = [&](const std::string& w) -> ID3D12PipelineState* {
        *why = "a RayQuery pixel shader, split across its draw: " + w;
        return nullptr;
    };
    if (!over && dev && in.vs.pShaderBytecode &&
        Dxr11ContainerUsesRayQuery(in.vs.pShaderBytecode, (SIZE_T)in.vs.BytecodeLength))
        return TryCreateVertexDraw(dev, in, make, why);
    if (!dev || !in.ps.pShaderBytecode) return fail("no pixel shader");
    // Behind a mesh shader (0.108.0): its primitives have no id the
    // rasterizer makes, so the mesh shader the shim rewrites writes the key per
    // primitive (its group and the primitive's index), read as behind a
    // geometry shader; no vertex shader, no instance.
    const bool meshMode = in.ms.pShaderBytecode != nullptr;
    // Over a RayQuery mesh shader's split behind an amplification shader
    // (0.117.0): its passes behind the shim's amplification shader.
    // Behind an amplification shader with the mesh shader not split (0.122.0):
    // the amplification shader, the application's or a RayQuery one's part B
    // (or F) over its split, puts its group and the mesh grid after the
    // payload (AsKey), and the mesh shader makes the key from them (MsAsKey):
    // mesh groups under different amplification groups share their ids.
    if (in.otherStage && !meshMode) return fail("in a mesh pipeline with no mesh shader");
    const bool overAs = over && meshMode && !over->asText.empty();
    const bool asKeyed = meshMode && in.as.pShaderBytecode && !(over && over->as.pShaderBytecode);
    // Stream output (0.102.0): declared in every pass, written by the last
    // alone. A geometry shader's stream other than 0 rasterized would need the
    // key written on that stream, and GsKey writes it on stream 0.
    if (in.soEntries && in.gs.pShaderBytecode && in.soRasterized != 0 &&
        in.soRasterized != D3D12_SO_NO_RASTERIZED_STREAM)
        return fail("behind a geometry shader whose rasterized stream is not stream 0 (the key is written on "
                    "stream 0)");
    std::string text, folded, err;
    if (!dxch::Disassemble(in.ps.pShaderBytecode, (size_t)in.ps.BytecodeLength, &text, &err))
        return fail("it could not be disassembled: " + err);
    if (!rq::FoldNvapi(llm::Normalize(text), &folded, &err)) return fail(err);
    // The vertex shader passes the instance on (0.92.0): SV_PrimitiveID
    // starts again each instance, so the key needs it, and nothing in a pixel
    // shader gives it. Its row is past the vertex shader's outputs.
    if (!over && !meshMode && !in.vs.pShaderBytecode) return fail("no vertex shader");
    std::string msText, asText;
    if (asKeyed) {
        if (overAs) {
            asText = over->asText;
        } else {
            if (Dxr11ContainerUsesRayQuery(in.as.pShaderBytecode, (SIZE_T)in.as.BytecodeLength))
                return fail("behind a RayQuery amplification shader, not split (the shim splits that one itself)");
            if (!dxch::Disassemble(in.as.pShaderBytecode, (size_t)in.as.BytecodeLength, &asText, &err))
                return fail("its amplification shader could not be disassembled: " + err);
            asText = llm::Normalize(asText);
        }
    }
    if (meshMode) {
        // Over a RayQuery mesh shader's split (0.109.0): its part B (or F).
        if (over && !overAs) {
            msText = over->vsText;
        } else {
            if (Dxr11ContainerUsesRayQuery(in.ms.pShaderBytecode, (SIZE_T)in.ms.BytecodeLength))
                return fail("behind a RayQuery mesh shader, not split (the shim splits that one itself)");
            if (!dxch::Disassemble(in.ms.pShaderBytecode, (size_t)in.ms.BytecodeLength, &msText, &err))
                return fail("its mesh shader could not be disassembled: " + err);
            msText = llm::Normalize(msText);
        }
    }
    std::string vsText;
    // Over a RayQuery vertex shader's split (0.101.0): its part B (or F).
    std::vector<uint8_t> vsPlain;
    if (over && meshMode) {
        if (!AssembleParts(msText, &vsPlain, &err)) return fail("the mesh shader's part after its query: " + err);
    } else if (over) {
        vsText = over->vsText;
        if (!AssembleParts(vsText, &vsPlain, &err)) return fail("the vertex shader's part after its query: " + err);
    } else if (!meshMode) {
        if (!dxch::Disassemble(in.vs.pShaderBytecode, (size_t)in.vs.BytecodeLength, &vsText, &err))
            return fail("its vertex shader could not be disassembled: " + err);
        vsText = llm::Normalize(vsText);
    }
    // A geometry shader between them (0.98.0): the vertex shader's instance
    // goes in past its inputs too, and it writes the key the pixel shader
    // reads, past its outputs.
    std::string gsText;
    if (in.gs.pShaderBytecode) {
        if (!dxch::Disassemble(in.gs.pShaderBytecode, (size_t)in.gs.BytecodeLength, &gsText, &err))
            return fail("its geometry shader could not be disassembled: " + err);
        gsText = llm::Normalize(gsText);
    }
    const bool gsMode = !gsText.empty();
    // Tessellation between them (0.99.0): every triangle of a patch has the
    // patch's SV_PrimitiveID, so the key has the triangle's three domain
    // points too. The hull shader passes the instance on, the domain shader
    // writes it with its domain point (DXR_TIER11_TESS), and the geometry
    // shader, the application's or a pass-through the shim adds, writes the
    // key and the points.
    std::string hsText, dsText;
    if (in.hs.pShaderBytecode || in.ds.pShaderBytecode) {
        if (!in.hs.pShaderBytecode || !in.ds.pShaderBytecode)
            return fail("with a hull shader and no domain shader, or the reverse");
        if (!dxch::Disassemble(in.hs.pShaderBytecode, (size_t)in.hs.BytecodeLength, &hsText, &err))
            return fail("its hull shader could not be disassembled: " + err);
        if (!dxch::Disassemble(in.ds.pShaderBytecode, (size_t)in.ds.BytecodeLength, &dsText, &err))
            return fail("its domain shader could not be disassembled: " + err);
        hsText = llm::Normalize(hsText);
        dsText = llm::Normalize(dsText);
    }
    const bool tess = !hsText.empty();
    int vsRow = 0, hsRow = 0, dsRow = 0, nv = 0;
    if (tess) {
        vsRow = (std::max)(rq::VsOutputRows(vsText), rq::InRows(hsText));
        hsRow = (std::max)(rq::VsOutputRows(hsText), rq::InRows(dsText));
        dsRow = (std::max)(rq::VsOutputRows(dsText), gsMode ? rq::InRows(gsText) : 0);
        const int prim = rq::HsOutputPrimitive(hsText);
        nv = prim == 1 ? 1 : prim == 2 ? 2 : (prim == 3 || prim == 4) ? 3 : 0;
        if (!nv) return fail("behind a hull shader with no output primitive");
    } else if (gsMode) {
        vsRow = (std::max)(rq::VsOutputRows(vsText), rq::InRows(gsText));
    }
    // The key's row: past the pixel shader's inputs and the outputs of the
    // stage before it (the shim's pass-through writes the pixel shader's own).
    const rq::SplitResult s = meshMode ? rq::SplitAtQuery(folded, rq::MeshRows(msText), true)
                              : tess ? rq::SplitAtQuery(folded, gsMode ? rq::VsOutputRows(gsText) : 0, false, true)
                              : gsMode ? rq::SplitAtQuery(folded, rq::VsOutputRows(gsText), true)
                                       : rq::SplitAtQuery(folded, rq::VsOutputRows(vsText));
    if (!s.ok) return fail(s.error);
    if (!s.pixel) return fail("the split did not take it for a pixel shader");
    std::string vsOut, gsOut, hsOut, dsOut, msOut;
    if (asKeyed) {
        std::string k;
        if (!rq::MsAsKey(msText, &k, &err)) return fail("its mesh shader behind an amplification shader: " + err);
        msText = k;
    }
    if (meshMode && !rq::MsKey(msText, s.instRow, &msOut, &err)) return fail(err);
    // DXR_TIER11_SPLITPOISON=32, for the suite (0.108.0): the key's group part
    // written as 0, so groups collide; =33: its primitive index as 0.
    if (meshMode) {
        char pv[8] = {};
        const int poison = GetEnvironmentVariableA("DXR_TIER11_SPLITPOISON", pv, sizeof(pv)) ? std::atoi(pv) : 0;
        // =38 (0.117.0): behind an amplification shader, the key's group the
        // mesh group's id as without one, so groups under different
        // amplification groups collide.
        if (poison == 38) {
            std::string o;
            for (const auto& l : llm::SplitLines(msOut)) {
                if (l == "  %sp.kgx = add i32 %sp.gl, 0") o += "  %sp.kgx = add i32 %sp.g0, 0\n";
                else if (l == "  %sp.kgyz = add i32 0, 0") o += "  %sp.kgyz = add i32 %sp.g1, 0\n";
                else o += l + "\n";
            }
            msOut = o;
        }
        // =41 (0.122.0): behind an amplification shader, the mesh shader not
        // split, the key without the amplification group, so mesh groups
        // under different ones collide; =42: without the mesh group's place
        // in its amplification group's grid.
        if (asKeyed && (poison == 41 || poison == 42)) {
            std::string o;
            for (const auto& l : llm::SplitLines(msOut)) {
                if (poison == 41 && l == "  %sp.kgx = add i32 %sp.kw0, 0") o += "  %sp.kgx = add i32 0, 0\n";
                else if (poison == 41 && l == "  %sp.kgyz = or i32 %sp.kw1, %sp.kl") o += "  %sp.kgyz = or i32 0, %sp.kl\n";
                else if (poison == 42 && l == "  %sp.kl = shl i32 %sp.l4, 16") o += "  %sp.kl = shl i32 0, 16\n";
                else if (poison == 42 && l == "  %sp.kh0 = lshr i32 %sp.l4, 16") o += "  %sp.kh0 = lshr i32 0, 16\n";
                else o += l + "\n";
            }
            msOut = o;
        }
        if (poison == 32 || poison == 33) {
            std::string o;
            for (const auto& l : llm::SplitLines(msOut)) {
                std::string x = l;
                if (x.find("@dx.op.storePrimitiveOutput.i32(i32 172, ") != std::string::npos) {
                    const bool col2 = x.find(", i8 2, i32 ") != std::string::npos;
                    if (poison == 32 && !col2) {
                        for (const char* v : { "i32 %sp.kgx,", "i32 %sp.kgyz," }) {
                            const size_t at = x.find(v);
                            if (at != std::string::npos) x.replace(at, std::strlen(v), "i32 0,");
                        }
                    }
                    if (poison == 33 && col2) {
                        const size_t at = x.find(", i8 2, i32 ");
                        const size_t end = x.find(',', at + 12);
                        if (end != std::string::npos) x.replace(at + 12, end - (at + 12), "0");
                    }
                }
                o += x + "\n";
            }
            msOut = o;
        }
    }
    if (!meshMode && !rq::InstanceVs(vsText, (gsMode || tess) ? vsRow : s.instRow, &vsOut, &err)) return fail(err);
    if (tess && !rq::HsInst(hsText, vsRow, hsRow, &hsOut, &err)) return fail(err);
    if (tess && !rq::DsTess(dsText, hsRow, dsRow, &dsOut, &err)) return fail(err);
    if (gsMode && !rq::GsKey(gsText, tess ? dsRow : vsRow, s.instRow, &gsOut, &err, tess)) return fail(err);
    // The pass-through's emit order (0.102.0): the 1070 hands a geometry
    // shader every tessellated triangle rotated by one against the order the
    // pipeline draws and streams out without one, so the order is measured
    // on the device (tess_order.h). DXR_TIER11_SPLITPOISON=21, for the suite:
    // emitted in input order, as 0.99.0 to 0.101.0 did.
    int rot = 0;
    if (tess && !gsMode && nv > 1) {
        const char* rwhy = nullptr;
        rot = tessorder::Rotation(dev, rq::HsDomain(hsText), rq::HsOutputPrimitive(hsText), &rwhy);
        if (rot < 0)
            return fail(std::string("behind tessellation, the order its geometry shader would get primitives in "
                                    "could not be measured: ") + (rwhy ? rwhy : "?"));
        char pv[8] = {};
        if (GetEnvironmentVariableA("DXR_TIER11_SPLITPOISON", pv, sizeof(pv)) && std::atoi(pv) == 21) rot = 0;
    }
    // With stream output (0.102.0) it may name any output of the domain
    // shader, so the pass-through carries all of them. =22, for the suite:
    // only what the pixel shader reads.
    bool allOut = in.soEntries != 0;
    {
        char pv[8] = {};
        if (GetEnvironmentVariableA("DXR_TIER11_SPLITPOISON", pv, sizeof(pv)) && std::atoi(pv) == 22) allOut = false;
    }
    if (tess && !gsMode && !rq::TessGs(dsOut, folded, dsRow, s.instRow, nv, &gsOut, &err, rot, allOut))
        return fail(err);
    std::vector<uint8_t> a, b, qb, vs, fpart, gsb, hsb, dsb, gsqb, hsqb, msb, msqb;
    if (meshMode && !AssembleParts(msOut, &msb, &err))
        return fail("the mesh shader writing the key does not assemble: " + err);
    if ((gsMode || tess) && !AssembleParts(gsOut, &gsb, &err))
        return fail("the geometry shader writing the key does not assemble: " + err);
    if (tess && !AssembleParts(hsOut, &hsb, &err))
        return fail("the hull shader passing the instance does not assemble: " + err);
    // The passes before the last (0.103.0): a geometry or hull shader runs a
    // fixed number of times, so its UAV writes happen in the last pass alone
    // (measured: gs_count counted 9 invocations for 3 when every pass wrote).
    // A vertex or domain shader's run count is the implementation's anyway
    // (the 1070 ran a vertex shader 1216 times for 578 vertices, 0.100.0).
    // DXR_TIER11_SPLITPOISON=27, for the suite: every pass writes.
    std::string gsQuiet = gsOut, hsQuiet = hsOut, msQuiet = msOut;
    bool quiet = true;
    {
        char pv[8] = {};
        if (GetEnvironmentVariableA("DXR_TIER11_SPLITPOISON", pv, sizeof(pv)) && std::atoi(pv) == 27) quiet = false;
    }
    if (quiet && (gsMode || tess) && !rq::QuietStage(gsOut, &gsQuiet, &err)) return fail(err);
    if (quiet && tess && !rq::QuietStage(hsOut, &hsQuiet, &err)) return fail(err);
    // A mesh shader runs a group once per pass too (0.108.0).
    if (quiet && meshMode && !rq::QuietStage(msOut, &msQuiet, &err)) return fail(err);
    // The keyed amplification shader (0.122.0): once a pass too.
    std::string asOut, asQuiet;
    std::vector<uint8_t> asb, asqb, asPlain;
    if (asKeyed) {
        if (!rq::AsKey(asText, &asOut, &err)) return fail("its amplification shader: " + err);
        asQuiet = asOut;
        if (quiet && !rq::QuietStage(asOut, &asQuiet, &err)) return fail(err);
        if (!AssembleParts(asOut, &asb, &err))
            return fail("the amplification shader writing its group after the payload does not assemble: " + err);
        if (asQuiet != asOut && !AssembleParts(asQuiet, &asqb, &err))
            return fail("the amplification shader without its UAV writes does not assemble: " + err);
        if (overAs && !AssembleParts(asText, &asPlain, &err))
            return fail("the amplification shader's part after its query: " + err);
    }
    if (msQuiet != msOut && !AssembleParts(msQuiet, &msqb, &err))
        return fail("the mesh shader without its UAV writes does not assemble: " + err);
    if (gsQuiet != gsOut && !AssembleParts(gsQuiet, &gsqb, &err))
        return fail("the geometry shader without its UAV writes does not assemble: " + err);
    if (hsQuiet != hsOut && !AssembleParts(hsQuiet, &hsqb, &err))
        return fail("the hull shader without its UAV writes does not assemble: " + err);
    if (tess && !AssembleParts(dsOut, &dsb, &err))
        return fail("the domain shader writing its domain point does not assemble: " + err);
    if (!AssembleParts(s.a, &a, &err)) return fail("the part before the query does not assemble: " + err);
    if (!AssembleParts(s.b, &b, &err)) return fail("the part after the query does not assemble: " + err);
    if (s.loops && !AssembleParts(s.f, &fpart, &err))
        return fail("the part writing the outputs does not assemble: " + err);
    if (!AssembleParts(s.q, &qb, &err)) return fail("the query part does not assemble: " + err);
    if (!meshMode && !AssembleParts(vsOut, &vs, &err))
        return fail("the vertex shader passing the instance does not assemble: " + err);

    auto* self = new (std::nothrow) Dxr11DrawPso();
    if (!self) return fail("out of memory");
    auto bail = [&](const std::string& w) { self->Release(); return fail(w); };
    if (over) {
        self->rs = over->rs;
        self->rs->AddRef();
        self->param = over->param;
        self->drawParam = over->drawParam;
        self->vsParam = over->vsParam;
        self->vsStage = over->vsStage;
        self->vsStage->AddRef();
    } else if (!ExtendForSplit(dev, in.rs, &self->rs, &self->param, &err, &self->drawParam)) {
        return bail(err);
    }
    self->K = s.K;
    self->key = s.nodeKey;
    self->so = in.soEntries != 0;
    self->addedGs = tess && !gsMode;
    self->meshDraw = meshMode;

    // Q: an ordinary RayQuery compute shader, lowered as any.
    D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
    cd.pRootSignature = self->rs;
    cd.CS.pShaderBytecode = qb.data();
    cd.CS.BytecodeLength = qb.size();
    cd.NodeMask = in.nodeMask;
    std::string qwhy;
    self->qCarrier = Dxr11RayQueryPso::TryCreate(dev, &cd, &qwhy);
    self->q = Dxr11RayQueryPso::From(self->qCarrier);
    if (!self->qCarrier || !self->q) return bail("the query part was not lowered: " + qwhy);

    auto hrText = [](const char* what, HRESULT hr) {
        char bf[112];
        std::snprintf(bf, sizeof(bf), "the driver did not create %s (hr=0x%08X)", what, (unsigned)hr);
        return std::string(bf);
    };
    const D3D12_SHADER_BYTECODE vsb{ vs.data(), vs.size() }, ab{ a.data(), a.size() }, bb{ b.data(), b.size() },
        fb{ fpart.data(), fpart.size() };
    DrawStages st;
    if (!meshMode) st.vs = vsb;
    if (meshMode) st.ms = D3D12_SHADER_BYTECODE{ msb.data(), msb.size() };
    if (asKeyed) st.as = D3D12_SHADER_BYTECODE{ asb.data(), asb.size() };
    else if (meshMode && over) st.as = over->as;
    st.gs = (gsMode || tess) ? D3D12_SHADER_BYTECODE{ gsb.data(), gsb.size() } : in.gs;
    if (tess) {
        st.hs = D3D12_SHADER_BYTECODE{ hsb.data(), hsb.size() };
        st.ds = D3D12_SHADER_BYTECODE{ dsb.data(), dsb.size() };
    }
    // The last pass's stages (0.103.0), the others' without their UAV writes.
    const DrawStages stLast = st;
    if (!gsqb.empty()) st.gs = D3D12_SHADER_BYTECODE{ gsqb.data(), gsqb.size() };
    if (!hsqb.empty()) st.hs = D3D12_SHADER_BYTECODE{ hsqb.data(), hsqb.size() };
    if (!msqb.empty()) st.ms = D3D12_SHADER_BYTECODE{ msqb.data(), msqb.size() };
    if (!asqb.empty()) st.as = D3D12_SHADER_BYTECODE{ asqb.data(), asqb.size() };
    auto with = [&](const D3D12_SHADER_BYTECODE& ps) { DrawStages t = st; t.ps = ps; return t; };
    // Pass 1 (and 0): part A, nothing written but the nodes, nothing tested.
    HRESULT hr = make(0, self->rs, with(ab), &self->pass1);
    if (FAILED(hr)) return bail(hrText("its first pass", hr));
    self->loops = s.loops;
    if (s.loops) {
        // The query in a loop (0.95.0): B every round as A runs, nothing
        // written but the nodes, nothing tested.
        hr = make(0, self->rs, with(bb), &self->passB);
        if (FAILED(hr)) return bail(hrText("its rounds' second pass", hr));
    }
    // Pass 2: the draw as the application made it, part B; with the query in
    // a loop, part F.
    {
        DrawStages t = stLast;
        t.ps = s.loops ? fb : bb;
        hr = make(1, self->rs, t, &self->pass2);
    }
    if (FAILED(hr)) return bail(hrText("its second pass", hr));
    // What the application holds: its own pipeline without the pixel shader.
    // Never drawn with.
    ID3D12PipelineState* carrier = nullptr;
    DrawStages app;
    // Over a vertex stage (0.101.0): its part B, on the shared signature (the
    // application's vertex shader is the Tier 1.1 one).
    app.vs = over && !meshMode ? D3D12_SHADER_BYTECODE{ vsPlain.data(), vsPlain.size() } : in.vs;
    app.ms = over && meshMode ? D3D12_SHADER_BYTECODE{ vsPlain.data(), vsPlain.size() } : in.ms;
    if (over && meshMode) app.as = overAs ? D3D12_SHADER_BYTECODE{ asPlain.data(), asPlain.size() } : over->as;
    app.hs = in.hs;
    app.ds = in.ds;
    app.gs = in.gs;
    hr = make(2, over ? self->rs : in.rs, app, &carrier);
    if (FAILED(hr) || !carrier) return bail(hrText("the carrier pipeline state", hr));
    {
        std::lock_guard<std::mutex> g(g_drawLock);
        g_draws[carrier] = self;
    }
    carrier->SetPrivateDataInterface(IID_Dxr11DrawPso, self);
    self->Release();   // the carrier holds it
    ProxyLog("[dxr-tier-11-proxy-log] RayQuery pixel shader SPLIT across its draw: %u dwords a node "
             "(%u values carried past the query)%s%s%s\n", s.K, s.stored, over && !meshMode ? ", over a RayQuery vertex shader's split" : "",
             s.loops ? ", the query in a loop: drawn in rounds, its outputs written by a last pass" : "",
             meshMode ? (overAs ? ", behind a RayQuery amplification shader's split, its part after the query "
                                  "putting its group after the payload, the mesh shader writing the key per primitive"
                         : asKeyed ? ", behind an amplification shader putting its group after the payload, the mesh "
                                     "shader writing the key per primitive"
                         : over ? ", over a RayQuery mesh shader's split, its part after the query writing the key "
                                  "per primitive" : ", behind a mesh shader writing the key per primitive")
             : tess ? (gsMode ? ", behind tessellation and its geometry shader"
                            : ", behind tessellation, a pass-through geometry shader added") : "");
    return carrier;
}
};

ID3D12PipelineState* Dxr11DrawPso::TryCreate(ID3D12Device5* dev, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc,
                                             std::string* why) {
    if (!desc) { *why = "a RayQuery pixel shader, split across its draw: no description"; return nullptr; }
    DrawIn in;
    in.rs = desc->pRootSignature;
    in.vs = desc->VS;
    in.ps = desc->PS;
    in.gs = desc->GS;
    in.hs = desc->HS;
    in.ds = desc->DS;
    in.soEntries = desc->StreamOutput.NumEntries;
    in.soRasterized = desc->StreamOutput.RasterizedStream;
    in.nodeMask = desc->NodeMask;
    return Dxr11DrawMaker::TryCreateDraw(dev, in, [&](int kind, ID3D12RootSignature* rs, const DrawStages& s,
                                      ID3D12PipelineState** out) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC d = *desc;
        d.pRootSignature = rs;
        d.VS = s.vs;
        d.HS = s.hs;
        d.DS = s.ds;
        d.GS = s.gs;
        d.PS = s.ps;
        d.CachedPSO = {};
        if (kind == 4) {
            // A vertex shader's passes before the query (plan step 6 c).
            d.StreamOutput = {};
            d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
            d.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
            kind = 0;
        }
        if (kind == 0) {
            d.BlendState.AlphaToCoverageEnable = FALSE;
            for (auto& rt : d.BlendState.RenderTarget) rt.RenderTargetWriteMask = 0;
            d.DepthStencilState.DepthEnable = FALSE;
            d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            d.DepthStencilState.StencilEnable = FALSE;
        }
        return dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(out));
    }, why);
}

// The stream form (0.97.0): each pass made from a copy of the application's
// own stream, its root signature, shaders and cached blob replaced and, for a
// pass that tests nothing, its blend and depth-stencil state too, appended
// where the stream leaves them at their defaults (which write and test).
static ID3D12PipelineState* StreamDraw(ID3D12Device5* dev, const D3D12_PIPELINE_STATE_STREAM_DESC* desc,
                                       std::string* why, const PixelOver* over);

ID3D12PipelineState* Dxr11DrawPso::TryCreateStream(ID3D12Device5* dev, const D3D12_PIPELINE_STATE_STREAM_DESC* desc,
                                                   std::string* why) {
    return StreamDraw(dev, desc, why, nullptr);
}

// The stream form's core; `over` a RayQuery mesh stage under the pixel split
// (0.109.0).
static ID3D12PipelineState* StreamDraw(ID3D12Device5* dev, const D3D12_PIPELINE_STATE_STREAM_DESC* desc,
                                       std::string* why, const PixelOver* over) {
    const psostream::Parsed p = psostream::Walk(desc);
    if (!p.complete) {
        *why = "a RayQuery pixel shader, split across its draw: its pipeline stream could not be read";
        return nullptr;
    }
    Microsoft::WRL::ComPtr<ID3D12Device2> dev2;
    if (!dev || FAILED(dev->QueryInterface(IID_PPV_ARGS(&dev2)))) {
        *why = "a RayQuery pixel shader, split across its draw: no ID3D12Device2";
        return nullptr;
    }
    DrawIn in;
    in.rs = p.rootSignature;
    in.vs = p.Shader("vertex");
    in.ps = p.Shader("pixel");
    in.gs = p.Shader("geometry");
    in.hs = p.Shader("hull");
    in.ds = p.Shader("domain");
    in.otherStage = p.Shader("mesh").pShaderBytecode || p.Shader("amplification").pShaderBytecode;
    in.ms = p.Shader("mesh");
    in.as = p.Shader("amplification");
    in.soEntries = p.soEntries;
    in.soRasterized = p.soRasterized;
    in.nodeMask = p.nodeMask;
    return Dxr11DrawMaker::TryCreateDraw(dev, in, [&](int kind, ID3D12RootSignature* rs, const DrawStages& sh,
                                      ID3D12PipelineState** out) -> HRESULT {
        const D3D12_SHADER_BYTECODE& vs = sh.vs;
        const D3D12_SHADER_BYTECODE& gs = sh.gs;
        const D3D12_SHADER_BYTECODE& ps = sh.ps;
        psostream::Stream st;
        if (!psostream::Copy(desc, &st)) return E_INVALIDARG;
        // Changed in place first: an append moves the bytes.
        if (auto* r = static_cast<ID3D12RootSignature**>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE)))
            *r = rs;
        else
            return E_INVALIDARG;   // a root signature only in the shaders: not seen created
        if (auto* v = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS))) *v = vs;
        auto* g = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS));
        if (g) *g = gs;
        if (auto* h = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS))) *h = sh.hs;
        if (auto* d = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS))) *d = sh.ds;
        if (auto* m = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS))) *m = sh.ms;
        // The shim's amplification shader (0.117.0), where one is given.
        if (sh.as.pShaderBytecode)
            if (auto* a = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS))) *a = sh.as;
        auto* f = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS));
        if (f) *f = ps;
        if (auto* c = static_cast<D3D12_CACHED_PIPELINE_STATE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO)))
            *c = {};
        if (kind == 4) {
            // A vertex shader's passes before the query (plan step 6 c): the
            // vertex shader alone (the other stages emptied above), points, no
            // stream output, no strip cut.
            if (auto* so = static_cast<D3D12_STREAM_OUTPUT_DESC*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_STREAM_OUTPUT)))
                *so = {};
            if (auto* ib = static_cast<D3D12_INDEX_BUFFER_STRIP_CUT_VALUE*>(
                    st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_IB_STRIP_CUT_VALUE)))
                *ib = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
            if (auto* t = static_cast<D3D12_PRIMITIVE_TOPOLOGY_TYPE*>(
                    st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY))) {
                *t = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
            } else {
                const D3D12_PRIMITIVE_TOPOLOGY_TYPE pt = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
                st.Append(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY, &pt);
                // The append moved the bytes: what was found is found again.
                f = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS));
                g = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS));
            }
            kind = 0;
        }
        bool blend = false, depth = false;
        // DXR_TIER11_SPLITPOISON=14, for the suite: the stream's passes that
        // should test nothing keep the application's blend and depth state.
        char pv[8] = {};
        if (GetEnvironmentVariableA("DXR_TIER11_SPLITPOISON", pv, sizeof(pv)) && std::atoi(pv) == 14) kind = 3;
        if (kind == 0) {
            if (auto* b = static_cast<D3D12_BLEND_DESC*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND))) {
                b->AlphaToCoverageEnable = FALSE;
                for (auto& rt : b->RenderTarget) rt.RenderTargetWriteMask = 0;
                blend = true;
            }
            if (auto* d = static_cast<D3D12_DEPTH_STENCIL_DESC*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL))) {
                d->DepthEnable = FALSE; d->DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO; d->StencilEnable = FALSE;
                depth = true;
            }
            if (auto* d = static_cast<D3D12_DEPTH_STENCIL_DESC1*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1))) {
                d->DepthEnable = FALSE; d->DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO; d->StencilEnable = FALSE;
                d->DepthBoundsTestEnable = FALSE;
                depth = true;
            }
#ifdef __ID3D12Device10_INTERFACE_DEFINED__
            if (auto* d = static_cast<D3D12_DEPTH_STENCIL_DESC2*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL2))) {
                d->DepthEnable = FALSE; d->DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO; d->StencilEnable = FALSE;
                d->DepthBoundsTestEnable = FALSE;
                depth = true;
            }
#endif
        }
        if (!f && ps.pShaderBytecode) st.Append(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, &ps);
        // The pass-through geometry shader behind tessellation (0.99.0).
        if (!g && gs.pShaderBytecode) st.Append(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS, &gs);
        if (kind == 0 && !blend) {
            // The default blend state writes every channel.
            D3D12_BLEND_DESC b{};
            for (auto& rt : b.RenderTarget) {
                rt.SrcBlend = rt.SrcBlendAlpha = D3D12_BLEND_ONE;
                rt.DestBlend = rt.DestBlendAlpha = D3D12_BLEND_ZERO;
                rt.BlendOp = rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                rt.LogicOp = D3D12_LOGIC_OP_NOOP;
                rt.RenderTargetWriteMask = 0;
            }
            st.Append(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND, &b);
        }
        if (kind == 0 && !depth) {
            // The default depth-stencil state tests and writes depth.
            D3D12_DEPTH_STENCIL_DESC d{};
            d.DepthEnable = FALSE;
            d.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            d.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
            d.StencilEnable = FALSE;
            d.StencilReadMask = d.StencilWriteMask = 0xFF;
            for (auto* f2 : { &d.FrontFace, &d.BackFace }) {
                f2->StencilFailOp = f2->StencilDepthFailOp = f2->StencilPassOp = D3D12_STENCIL_OP_KEEP;
                f2->StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            }
            st.Append(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL, &d);
        }
        D3D12_PIPELINE_STATE_STREAM_DESC sd = st.Desc();
        return dev2->CreatePipelineState(&sd, IID_PPV_ARGS(out));
    }, why, over);
}

// A RayQuery mesh shader (0.104.0, plan step 6): its inputs are its group and
// thread ids (and an amplification shader's payload, the next part), which a
// compute shader has too, so it is split at its query as one is (0.84.0): A
// a compute shader over the same groups, the query part lowered, B the mesh
// shader resuming from its thread's place in the scratch buffer. A draws
// nothing and B is the application's DispatchMesh, so a mesh shader's work is
// done once, where it was. The shim's knob DXR_TIER11_ASTIER10 tests it on
// WARP: no Tier 1.0 card here has mesh shaders.
ID3D12PipelineState* Dxr11DrawPso::TryCreateMesh(ID3D12Device5* dev, const D3D12_PIPELINE_STATE_STREAM_DESC* desc,
                                                 std::string* why) {
    auto fail = [&](const std::string& w) -> ID3D12PipelineState* {
        *why = "a RayQuery mesh or amplification shader, split at its query: " + w;
        return nullptr;
    };
    const psostream::Parsed p = psostream::Walk(desc);
    if (!p.complete) return fail("its pipeline stream could not be read");
    Microsoft::WRL::ComPtr<ID3D12Device2> dev2;
    if (!dev || FAILED(dev->QueryInterface(IID_PPV_ARGS(&dev2)))) return fail("no ID3D12Device2");
    const D3D12_SHADER_BYTECODE ms = p.Shader("mesh"), as = p.Shader("amplification"), px = p.Shader("pixel");
    auto usesRq = [](const D3D12_SHADER_BYTECODE& b) {
        return b.pShaderBytecode && Dxr11ContainerUsesRayQuery(b.pShaderBytecode, (SIZE_T)b.BytecodeLength);
    };
    // A RayQuery amplification shader (0.110.0) is split as a mesh shader is:
    // A and Q compute over its groups, B the amplification shader again.
    const bool ampQ = usesRq(as), meshQ = usesRq(ms);
    // Both (0.118.0): the mesh shader's split behind the amplification
    // shader's, whose part B is the capture. `asOnly`: the amplification
    // shader is the stage split.
    const bool chain = ampQ && meshQ, asOnly = ampQ && !meshQ;
    // Behind an amplification shader (0.113.0): the payload crosses into the
    // split through the shim's capture and its own amplification shader.
    const bool fedAs = as.pShaderBytecode && meshQ;
    if (!ampQ && !meshQ) return fail("neither its mesh nor its amplification shader uses RayQuery");
    if (!ms.pShaderBytecode) return fail("no mesh shader");
    // Beside a RayQuery pixel shader (0.109.0): this is the mesh stage, its
    // scratch buffer at u1, and the pixel shader is split over its part B (or
    // F), as a vertex stage's is (0.101.0).
    const bool both = usesRq(px);
    // All three (0.121.0): the amplification stage's pending as in front of a
    // RayQuery mesh shader alone, then the mesh and pixel stages as behind a
    // plain amplification shader (0.117.0). In front of a plain mesh shader
    // (0.122.0) the amplification stage at u1, the pixel split's passes behind
    // its part B (or F), keyed.
    if (!p.rootSignature) return fail("its root signature is only in its shaders, not seen created");
    const D3D12_SHADER_BYTECODE& stage = asOnly ? as : ms;
    std::string text, folded, err;
    if (!dxch::Disassemble(stage.pShaderBytecode, (size_t)stage.BytecodeLength, &text, &err))
        return fail("it could not be disassembled: " + err);
    if (!rq::FoldNvapi(llm::Normalize(text), &folded, &err)) return fail(err);
    const rq::SplitResult s = rq::SplitAtQuery(folded);
    if (!s.ok) return fail(s.error);
    if (!s.mesh || s.amp != asOnly)
        return fail(asOnly ? "the split did not take it for an amplification shader" : "the split did not take it for a mesh shader");
    if (fedAs && !s.asFed)
        return fail("a RayQuery mesh shader declaring no payload behind an amplification shader (D3D12 refuses that "
                    "pipeline too: the payload sizes differ)");
    // The amplification shader's capture and the shim's own (0.113.0).
    std::vector<uint8_t> capBytes, replayBytes;
    // A RayQuery amplification shader in front (0.118.0): its parts A and Q,
    // its dwords a thread and a group, its threads.
    std::vector<uint8_t> asABytes, asQBytes;
    unsigned asK = 0, asG = 0, asNT = 0;
    // Its query in a loop (0.119.0): its part B too, compute in the rounds,
    // and the capture made from its part F.
    std::vector<uint8_t> asBBytes;
    bool asLoops = false;
    if (fedAs) {
        std::string at, an, ct, rt;
        unsigned cpb = 0, rpb = 0;
        if (!dxch::Disassemble(as.pShaderBytecode, (size_t)as.BytecodeLength, &at, &err))
            return fail("its amplification shader could not be disassembled: " + err);
        an = llm::Normalize(at);
        if (chain) {
            // Split as a RayQuery amplification shader alone is (0.110.0), its
            // scratch buffer at u1; its part B, which would dispatch the mesh
            // groups, is the capture instead.
            std::string afold;
            if (!rq::FoldNvapi(an, &afold, &err)) return fail("its amplification shader: " + err);
            const rq::SplitResult sa = rq::SplitAtQuery(afold);
            if (!sa.ok) return fail("its amplification shader: " + sa.error);
            if (!sa.mesh || !sa.amp) return fail("the split did not take its amplification shader for one");
            asLoops = sa.loops;
            // With its query in a loop (0.119.0) B runs in compute in the
            // rounds, as a looping amplification shader's alone (0.111.0),
            // and part F, which would dispatch the mesh groups, is the capture.
            std::string aa = sa.a, aq = sa.q, ab = sa.b, af = sa.f;
            // DXR_TIER11_SPLITPOISON=34, as below: the capture never copies
            // the groupshared memory saved back in.
            char pv[8] = {};
            if (GetEnvironmentVariableA("DXR_TIER11_SPLITPOISON", pv, sizeof(pv)) && std::atoi(pv) == 34) {
                static const std::regex kIn(R"RX(^  store \S+ %sp\.x\d+, \S+ addrspace\(3\)\*)RX");
                for (std::string* t : { &ab, &af }) {
                    std::string o;
                    for (const auto& l : llm::SplitLines(*t))
                        if (!std::regex_search(l, kIn)) o += l + "\n";
                    *t = o;
                }
            }
            if (!rq::ScratchRegister(std::string(aa), 1, &aa, &err) || !rq::ScratchRegister(std::string(aq), 1, &aq, &err) ||
                (asLoops && !rq::ScratchRegister(std::string(ab), 1, &ab, &err)))
                return fail(err);
            if (!rq::AsCapturePart(asLoops ? af : ab, &ct, &cpb, &err))
                return fail("its amplification shader's capture: " + err);
            if (asLoops && !AssembleParts(ab, &asBBytes, &err))
                return fail("its amplification shader's part after the query does not assemble: " + err);
            if (!AssembleParts(aa, &asABytes, &err))
                return fail("its amplification shader's part before the query does not assemble: " + err);
            if (!AssembleParts(aq, &asQBytes, &err))
                return fail("its amplification shader's query part does not assemble: " + err);
            asK = sa.K;
            asG = sa.G;
            asNT = sa.threads[0] * sa.threads[1] * sa.threads[2];
        } else if (!rq::AsCapture(an, &ct, &cpb, &err)) {
            return fail("its amplification shader's capture: " + err);
        }
        if (!rq::AsReplay(an, s.K, s.threads[0] * s.threads[1] * s.threads[2], s.G, &rt, &rpb, &err))
            return fail("the shim's amplification shader: " + err);
        if (cpb != s.payBytes)
            return fail("its amplification and mesh shaders' payload types differ in size (" + std::to_string(cpb) +
                        " and " + std::to_string(s.payBytes) + " bytes)");
        // Beside a RayQuery pixel shader (0.117.0): the mesh stage's scratch
        // buffer at u1, for the capture and the replay as for its parts.
        if (both && ((!chain && !rq::ScratchRegister(std::string(ct), 1, &ct, &err)) ||
                     !rq::ScratchRegister(std::string(rt), 1, &rt, &err)))
            return fail(err);
        if (!AssembleParts(ct, &capBytes, &err)) return fail("its amplification shader's capture does not assemble: " + err);
        if (!AssembleParts(rt, &replayBytes, &err)) return fail("the shim's amplification shader does not assemble: " + err);
    }
    // DXR_TIER11_SPLITPOISON=29, for the suite (0.105.0): the flag of a mesh
    // output moved from an if-then arm to the query's exit swapped, so it
    // runs for exactly the threads that did not write it.
    std::string ta = s.a, tq = s.q, tb = s.b;
    {
        char pv[8] = {};
        if (GetEnvironmentVariableA("DXR_TIER11_SPLITPOISON", pv, sizeof(pv)) && std::atoi(pv) == 29)
            for (std::string* t : { &ta, &tq, &tb }) {
                std::string o;
                for (const auto& l : llm::SplitLines(*t)) {
                    std::string x = l;
                    if (x.rfind("  %sp.mf", 0) == 0 && x.find(" = phi i1 [ ") != std::string::npos) {
                        const size_t a1 = x.find("[ true, "), a2 = x.find("[ false, ");
                        if (a1 != std::string::npos && a2 != std::string::npos) {
                            x.replace(a2, 9, "[ true, ");
                            x.replace(a1, 8, "[ false, ");
                        }
                    }
                    o += x + "\n";
                }
                *t = o;
            }
    }
    std::string tf = s.f;   // part F (0.106.0)
    // DXR_TIER11_SPLITPOISON=34, for the suite (0.110.0): part B never copies
    // the groupshared memory A saved back in (an amplification shader's
    // payload struct, a field at a time): its copy-in stores dropped.
    {
        char pv[8] = {};
        if (GetEnvironmentVariableA("DXR_TIER11_SPLITPOISON", pv, sizeof(pv)) && std::atoi(pv) == 34) {
            static const std::regex kIn(R"RX(^  store \S+ %sp\.x\d+, \S+ addrspace\(3\)\*)RX");
            // And part F's (0.111.0): an amplification shader's payload, with
            // its query in a loop, reaches F only through it.
            for (std::string* t : { &tb, &tf }) {
                std::string o;
                for (const auto& l : llm::SplitLines(*t))
                    if (!std::regex_search(l, kIn)) o += l + "\n";
                *t = o;
            }
        }
    }
    // DXR_TIER11_SPLITPOISON=30, for the suite (0.106.0): part F of a query
    // in a loop runs every logged mesh op whether its word says it ran or not.
    {
        char pv[8] = {};
        if (s.loops && GetEnvironmentVariableA("DXR_TIER11_SPLITPOISON", pv, sizeof(pv)) && std::atoi(pv) == 30) {
            std::string o;
            for (const auto& l : llm::SplitLines(tf)) {
                std::string x = l;
                const size_t at = x.find(" = icmp ne i32 %sp.mw");
                if (x.rfind("  %sp.mc", 0) == 0 && at != std::string::npos) x = x.substr(0, at) + " = icmp eq i32 0, 0";
                o += x + "\n";
            }
            tf = o;
        }
    }
    if (both && (!rq::ScratchRegister(std::string(ta), 1, &ta, &err) ||
                 !rq::ScratchRegister(std::string(tb), 1, &tb, &err) ||
                 !rq::ScratchRegister(std::string(tq), 1, &tq, &err) ||
                 (s.loops && !rq::ScratchRegister(std::string(tf), 1, &tf, &err))))
        return fail(err);
    std::vector<uint8_t> a, b, qb, fb;
    if (!AssembleParts(ta, &a, &err)) return fail("the part before the query does not assemble: " + err);
    if (!AssembleParts(tb, &b, &err)) return fail("the part after the query does not assemble: " + err);
    if (!AssembleParts(tq, &qb, &err)) return fail("the query part does not assemble: " + err);
    if (s.loops && !AssembleParts(tf, &fb, &err)) return fail("its part F does not assemble: " + err);

    auto* self = new (std::nothrow) Dxr11DrawPso();
    if (!self) return fail("out of memory");
    auto bail = [&](const std::string& w) { self->Release(); return fail(w); };
    UINT pixelParam = 0, vsParam = 0;
    const bool two = both || chain;   // two scratch buffers, u0 and u1
    if (!ExtendForSplit(dev, p.rootSignature, &self->rs, two ? &pixelParam : &self->param, &err,
                        two ? &self->drawParam : nullptr, two ? &vsParam : nullptr))
        return bail(err);
    if (both) self->param = vsParam;
    // A RayQuery amplification shader in front (0.118.0): the mesh stage at
    // u0, the amplification stage at u1. Beside a RayQuery pixel shader
    // (0.121.0) the mesh stage stays at u1 (the pixel stage at u0): the
    // amplification stage's pending is over before either runs.
    if (chain) {
        if (!both) self->param = pixelParam;
        self->asParam = vsParam;
    }
    self->mesh = true;
    self->K = s.K;
    self->G = s.G;
    self->NT = s.threads[0] * s.threads[1] * s.threads[2];
    D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
    cd.pRootSignature = self->rs;
    cd.CS.pShaderBytecode = qb.data();
    cd.CS.BytecodeLength = qb.size();
    cd.NodeMask = p.nodeMask;
    std::string qwhy;
    self->qCarrier = Dxr11RayQueryPso::TryCreate(dev, &cd, &qwhy);
    self->q = Dxr11RayQueryPso::From(self->qCarrier);
    if (!self->qCarrier || !self->q) return bail("the query part was not lowered: " + qwhy);
    cd.CS.pShaderBytecode = a.data();
    cd.CS.BytecodeLength = a.size();
    HRESULT hr = dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&self->pass1));
    if (FAILED(hr)) return bail("the driver did not create its part before the query");
    if (fedAs) {
        cd.CS.pShaderBytecode = capBytes.data();
        cd.CS.BytecodeLength = capBytes.size();
        hr = dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&self->asCapture));
        if (FAILED(hr)) return bail("the driver did not create its amplification shader's capture");
        self->asFed = true;
        self->payBytes = s.payBytes;
        if (chain && asLoops) {
            // Its query in a loop (0.119.0): a stage of its own, a looping
            // split as the mesh stage's is below, on the same root signature
            // with its scratch buffer at u1; part F the capture.
            auto* st = new (std::nothrow) Dxr11DrawPso();
            if (!st) return bail("out of memory");
            self->asStage = st;
            st->rs = self->rs; st->rs->AddRef();
            st->param = self->asParam;
            st->mesh = true;
            st->loops = true;
            st->K = asK; st->G = asG; st->NT = asNT;
            st->capStage = true;
            st->capParam = pixelParam;
            st->asCapture = self->asCapture; st->asCapture->AddRef();
            st->payBytes = s.payBytes;
            cd.CS.pShaderBytecode = asABytes.data();
            cd.CS.BytecodeLength = asABytes.size();
            hr = dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&st->pass1));
            if (FAILED(hr)) return bail("the driver did not create its amplification shader's part before the query");
            cd.CS.pShaderBytecode = asBBytes.data();
            cd.CS.BytecodeLength = asBBytes.size();
            hr = dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&st->passB));
            if (FAILED(hr)) return bail("the driver did not create its amplification shader's part after the query");
            cd.CS.pShaderBytecode = asQBytes.data();
            cd.CS.BytecodeLength = asQBytes.size();
            std::string aqwhy;
            st->qCarrier = Dxr11RayQueryPso::TryCreate(dev, &cd, &aqwhy);
            st->q = Dxr11RayQueryPso::From(st->qCarrier);
            if (!st->qCarrier || !st->q) return bail("its amplification shader's query part was not lowered: " + aqwhy);
            auto asp = std::make_shared<Dxr11RayQueryPso::SplitParts>();
            asp->a = st->pass1; asp->a->AddRef();
            asp->b = st->passB; asp->b->AddRef();
            asp->rs = st->rs; asp->rs->AddRef();
            asp->param = st->param;
            asp->K = asK;
            asp->G = asG;
            asp->NT = asNT;
            asp->loops = true;
            st->meshSplit = asp;
            self->asK = asK;
            self->asG = asG;
            self->asNT = asNT;
        } else if (chain) {
            cd.CS.pShaderBytecode = asABytes.data();
            cd.CS.BytecodeLength = asABytes.size();
            hr = dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&self->asA));
            if (FAILED(hr)) return bail("the driver did not create its amplification shader's part before the query");
            cd.CS.pShaderBytecode = asQBytes.data();
            cd.CS.BytecodeLength = asQBytes.size();
            std::string aqwhy;
            self->asQCarrier = Dxr11RayQueryPso::TryCreate(dev, &cd, &aqwhy);
            self->asQ = Dxr11RayQueryPso::From(self->asQCarrier);
            if (!self->asQCarrier || !self->asQ)
                return bail("its amplification shader's query part was not lowered: " + aqwhy);
            self->asK = asK;
            self->asG = asG;
            self->asNT = asNT;
            // An indirect DispatchMesh of the pair (0.120.0): the same parts
            // as a stage of its own, run at submit once a command's grid is
            // read (A, the query, then part B the capture).
            auto* st = new (std::nothrow) Dxr11DrawPso();
            if (!st) return bail("out of memory");
            self->asStage = st;
            st->rs = self->rs; st->rs->AddRef();
            st->param = self->asParam;
            st->mesh = true;
            st->K = asK; st->G = asG; st->NT = asNT;
            st->capStage = true;
            st->capParam = pixelParam;
            st->asCapture = self->asCapture; st->asCapture->AddRef();
            st->payBytes = s.payBytes;
            st->pass1 = self->asA; st->pass1->AddRef();
            st->qCarrier = self->asQCarrier; st->qCarrier->AddRef();
            st->q = self->asQ;
            auto asp = std::make_shared<Dxr11RayQueryPso::SplitParts>();
            asp->a = st->pass1; asp->a->AddRef();
            asp->rs = st->rs; asp->rs->AddRef();
            asp->param = st->param;
            asp->K = asK;
            asp->G = asG;
            asp->NT = asNT;
            st->meshSplit = asp;
        }
    }
    // The query in a loop (0.106.0): B a compute shader too, the rounds a
    // compute split's; the mesh pipeline gets part F instead.
    if (s.loops) {
        cd.CS.pShaderBytecode = b.data();
        cd.CS.BytecodeLength = b.size();
        hr = dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&self->passB));
        if (FAILED(hr)) return bail("the driver did not create its part after the query");
        self->loops = true;
        auto sp = std::make_shared<Dxr11RayQueryPso::SplitParts>();
        sp->a = self->pass1; sp->a->AddRef();
        sp->b = self->passB; sp->b->AddRef();
        sp->rs = self->rs; sp->rs->AddRef();
        sp->param = self->param;
        sp->K = s.K;
        sp->G = s.G;
        sp->NT = self->NT;
        sp->loops = true;
        self->meshSplit = sp;
        b = fb;
    } else {
        // Without a loop, the parts an indirect DispatchMesh runs at submit
        // (0.107.0): A and the query, then the mesh pipeline with B; no B
        // compute shader.
        auto sp = std::make_shared<Dxr11RayQueryPso::SplitParts>();
        sp->a = self->pass1; sp->a->AddRef();
        sp->rs = self->rs; sp->rs->AddRef();
        sp->param = self->param;
        sp->K = s.K;
        sp->G = s.G;
        sp->NT = self->NT;
        self->meshSplit = sp;
    }
    if (both) {
        // The pixel stage (0.109.0): the pixel shader's split over the mesh
        // pipeline with this stage's part B (or F) as its mesh shader, on the
        // same root signature. It holds this stage; the application holds its
        // carrier. Its indirect DispatchMesh captures with this stage's
        // capture pipeline, made below first. Behind an amplification shader
        // (0.117.0) the counts are its groups, as below, and every pass of the
        // pixel stage runs behind the shim's amplification shader.
        const bool capAs = ampQ || fedAs;
        HRESULT hc = capAs ? dev->CreateRootSignature(0, g_groupCountAS, sizeof(g_groupCountAS), IID_PPV_ARGS(&self->meshCountRs))
                           : dev->CreateRootSignature(0, g_groupCountMS, sizeof(g_groupCountMS), IID_PPV_ARGS(&self->meshCountRs));
        if (FAILED(hc)) return bail("the driver did not create its group count capture's root signature");
        {
            psostream::Stream st;
            if (!psostream::Copy(desc, &st)) return bail("its group count capture's stream could not be copied");
            auto* r = static_cast<ID3D12RootSignature**>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE));
            auto* m = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS));
            if (!r || !m) return bail("its group count capture's stream has no root signature or mesh shader");
            *r = self->meshCountRs;
            *m = capAs ? D3D12_SHADER_BYTECODE{ g_groupCountASMS, sizeof(g_groupCountASMS) }
                       : D3D12_SHADER_BYTECODE{ g_groupCountMS, sizeof(g_groupCountMS) };
            if (capAs) {
                auto* a = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS));
                if (!a) return bail("its group count capture's stream has no amplification shader");
                *a = D3D12_SHADER_BYTECODE{ g_groupCountAS, sizeof(g_groupCountAS) };
            }
            if (auto* ps = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS))) *ps = {};
            if (auto* c = static_cast<D3D12_CACHED_PIPELINE_STATE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO)))
                *c = {};
            D3D12_PIPELINE_STATE_STREAM_DESC sd = st.Desc();
            hc = dev2->CreatePipelineState(&sd, IID_PPV_ARGS(&self->meshCount));
            if (FAILED(hc)) return bail("the driver did not create its group count capture's pipeline");
        }
        PixelOver over;
        over.vsText = s.loops ? tf : tb;
        over.rs = self->rs;
        over.param = pixelParam;
        over.drawParam = self->drawParam;
        over.vsParam = vsParam;
        over.vsStage = self;
        if (fedAs) over.as = D3D12_SHADER_BYTECODE{ replayBytes.data(), replayBytes.size() };
        if (asOnly) over.asText = over.vsText;
        std::string pwhy;
        ID3D12PipelineState* carrier = StreamDraw(dev, desc, &pwhy, &over);
        self->Release();
        if (!carrier) return fail("its pixel shader: " + pwhy);
        ProxyLog("[dxr-tier-11-proxy-log] RayQuery %s shader SPLIT at its query%s beside a RayQuery pixel shader: %u "
                 "dwords a thread (%u values stored), %u a group, numthreads(%u,%u,%u)%s; the pixel shader split over "
                 "its part after the query\n", asOnly ? "amplification" : "mesh",
                 fedAs ? " behind an amplification shader, its payload captured," : "",
                 s.K, s.stored, s.G, s.threads[0], s.threads[1], s.threads[2],
                 s.loops ? ", in a loop: rounds at submit, then part F" : "");
        return carrier;
    }
    // Part B: the application's stream, its mesh shader (or amplification
    // shader, 0.110.0) and root signature replaced, its cached blob dropped.
    auto makeB = [&](ID3D12PipelineState** out) -> HRESULT {
        psostream::Stream st;
        if (!psostream::Copy(desc, &st)) return E_INVALIDARG;
        auto* r = static_cast<ID3D12RootSignature**>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE));
        auto* m = static_cast<D3D12_SHADER_BYTECODE*>(
            st.Find(asOnly ? D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS : D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS));
        if (!r || !m) return E_INVALIDARG;
        *r = self->rs;
        *m = D3D12_SHADER_BYTECODE{ b.data(), b.size() };
        // Behind an amplification shader (0.113.0): the shim's, replaying
        // the capture with the key after the payload.
        if (fedAs) {
            auto* a = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS));
            if (!a) return E_INVALIDARG;
            *a = D3D12_SHADER_BYTECODE{ replayBytes.data(), replayBytes.size() };
        }
        if (auto* c = static_cast<D3D12_CACHED_PIPELINE_STATE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO)))
            *c = {};
        D3D12_PIPELINE_STATE_STREAM_DESC sd = st.Desc();
        return dev2->CreatePipelineState(&sd, IID_PPV_ARGS(out));
    };
    hr = makeB(&self->pass2);
    if (FAILED(hr)) return bail("the driver did not create its part after the query");
    // An indirect DispatchMesh's group count capture (0.107.0): the
    // application's stream again, its mesh shader the capture's, its pixel
    // shader dropped, on the capture's root signature.
    // With an amplification shader (0.110.0) the counts are its groups: the
    // capture is an amplification shader dispatching no mesh groups, beside a
    // mesh shader of the same payload. Behind one (0.114.0) the same: its
    // groups are the amplification shader's.
    const bool capAs = ampQ || fedAs;
    hr = capAs ? dev->CreateRootSignature(0, g_groupCountAS, sizeof(g_groupCountAS), IID_PPV_ARGS(&self->meshCountRs))
              : dev->CreateRootSignature(0, g_groupCountMS, sizeof(g_groupCountMS), IID_PPV_ARGS(&self->meshCountRs));
    if (FAILED(hr)) return bail("the driver did not create its group count capture's root signature");
    {
        psostream::Stream st;
        if (!psostream::Copy(desc, &st)) return bail("its group count capture's stream could not be copied");
        auto* r = static_cast<ID3D12RootSignature**>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE));
        auto* m = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS));
        if (!r || !m) return bail("its group count capture's stream has no root signature or mesh shader");
        *r = self->meshCountRs;
        *m = capAs ? D3D12_SHADER_BYTECODE{ g_groupCountASMS, sizeof(g_groupCountASMS) }
                   : D3D12_SHADER_BYTECODE{ g_groupCountMS, sizeof(g_groupCountMS) };
        if (capAs) {
            auto* a = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS));
            if (!a) return bail("its group count capture's stream has no amplification shader");
            *a = D3D12_SHADER_BYTECODE{ g_groupCountAS, sizeof(g_groupCountAS) };
        }
        if (auto* ps = static_cast<D3D12_SHADER_BYTECODE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS))) *ps = {};
        if (auto* c = static_cast<D3D12_CACHED_PIPELINE_STATE*>(st.Find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO)))
            *c = {};
        D3D12_PIPELINE_STATE_STREAM_DESC sd = st.Desc();
        hr = dev2->CreatePipelineState(&sd, IID_PPV_ARGS(&self->meshCount));
        if (FAILED(hr)) return bail("the driver did not create its group count capture's pipeline");
    }
    // What the application holds: part B's pipeline again, never drawn with.
    ID3D12PipelineState* carrier = nullptr;
    hr = makeB(&carrier);
    if (FAILED(hr) || !carrier) return bail("the driver did not create the carrier pipeline state");
    {
        std::lock_guard<std::mutex> g(g_drawLock);
        g_draws[carrier] = self;
    }
    carrier->SetPrivateDataInterface(IID_Dxr11DrawPso, self);
    self->Release();
    ProxyLog("[dxr-tier-11-proxy-log] RayQuery %s shader SPLIT at its query%s: %u dwords a thread (%u values "
             "stored), %u a group%s, numthreads(%u,%u,%u)%s\n", asOnly ? "amplification" : "mesh",
             chain && asLoops ? " behind a RayQuery amplification shader with its query in a loop, split too: "
                                      "rounds at submit, its part F the capture"
             : chain ? " behind a RayQuery amplification shader, split too, its part after the query the capture"
             : fedAs ? " behind an amplification shader, its payload captured" : "", s.K, s.stored, s.G,
             s.saved.empty() ? "" : " (groupshared saved across the query)", s.threads[0], s.threads[1],
             s.threads[2], s.loops ? ", in a loop: rounds at submit, then part F" : "");
    return carrier;
}
