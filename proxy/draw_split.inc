// --- a RayQuery pixel shader, split across its draw (0.91.0, plan step 6) ---
// Included at the end of rq_pipeline.cpp, whose helpers it uses (the split's
// assembly and root signature extension).

#include "draw_count_cs.h"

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
    if (m_countSig) m_countSig->Release();
    if (m_countPso) m_countPso->Release();
    if (m_countRs) m_countRs->Release();
    if (pass1) pass1->Release();
    if (pass2) pass2->Release();
    if (passB) passB->Release();
    if (qCarrier) qCarrier->Release();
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
};

void Dxr11DrawPso::TagSignature(ID3D12CommandSignature* sig, const D3D12_COMMAND_SIGNATURE_DESC* desc,
                                ID3D12RootSignature* rootSig) {
    if (!sig || !desc) return;
    bool draw = false, roots = false;
    for (UINT i = 0; i < desc->NumArgumentDescs; ++i)
        switch (desc->pArgumentDescs[i].Type) {
        case D3D12_INDIRECT_ARGUMENT_TYPE_DRAW:
        case D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED: draw = true; break;
        case D3D12_INDIRECT_ARGUMENT_TYPE_VERTEX_BUFFER_VIEW:
        case D3D12_INDIRECT_ARGUMENT_TYPE_INDEX_BUFFER_VIEW: break;   // the vertex stage's input only
        default: roots = true; break;   // constants or a root view: the pipeline's root arguments
        }
    if (!draw) return;
    DrawSigTag t{ desc->ByteStride, (roots || rootSig) ? 1u : 0u };
    sig->SetPrivateData(kDrawSignatureTag, sizeof(t), &t);
}

bool Dxr11DrawPso::DrawSignature(ID3D12CommandSignature* sig, UINT* stride, bool* rootArgs) {
    if (!sig) return false;
    DrawSigTag t{};
    UINT size = sizeof(t);
    if (FAILED(sig->GetPrivateData(kDrawSignatureTag, &size, &t)) || size != sizeof(t)) return false;
    *stride = t.stride;
    *rootArgs = t.rootArgs != 0;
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

ID3D12PipelineState* Dxr11DrawPso::TryCreate(ID3D12Device5* dev, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc,
                                             std::string* why) {
    auto fail = [&](const std::string& w) -> ID3D12PipelineState* {
        *why = "a RayQuery pixel shader, split across its draw: " + w;
        return nullptr;
    };
    if (!dev || !desc || !desc->PS.pShaderBytecode) return fail("no pixel shader");
    if (desc->GS.pShaderBytecode || desc->HS.pShaderBytecode || desc->DS.pShaderBytecode)
        return fail("behind a geometry or tessellation stage, whose SV_PrimitiveID is not the draw's");
    if (desc->StreamOutput.NumEntries) return fail("with stream output, which would be written three times");
    std::string text, folded, err;
    if (!dxch::Disassemble(desc->PS.pShaderBytecode, (size_t)desc->PS.BytecodeLength, &text, &err))
        return fail("it could not be disassembled: " + err);
    if (!rq::FoldNvapi(llm::Normalize(text), &folded, &err)) return fail(err);
    // The vertex shader passes the instance on (0.92.0): SV_PrimitiveID
    // starts again each instance, so the key needs it, and nothing in a pixel
    // shader gives it. Its row is past the vertex shader's outputs.
    if (!desc->VS.pShaderBytecode) return fail("no vertex shader");
    std::string vsText;
    if (!dxch::Disassemble(desc->VS.pShaderBytecode, (size_t)desc->VS.BytecodeLength, &vsText, &err))
        return fail("its vertex shader could not be disassembled: " + err);
    vsText = llm::Normalize(vsText);
    const rq::SplitResult s = rq::SplitAtQuery(folded, rq::VsOutputRows(vsText));
    if (!s.ok) return fail(s.error);
    if (!s.pixel) return fail("the split did not take it for a pixel shader");
    std::string vsOut;
    if (!rq::InstanceVs(vsText, s.instRow, &vsOut, &err)) return fail(err);
    std::vector<uint8_t> a, b, qb, vs, fpart;
    if (!AssembleParts(s.a, &a, &err)) return fail("the part before the query does not assemble: " + err);
    if (!AssembleParts(s.b, &b, &err)) return fail("the part after the query does not assemble: " + err);
    if (s.loops && !AssembleParts(s.f, &fpart, &err))
        return fail("the part writing the outputs does not assemble: " + err);
    if (!AssembleParts(s.q, &qb, &err)) return fail("the query part does not assemble: " + err);
    if (!AssembleParts(vsOut, &vs, &err)) return fail("the vertex shader passing the instance does not assemble: " + err);

    auto* self = new (std::nothrow) Dxr11DrawPso();
    if (!self) return fail("out of memory");
    auto bail = [&](const std::string& w) { self->Release(); return fail(w); };
    if (!ExtendForSplit(dev, desc->pRootSignature, &self->rs, &self->param, &err, &self->drawParam)) return bail(err);
    self->K = s.K;
    self->key = s.nodeKey;

    // Q: an ordinary RayQuery compute shader, lowered as any.
    D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
    cd.pRootSignature = self->rs;
    cd.CS.pShaderBytecode = qb.data();
    cd.CS.BytecodeLength = qb.size();
    cd.NodeMask = desc->NodeMask;
    std::string qwhy;
    self->qCarrier = Dxr11RayQueryPso::TryCreate(dev, &cd, &qwhy);
    self->q = Dxr11RayQueryPso::From(self->qCarrier);
    if (!self->qCarrier || !self->q) return bail("the query part was not lowered: " + qwhy);

    auto hrText = [](const char* what, HRESULT hr) {
        char bf[112];
        std::snprintf(bf, sizeof(bf), "the driver did not create %s (hr=0x%08X)", what, (unsigned)hr);
        return std::string(bf);
    };
    // Pass 1 (and 0): part A, nothing written but the nodes, nothing tested.
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d1 = *desc;
    d1.pRootSignature = self->rs;
    d1.VS.pShaderBytecode = vs.data();
    d1.VS.BytecodeLength = vs.size();
    d1.PS.pShaderBytecode = a.data();
    d1.PS.BytecodeLength = a.size();
    d1.CachedPSO = {};
    d1.BlendState.AlphaToCoverageEnable = FALSE;
    for (auto& rt : d1.BlendState.RenderTarget) rt.RenderTargetWriteMask = 0;
    d1.DepthStencilState.DepthEnable = FALSE;
    d1.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    d1.DepthStencilState.StencilEnable = FALSE;
    HRESULT hr = dev->CreateGraphicsPipelineState(&d1, IID_PPV_ARGS(&self->pass1));
    if (FAILED(hr)) return bail(hrText("its first pass", hr));
    self->loops = s.loops;
    if (s.loops) {
        // The query in a loop (0.95.0): B every round as A runs, nothing
        // written but the nodes, nothing tested.
        D3D12_GRAPHICS_PIPELINE_STATE_DESC db = d1;
        db.PS.pShaderBytecode = b.data();
        db.PS.BytecodeLength = b.size();
        hr = dev->CreateGraphicsPipelineState(&db, IID_PPV_ARGS(&self->passB));
        if (FAILED(hr)) return bail(hrText("its rounds' second pass", hr));
    }
    // Pass 2: the draw as the application made it, part B; with the query in
    // a loop, part F.
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d2 = *desc;
    d2.pRootSignature = self->rs;
    d2.VS.pShaderBytecode = vs.data();
    d2.VS.BytecodeLength = vs.size();
    d2.PS.pShaderBytecode = s.loops ? fpart.data() : b.data();
    d2.PS.BytecodeLength = s.loops ? fpart.size() : b.size();
    d2.CachedPSO = {};
    hr = dev->CreateGraphicsPipelineState(&d2, IID_PPV_ARGS(&self->pass2));
    if (FAILED(hr)) return bail(hrText("its second pass", hr));
    // What the application holds: its own pipeline without the pixel shader.
    // Never drawn with.
    D3D12_GRAPHICS_PIPELINE_STATE_DESC dc = *desc;
    dc.PS = {};
    dc.CachedPSO = {};
    ID3D12PipelineState* carrier = nullptr;
    hr = dev->CreateGraphicsPipelineState(&dc, IID_PPV_ARGS(&carrier));
    if (FAILED(hr) || !carrier) return bail(hrText("the carrier pipeline state", hr));
    {
        std::lock_guard<std::mutex> g(g_drawLock);
        g_draws[carrier] = self;
    }
    carrier->SetPrivateDataInterface(IID_Dxr11DrawPso, self);
    self->Release();   // the carrier holds it
    ProxyLog("[dxr-tier-11-proxy-log] RayQuery pixel shader SPLIT across its draw: %u dwords a node "
             "(%u values carried past the query)%s\n", s.K, s.stored,
             s.loops ? ", the query in a loop: drawn in rounds, its outputs written by a last pass" : "");
    return carrier;
}
