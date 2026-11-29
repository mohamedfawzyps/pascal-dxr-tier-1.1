// See query_split.h.
#include "query_split.h"
#include "query_add_cs.h"
#include "gpu_hold.h"

#include <cstring>
#include <map>
#include <mutex>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace qsplit {
namespace {

std::mutex g_lock;
std::map<std::pair<ID3D12QueryHeap*, UINT>, Parts> g_parts;
// Parts and sums no longer referenced, freed once no GPU work can read them.
std::vector<Part*> g_dead;
std::vector<ComPtr<ID3D12Resource>> g_deadSums;
ComPtr<ID3D12RootSignature> g_rs;
ComPtr<ID3D12PipelineState> g_pso;
ID3D12Device* g_psoDev = nullptr;

void Sweep() {
    for (size_t i = 0; i < g_dead.size();) {
        if (!gpuhold::Busy(g_dead[i]->buf.Get())) {
            delete g_dead[i];
            g_dead[i] = g_dead.back();
            g_dead.pop_back();
        } else {
            ++i;
        }
    }
    for (size_t i = 0; i < g_deadSums.size();) {
        if (!gpuhold::Busy(g_deadSums[i].Get())) {
            g_deadSums[i] = g_deadSums.back();
            g_deadSums.pop_back();
        } else {
            ++i;
        }
    }
}

ComPtr<ID3D12Resource> Buffer(ID3D12Device* dev, UINT64 bytes, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES st,
                              bool uav) {
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = heap;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = bytes; rd.Height = 1;
    rd.DepthOrArraySize = 1; rd.MipLevels = 1; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags = uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
    ComPtr<ID3D12Resource> r;
    if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, st, nullptr, IID_PPV_ARGS(&r))))
        return nullptr;
    return r;
}

ID3D12Resource* Zeros(ID3D12Device* dev) {
    static ComPtr<ID3D12Resource> z;
    static ID3D12Device* zdev = nullptr;
    if (z && zdev == dev) return z.Get();
    auto b = Buffer(dev, 256, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, false);
    void* p = nullptr;
    D3D12_RANGE none{ 0, 0 };
    if (!b || FAILED(b->Map(0, &none, &p)) || !p) return nullptr;
    std::memset(p, 0, 256);
    b->Unmap(0, nullptr);
    if (z) g_deadSums.push_back(z);   // another device's: no list of this one reads it
    z = b;
    zdev = dev;
    return z.Get();
}

void Transition(ID3D12GraphicsCommandList* cl, ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
    D3D12_RESOURCE_BARRIER br{};
    br.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    br.Transition.pResource = r;
    br.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    br.Transition.StateBefore = a;
    br.Transition.StateAfter = b;
    cl->ResourceBarrier(1, &br);
}

D3D12_QUERY_HEAP_TYPE HeapType(D3D12_QUERY_TYPE t) {
    switch (t) {
    case D3D12_QUERY_TYPE_OCCLUSION:
    case D3D12_QUERY_TYPE_BINARY_OCCLUSION: return D3D12_QUERY_HEAP_TYPE_OCCLUSION;
    case D3D12_QUERY_TYPE_PIPELINE_STATISTICS: return D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS;
    case D3D12_QUERY_TYPE_PIPELINE_STATISTICS1: return D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS1;
    default: return D3D12_QUERY_HEAP_TYPE_SO_STATISTICS;   // the stream output statistics
    }
}

bool OrOp(D3D12_QUERY_TYPE t) {
    return t == D3D12_QUERY_TYPE_BINARY_OCCLUSION;
}

}  // namespace

bool Tracked(D3D12_QUERY_TYPE t) { return t != D3D12_QUERY_TYPE_TIMESTAMP && Bytes(t) != 0; }

UINT Bytes(D3D12_QUERY_TYPE t) {
    switch (t) {
    case D3D12_QUERY_TYPE_OCCLUSION:
    case D3D12_QUERY_TYPE_BINARY_OCCLUSION: return 8;
    case D3D12_QUERY_TYPE_PIPELINE_STATISTICS: return (UINT)sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS);
    case D3D12_QUERY_TYPE_PIPELINE_STATISTICS1: return (UINT)sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS1);
    case D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0:
    case D3D12_QUERY_TYPE_SO_STATISTICS_STREAM1:
    case D3D12_QUERY_TYPE_SO_STATISTICS_STREAM2:
    case D3D12_QUERY_TYPE_SO_STATISTICS_STREAM3: return (UINT)sizeof(D3D12_QUERY_DATA_SO_STATISTICS);
    default: return 0;
    }
}

std::shared_ptr<Part> New(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, D3D12_QUERY_TYPE t, bool withHeap,
                          const void* owner, bool zero) {
    std::lock_guard<std::mutex> g(g_lock);
    Sweep();
    const UINT n = Bytes(t);
    ID3D12Resource* z = Zeros(dev);
    auto* p = new Part();
    p->type = t;
    p->buf = Buffer(dev, 256, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST, false);
    if (withHeap && p->buf) {
        D3D12_QUERY_HEAP_DESC qd{};
        qd.Type = HeapType(t);
        qd.Count = 1;
        if (FAILED(dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&p->heap)))) p->heap.Reset();
    }
    if (!n || !z || !p->buf || (withHeap && !p->heap)) {
        delete p;
        return nullptr;
    }
    if (zero) cl->CopyBufferRegion(p->buf.Get(), 0, z, 0, n);
    gpuhold::Use(p->buf.Get(), owner);
    return std::shared_ptr<Part>(p, [](Part* x) {
        std::lock_guard<std::mutex> g2(g_lock);
        g_dead.push_back(x);
    });
}

void Remember(ID3D12QueryHeap* heap, UINT index, const Parts& parts) {
    Parts old;
    {
        std::lock_guard<std::mutex> g(g_lock);
        auto key = std::make_pair(heap, index);
        auto it = g_parts.find(key);
        if (it != g_parts.end()) { old.swap(it->second); if (parts.empty()) g_parts.erase(it); }
        if (!parts.empty()) g_parts[key] = parts;
    }
    // `old` released here, outside the lock its deleter takes.
}

Parts Recall(ID3D12QueryHeap* heap, UINT index) {
    std::lock_guard<std::mutex> g(g_lock);
    auto it = g_parts.find(std::make_pair(heap, index));
    return it == g_parts.end() ? Parts{} : it->second;
}

bool Add(ID3D12GraphicsCommandList* cl, ID3D12Device* dev, ID3D12QueryHeap* heap, D3D12_QUERY_TYPE t, UINT index,
         const Parts& parts, ID3D12Resource* dest, UINT64 offset, const void* owner, const char** why) {
    const UINT n = Bytes(t);
    ComPtr<ID3D12Resource> sum;
    {
        std::lock_guard<std::mutex> g(g_lock);
        Sweep();
        if (!g_pso || g_psoDev != dev) {
            g_pso.Reset();
            g_rs.Reset();
            if (FAILED(dev->CreateRootSignature(0, g_queryAddCS, sizeof(g_queryAddCS), IID_PPV_ARGS(&g_rs)))) {
                *why = "its add pass's root signature could not be created";
                return false;
            }
            D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};
            pd.pRootSignature = g_rs.Get();
            pd.CS = { g_queryAddCS, sizeof(g_queryAddCS) };
            if (FAILED(dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g_pso)))) {
                *why = "its add pass could not be created";
                return false;
            }
            g_psoDev = dev;
        }
        sum = Buffer(dev, 256, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST, true);
        if (!sum) { *why = "its sum buffer could not be created"; return false; }
        gpuhold::Use(sum.Get(), owner);
        g_deadSums.push_back(sum);   // freed once no list can read it
    }
    // The application's last part again, then each of the others added in.
    cl->ResolveQueryData(heap, t, index, 1, sum.Get(), 0);
    Transition(cl, sum.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    cl->SetComputeRootSignature(g_rs.Get());
    cl->SetPipelineState(g_pso.Get());
    const UINT c[2] = { n / 8, OrOp(t) ? 1u : 0u };
    cl->SetComputeRoot32BitConstants(0, 2, c, 0);
    cl->SetComputeRootUnorderedAccessView(1, sum->GetGPUVirtualAddress());
    // A part was written in an earlier submission than this one (the segment
    // before a cut, or a list of the shim's own at submit), so it is in
    // COMMON here and is read through implicit promotion: no barrier on it.
    for (const auto& p : parts) {
        gpuhold::Use(p->buf.Get(), owner);
        cl->SetComputeRootShaderResourceView(2, p->buf->GetGPUVirtualAddress());
        cl->Dispatch(1, 1, 1);
        D3D12_RESOURCE_BARRIER u{};
        u.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        u.UAV.pResource = sum.Get();
        cl->ResourceBarrier(1, &u);
    }
    Transition(cl, sum.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cl->CopyBufferRegion(dest, offset, sum.Get(), 0, n);
    return true;
}

}  // namespace qsplit
