// See tess_order.h.
#include "tess_order.h"
#include "tess_order_shaders.h"
#include "proxy_log.h"

#include <wrl/client.h>
#include <cstring>
#include <map>
#include <mutex>
#include <tuple>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace tessorder {
namespace {

std::mutex g_lock;
std::map<std::tuple<ID3D12Device*, int, int>, int> g_known;

ComPtr<ID3D12Resource> Buffer(ID3D12Device* dev, UINT64 bytes, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES st) {
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = heap;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = bytes; rd.Height = 1;
    rd.DepthOrArraySize = 1; rd.MipLevels = 1; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> r;
    if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, st, nullptr, IID_PPV_ARGS(&r))))
        return nullptr;
    return r;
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

const unsigned kStride = 16;   // SV_Position is not streamed: TEXCOORD0.xyz, padded
const UINT64 kHalf = 32768;    // each run's part of the stream output buffer

int Measure(ID3D12Device* dev, int domain, int prim, const char** why) {
    *why = nullptr;
    const unsigned char* hs = nullptr; size_t hsn = 0;
    const unsigned char* ds = nullptr; size_t dsn = 0;
    const unsigned char* gs = nullptr; size_t gsn = 0;
    int nv = 0;
#define PICK(v, a) (v = a, v##n = sizeof(a))
    if (domain == 2 && prim == 3) { PICK(hs, g_tessHsTriCw); PICK(ds, g_tessDsTri); PICK(gs, g_tessGsTri); nv = 3; }
    else if (domain == 2 && prim == 4) { PICK(hs, g_tessHsTriCcw); PICK(ds, g_tessDsTri); PICK(gs, g_tessGsTri); nv = 3; }
    else if (domain == 3 && prim == 3) { PICK(hs, g_tessHsQuadCw); PICK(ds, g_tessDsQuad); PICK(gs, g_tessGsTri); nv = 3; }
    else if (domain == 3 && prim == 4) { PICK(hs, g_tessHsQuadCcw); PICK(ds, g_tessDsQuad); PICK(gs, g_tessGsTri); nv = 3; }
    else if (domain == 1 && prim == 2) { PICK(hs, g_tessHsLine); PICK(ds, g_tessDsLine); PICK(gs, g_tessGsLine); nv = 2; }
#undef PICK
    if (!nv) { *why = "a tessellator domain and output primitive the probe has no shaders for"; return -1; }

    D3D12_ROOT_SIGNATURE_DESC rsd{};
    rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT;
    ComPtr<ID3DBlob> blob, err;
    ComPtr<ID3D12RootSignature> rs;
    if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err)) ||
        FAILED(dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rs)))) {
        *why = "its root signature could not be created";
        return -1;
    }
    static const D3D12_SO_DECLARATION_ENTRY decl = { 0, "TEXCOORD", 0, 0, 3, 0 };
    const UINT stride = kStride;
    ComPtr<ID3D12PipelineState> pso[2];
    for (int g = 0; g < 2; ++g) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
        d.pRootSignature = rs.Get();
        d.VS = { g_tessVs, sizeof(g_tessVs) };
        d.HS = { hs, hsn };
        d.DS = { ds, dsn };
        if (g) d.GS = { gs, gsn };
        d.StreamOutput.pSODeclaration = &decl;
        d.StreamOutput.NumEntries = 1;
        d.StreamOutput.pBufferStrides = &stride;
        d.StreamOutput.NumStrides = 1;
        d.StreamOutput.RasterizedStream = D3D12_SO_NO_RASTERIZED_STREAM;
        d.BlendState.RenderTarget[0].RenderTargetWriteMask = 0;
        d.SampleMask = 0xFFFFFFFF;
        d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        d.RasterizerState.DepthClipEnable = TRUE;
        d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH;
        d.SampleDesc.Count = 1;
        if (FAILED(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pso[g])))) {
            *why = "its pipelines could not be created";
            return -1;
        }
    }
    ComPtr<ID3D12CommandQueue> q;
    ComPtr<ID3D12CommandAllocator> al;
    ComPtr<ID3D12GraphicsCommandList> cl;
    ComPtr<ID3D12Fence> fence;
    D3D12_COMMAND_QUEUE_DESC qd{}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q))) ||
        FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&al))) ||
        FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, al.Get(), nullptr, IID_PPV_ARGS(&cl))) ||
        FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) {
        *why = "its command queue could not be created";
        return -1;
    }
    auto so = Buffer(dev, 2 * kHalf, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
    auto filled = Buffer(dev, 256, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
    auto zeros = Buffer(dev, 256, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    auto rb = Buffer(dev, 2 * kHalf + 256, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    void* p = nullptr;
    D3D12_RANGE none{ 0, 0 };
    if (!so || !filled || !zeros || !rb || FAILED(zeros->Map(0, &none, &p)) || !p) {
        *why = "its buffers could not be created";
        return -1;
    }
    std::memset(p, 0, 256);
    zeros->Unmap(0, nullptr);
    cl->CopyBufferRegion(filled.Get(), 0, zeros.Get(), 0, 256);
    Transition(cl.Get(), filled.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_STREAM_OUT);
    Transition(cl.Get(), so.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_STREAM_OUT);
    cl->SetGraphicsRootSignature(rs.Get());
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
    for (int g = 0; g < 2; ++g) {
        D3D12_STREAM_OUTPUT_BUFFER_VIEW v{ so->GetGPUVirtualAddress() + g * kHalf, kHalf,
                                           filled->GetGPUVirtualAddress() + 128 * g };
        cl->SOSetTargets(0, 1, &v);
        cl->SetPipelineState(pso[g].Get());
        cl->DrawInstanced(3, 1, 0, 0);
    }
    Transition(cl.Get(), so.Get(), D3D12_RESOURCE_STATE_STREAM_OUT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    Transition(cl.Get(), filled.Get(), D3D12_RESOURCE_STATE_STREAM_OUT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cl->CopyBufferRegion(rb.Get(), 0, so.Get(), 0, 2 * kHalf);
    cl->CopyBufferRegion(rb.Get(), 2 * kHalf, filled.Get(), 0, 256);
    if (FAILED(cl->Close())) { *why = "its command list could not be closed"; return -1; }
    ID3D12CommandList* lists[] = { cl.Get() };
    q->ExecuteCommandLists(1, lists);
    HANDLE evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!evt || FAILED(q->Signal(fence.Get(), 1)) || FAILED(fence->SetEventOnCompletion(1, evt))) {
        if (evt) CloseHandle(evt);
        *why = "its fence could not be waited on";
        return -1;
    }
    WaitForSingleObject(evt, INFINITE);
    CloseHandle(evt);
    if (FAILED(dev->GetDeviceRemovedReason())) { *why = "the device was removed"; return -1; }
    D3D12_RANGE all{ 0, (SIZE_T)(2 * kHalf + 256) };
    if (FAILED(rb->Map(0, &all, &p)) || !p) { *why = "its readback could not be mapped"; return -1; }
    const auto* bytes = static_cast<const unsigned char*>(p);
    UINT n[2] = { 0, 0 };
    std::memcpy(&n[0], bytes + 2 * kHalf, 4);
    std::memcpy(&n[1], bytes + 2 * kHalf + 128, 4);
    const UINT verts = n[0] / kStride;
    int k = -2;   // not seen yet
    if (n[0] != n[1] || verts == 0 || n[0] > kHalf || verts % nv) {
        k = -1;
        *why = "the two runs streamed out different counts";
    }
    auto vert = [&](int run, UINT i) {
        float f[3];
        std::memcpy(f, bytes + run * kHalf + (UINT64)i * kStride, sizeof(f));
        return std::make_tuple(f[0], f[1], f[2]);
    };
    for (UINT t = 0; k != -1 && t < verts / nv; ++t) {
        int found = -1;
        for (int r = 0; r < nv && found < 0; ++r) {
            bool same = true;
            for (int i = 0; i < nv; ++i)
                if (vert(1, t * nv + i) != vert(0, t * nv + (i + r) % nv)) same = false;
            if (same) found = r;
        }
        if (found < 0 || (k >= 0 && found != k)) {
            k = -1;
            *why = found < 0 ? "a primitive came out of the geometry shader with other vertices"
                             : "the rotation was not the same for every primitive";
        } else {
            k = found;
        }
    }
    D3D12_RANGE nw{ 0, 0 };
    rb->Unmap(0, &nw);
    if (k == -2) { k = -1; *why = "nothing was streamed out"; }
    if (k >= 0)
        ProxyLog("[dxr-tier-11-proxy-log] tessellation probe (domain %d, primitive %d): %u primitives, a geometry "
                 "shader gets each rotated by %d\n", domain, prim, verts / nv, k);
    else
        ProxyLog("[dxr-tier-11-proxy-log] tessellation probe (domain %d, primitive %d): no answer, %s\n", domain,
                 prim, *why);
    return k;
}

}  // namespace

int Rotation(ID3D12Device* dev, int domain, int prim, const char** why) {
    *why = nullptr;
    if (prim == 1) return 0;   // a point has one vertex
    std::lock_guard<std::mutex> g(g_lock);
    const auto key = std::make_tuple(dev, domain, prim);
    auto it = g_known.find(key);
    if (it != g_known.end()) {
        if (it->second < 0) *why = "it could not be measured on this device before";
        return it->second;
    }
    const int k = Measure(dev, domain, prim, why);
    g_known[key] = k;
    return k;
}

}  // namespace tessorder
