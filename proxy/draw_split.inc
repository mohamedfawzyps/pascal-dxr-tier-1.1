// --- a RayQuery pixel shader, split across its draw (0.91.0, plan step 6) ---
// Included at the end of rq_pipeline.cpp, whose helpers it uses (the split's
// assembly and root signature extension).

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
    if (pass1) pass1->Release();
    if (pass2) pass2->Release();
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
    std::vector<uint8_t> a, b, qb, vs;
    if (!AssembleParts(s.a, &a, &err)) return fail("the part before the query does not assemble: " + err);
    if (!AssembleParts(s.b, &b, &err)) return fail("the part after the query does not assemble: " + err);
    if (!AssembleParts(s.q, &qb, &err)) return fail("the query part does not assemble: " + err);
    if (!AssembleParts(vsOut, &vs, &err)) return fail("the vertex shader passing the instance does not assemble: " + err);

    auto* self = new (std::nothrow) Dxr11DrawPso();
    if (!self) return fail("out of memory");
    auto bail = [&](const std::string& w) { self->Release(); return fail(w); };
    if (!ExtendForSplit(dev, desc->pRootSignature, &self->rs, &self->param, &err)) return bail(err);
    self->K = s.K;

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
    // Pass 2: the draw as the application made it, part B.
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d2 = *desc;
    d2.pRootSignature = self->rs;
    d2.VS.pShaderBytecode = vs.data();
    d2.VS.BytecodeLength = vs.size();
    d2.PS.pShaderBytecode = b.data();
    d2.PS.BytecodeLength = b.size();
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
             "(%u values carried past the query)\n", s.K, s.stored);
    return carrier;
}
