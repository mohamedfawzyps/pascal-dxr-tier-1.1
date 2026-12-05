// Plan step 6 probe (0.91.0): RayQuery in a PIXEL shader, split across the
// draw. A pixel shader cannot run in a raygen, so its query has to run
// somewhere else, between two passes of the same draw:
//
//   pass 1  the draw with the part before the query: colour and depth
//           writes off, depth test on, so it runs every invocation the real
//           draw runs (and some it does not); each invocation stores its
//           live values in a node of a per-pixel linked list, keyed by
//           (pixel, primitive)
//   Q       a RayQuery COMPUTE shader over the nodes, lowered by the shim
//   pass 2  the real draw: each invocation finds its node by key and goes on
//           from the query
//
// WARP runs the original pixel shader natively (Tier 1.1) as the ground
// truth. Three triangles in one draw: a far one, a nearer one drawn over it
// (overdraw that passes the depth test), and one behind both drawn last
// (rejected where they cover it). The ray depends on the primitive, so a
// lookup that ignores the primitive draws the wrong one.
//
//   pstest.exe warp out.bin              the original pixel shader
//   pstest.exe hw out.bin --split        the hand split, through the shim
//   pstest.exe hw out.bin --split --nokey  poison: the key ignores the primitive
//   pstest.exe warp|hw out.bin --ps f.hlsl  a pixel shader of one's own
//                                (0.91.0: on the 1070, the shim's split; a
//                                name holding "sm66" compiles at 6.6)
//   pstest.exe hw out.bin                the original on the 1070 (expected to fail)
//   pstest.exe diff a.bin b.bin
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <dxcapi.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <stdexcept>

using Microsoft::WRL::ComPtr;

#if defined(D3D12_SDK_VERSION) && !defined(DXRTEST_AGILITY_VERSION)
  #define DXRTEST_AGILITY_VERSION D3D12_SDK_VERSION
#endif
#ifndef DXRTEST_AGILITY_VERSION
  #define DXRTEST_AGILITY_VERSION 619u
#endif
extern "C" { __declspec(dllexport) extern const UINT D3D12SDKVersion = DXRTEST_AGILITY_VERSION; }
extern "C" { __declspec(dllexport) extern const char* D3D12SDKPath = ".\\D3D12\\"; }

static const UINT kW = 128, kH = 128;
static const UINT kNodes = kW * kH * 4;          // room for 4 invocations a pixel
static const UINT kNodeBase = 4 + kW * kH * 4;   // counter, then the list heads
static const UINT kNodeBytes = 32;

static void HR(HRESULT hr, const char* what) {
    if (FAILED(hr)) {
        char b[256];
        std::snprintf(b, sizeof(b), "%s failed (hr=0x%08X)", what, (unsigned)hr);
        throw std::runtime_error(b);
    }
}

// --- shaders -----------------------------------------------------------
static const char* kVS = R"(
struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
VO main(float4 p : POSITION) { VO o; o.p = p; o.uv = p.xy * 0.5 + 0.5; return o; }
)";

// --inst N (0.92.0): N instances, each moved by its SV_InstanceID and at its
// own depth, so instances overlap at one pixel with one primitive id.
static const char* kVSInst = R"(
struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
VO main(float4 p : POSITION, uint iid : SV_InstanceID) {
    VO o; o.p = p;
    o.p.x += iid * 0.12; o.p.y += iid * 0.07; o.p.z += 0.07 * ((iid * 2) % 3);
    // From the vertex before it moved: at one pixel each instance has its own.
    o.uv = p.xy * 0.5 + 0.5; return o;
}
)";
static UINT g_inst = 1;
static bool g_indirect = false, g_count = false, g_indexed = false;   // 0.93.0
// --rootargs (0.123.0): an indirect draw (or DispatchMesh) whose signature sets
// root arguments per command: b0's two constants and a root CBV at b1 (root
// parameter 3, added), each command its own; a decoy CBV bound at b1 before.
static bool g_rootArgs = false;
static bool g_stream = false;   // 0.97.0: the pipeline through CreatePipelineState
// --so (0.102.0): stream output of SV_Position and TEXCOORD0.xy, 24 bytes a
// vertex, written to <out>.so (its filled size, then the bytes) and compared
// by diff; --sonoraster: nothing rasterized. --soprobe K: one draw first with
// the targets unbound (1: views of address 0; 2: a null array), which must
// write nothing.
static int g_so = 0, g_soProbe = 0;
static const D3D12_SO_DECLARATION_ENTRY kSoDecl[2] = {
    { 0, "SV_Position", 0, 0, 4, 0 },
    { 0, "TEXCOORD", 0, 0, 2, 0 },
};
static const D3D12_SO_DECLARATION_ENTRY kSoDeclExtra[3] = {
    { 0, "SV_Position", 0, 0, 4, 0 },
    { 0, "TEXCOORD", 0, 0, 2, 0 },
    { 0, "NORMAL", 0, 0, 3, 0 },
};
static bool g_soExtra = false;   // --soextra: NORMAL0.xyz too, 36 bytes a vertex
static const UINT kSoStride = 24, kSoStrideExtra = 36;
// --query occ|stats|so (0.103.0): the draw inside a query the application
// begins before it and ends after it, resolved and written to <out>.q (the
// query type, then its UINT64s), which diff compares: occlusion exactly; the
// pipeline statistics a draw fixes (IA vertices and primitives, GS
// invocations and primitives, clipper invocations, HS invocations, and CS
// invocations, 0 for a draw); stream output statistics exactly. The rest are
// printed. --queryctl: the same with a draw of its own before and after the
// measured one, outside the query, which must not count.
static int g_query = 0;
static bool g_queryOuter = false;
// --uavout (0.103.0): the first 64 bytes of u0 after the draw written to
// <out>.u and compared exactly: what the application's own stages wrote
// there (gs/gs_count.hlsl counts its invocations).
static bool g_uavOut = false;
// --twice (0.120.0): every list executed a second time once the first has
// run, as an application may execute a closed list again: whatever the shim
// reads at submit has to be read again, from the same place.
static bool g_twice = false;
// --ms f.hlsl [--as f.hlsl] (0.104.0): a mesh pipeline (the stream form),
// drawn with DispatchMesh(16, 16, 1) (an amplification shader dispatches its
// own), its pixel shader the grid's. A name holding "sm66" compiles at 6.6.
static std::string g_msFile, g_asFile;
static const UINT64 kSoBytes = 1u << 20;

// The ray of an invocation: through its pixel, offset by its primitive.
#define RAY_CODE \
    "    RayDesc r;\n" \
    "    r.Origin = float3((pos.x / W) * 3.0 - 1.5 + prim * 0.25, (1.0 - pos.y / H) * 3.0 - 1.5, 2.0);\n" \
    "    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;\n"

static const std::string kPS = std::string(R"(
RaytracingAccelerationStructure scene : register(t0);
cbuffer C : register(b0) { uint W; uint H; };
float4 main(float4 pos : SV_Position, uint prim : SV_PrimitiveID) : SV_Target {
)") + RAY_CODE + R"(
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    return float4(hit ? q.CommittedRayT() : -1.0, (float)prim, pos.z, hit ? q.CommittedTriangleBarycentrics().x : 0.0);
}
)";

// Pass 1: the part before the query, its live values into a node.
static const std::string kPSA = std::string(R"(
RWByteAddressBuffer buf : register(u0);
cbuffer C : register(b0) { uint W; uint H; };
void main(float4 pos : SV_Position, uint prim : SV_PrimitiveID) {
)") + RAY_CODE + R"(
    const uint x = (uint)pos.x, y = (uint)pos.y;
    uint n;
    buf.InterlockedAdd(0, 1, n);
    if (n >= )" + std::to_string(kNodes) + R"() return;
    const uint b = )" + std::to_string(kNodeBase) + R"( + n * 32;
    buf.Store3(b, uint3(x, y, prim));
    buf.Store2(b + 12, asuint(r.Origin.xy));
    uint prev;
    buf.InterlockedExchange(4 + (y * W + x) * 4, n, prev);
    buf.Store(b + 28, prev);
}
)";

// Q: the query of every node, a RayQuery compute shader the shim lowers.
static const std::string kQ = std::string(R"(
RaytracingAccelerationStructure scene : register(t0);
RWByteAddressBuffer buf : register(u0);
[numthreads(64, 1, 1)]
void main(uint3 t : SV_DispatchThreadID) {
    if (t.x >= buf.Load(0) || t.x >= )") + std::to_string(kNodes) + R"() return;
    const uint b = )" + std::to_string(kNodeBase) + R"( + t.x * 32;
    RayDesc r;
    r.Origin = float3(asfloat(buf.Load2(b + 12)), 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    buf.Store3(b + 16, uint3(asuint(hit ? q.CommittedRayT() : -1.0),
                             asuint(hit ? q.CommittedTriangleBarycentrics().x : 0.0), hit ? 1u : 0u));
}
)";

// Pass 2: the real draw, from the query on, its node found by key.
static std::string PSB(bool nokey) {
    return std::string(R"(
RWByteAddressBuffer buf : register(u0);
cbuffer C : register(b0) { uint W; uint H; };
float4 main(float4 pos : SV_Position, uint prim : SV_PrimitiveID) : SV_Target {
    const uint x = (uint)pos.x, y = (uint)pos.y;
    uint n = buf.Load(4 + (y * W + x) * 4);
    uint b = 0;
    [loop] while (n != 0xFFFFFFFF) {
        b = )") + std::to_string(kNodeBase) + R"( + n * 32;
        if ()" + (nokey ? "true" : "buf.Load(b + 8) == prim") + R"() break;
        n = buf.Load(b + 28);
    }
    if (n == 0xFFFFFFFF) return float4(-7, -7, -7, -7);   // no node: never drawn when right
    const uint3 v = buf.Load3(b + 16);
    return float4(asfloat(v.x), (float)prim, pos.z, asfloat(v.y));
}
)";
}

// --- the D3D12 plumbing ---------------------------------------------------
struct Gpu {
    ComPtr<ID3D12Device5> dev;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> alloc;
    ComPtr<ID3D12GraphicsCommandList4> list;
    ComPtr<ID3D12Fence> fence;
    UINT64 fv = 0;
    HANDLE evt = nullptr;
    void flush() {
        HR(list->Close(), "Close");
        ID3D12CommandList* l[] = { list.Get() };
        queue->ExecuteCommandLists(1, l);
        HR(queue->Signal(fence.Get(), ++fv), "Signal");
        if (fence->GetCompletedValue() < fv) {
            fence->SetEventOnCompletion(fv, evt);
            WaitForSingleObject(evt, INFINITE);
        }
        if (g_twice) {
            queue->ExecuteCommandLists(1, l);
            HR(queue->Signal(fence.Get(), ++fv), "Signal");
            if (fence->GetCompletedValue() < fv) {
                fence->SetEventOnCompletion(fv, evt);
                WaitForSingleObject(evt, INFINITE);
            }
        }
        HR(alloc->Reset(), "alloc Reset");
        HR(list->Reset(alloc.Get(), nullptr), "list Reset");
    }
};

static ComPtr<ID3D12Resource> Buffer(ID3D12Device* d, UINT64 size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES st,
                                     D3D12_RESOURCE_FLAGS f = D3D12_RESOURCE_FLAG_NONE) {
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = heap;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = size; rd.Height = 1;
    rd.DepthOrArraySize = 1; rd.MipLevels = 1; rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; rd.Flags = f;
    ComPtr<ID3D12Resource> r;
    HR(d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, st, nullptr, IID_PPV_ARGS(&r)), "buffer");
    return r;
}

static void Barrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
    D3D12_RESOURCE_BARRIER br{}; br.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    br.Transition.pResource = r; br.Transition.StateBefore = a; br.Transition.StateAfter = b;
    br.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cl->ResourceBarrier(1, &br);
}
static void UavBarrier(ID3D12GraphicsCommandList* cl) {
    D3D12_RESOURCE_BARRIER br{}; br.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    cl->ResourceBarrier(1, &br);
}

struct Dxc {
    ComPtr<IDxcCompiler3> c;
    void init() {
        HMODULE m = LoadLibraryW(L"dxcompiler.dll");
        if (!m) throw std::runtime_error("dxcompiler.dll");
        auto create = (DxcCreateInstanceProc)GetProcAddress(m, "DxcCreateInstance");
        HR(create(CLSID_DxcCompiler, IID_PPV_ARGS(&c)), "IDxcCompiler3");
        HR(create(CLSID_DxcUtils, IID_PPV_ARGS(&u)), "IDxcUtils");
    }
    ComPtr<IDxcUtils> u;
    // A container made by hand (0.96.0: phase6/cases/hand), signed already.
    ComPtr<IDxcBlob> load(const std::string& bytes) {
        ComPtr<IDxcBlobEncoding> b;
        HR(u->CreateBlob(bytes.data(), (UINT32)bytes.size(), DXC_CP_ACP, &b), "CreateBlob");
        return ComPtr<IDxcBlob>(b);
    }
    ComPtr<IDxcBlob> compile(const std::string& src, const wchar_t* target) {
        DxcBuffer buf{ src.data(), src.size(), DXC_CP_UTF8 };
        const wchar_t* args[] = { L"-T", target, L"-E", L"main" };
        ComPtr<IDxcResult> res;
        HR(c->Compile(&buf, args, 4, nullptr, IID_PPV_ARGS(&res)), "Compile");
        HRESULT st = E_FAIL; res->GetStatus(&st);
        if (FAILED(st)) {
            ComPtr<IDxcBlobUtf8> e;
            res->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&e), nullptr);
            std::fprintf(stderr, "%s\n", e ? e->GetStringPointer() : "");
            HR(st, "shader compile");
        }
        ComPtr<IDxcBlob> o;
        res->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&o), nullptr);
        return o;
    }
};

static ComPtr<ID3D12Resource> BuildAS(Gpu& g, const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& in,
                                      std::vector<ComPtr<ID3D12Resource>>& keep) {
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pi{};
    g.dev->GetRaytracingAccelerationStructurePrebuildInfo(&in, &pi);
    auto scratch = Buffer(g.dev.Get(), pi.ScratchDataSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                          D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    auto as = Buffer(g.dev.Get(), pi.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT,
                     D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d{};
    d.Inputs = in;
    d.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
    d.DestAccelerationStructureData = as->GetGPUVirtualAddress();
    g.list->BuildRaytracingAccelerationStructure(&d, 0, nullptr);
    UavBarrier(g.list.Get());
    keep.push_back(scratch);
    return as;
}

static ComPtr<ID3D12Resource> Upload(Gpu& g, const void* data, size_t n) {
    auto b = Buffer(g.dev.Get(), n, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    void* p = nullptr; D3D12_RANGE none{ 0, 0 };
    HR(b->Map(0, &none, &p), "Map"); std::memcpy(p, data, n); b->Unmap(0, nullptr);
    return b;
}

static std::string g_psFile;
static std::string g_gsFile;   // --gs (0.98.0): a geometry shader between the VS and the PS
// --hs, --ds (0.99.0): tessellation between them, each triangle of the draw a
// patch of three control points.
static std::string g_hsFile, g_dsFile;
// --replay ctl.bin --cs f.hlsl (0.99.0): an oracle for what WARP cannot draw
// as the 1070 does (isolines: WARP drew only the horizontal line of each
// patch). ctl.bin is the 1070's own image of a query-free pixel shader that
// writes what the RayQuery one reads (each pixel's winning fragment); the
// compute shader runs the query for every drawn pixel of it, in place.
static std::string g_replayIn, g_csFile;
// --vs f.hlsl (plan step 6 c): the application's vertex shader, a RayQuery
// one, drawn over the probe's grid (17 x 17 vertices after 3 unused, two
// triangles a cell, indexed, a base vertex of 3); its pixel shader --ps, or
// one writing the vertex shader's TEXCOORD0 (a float4).
static std::string g_vsFile;
static const char* kVsGridPS = R"(
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
float4 main(VO i) : SV_Target { return i.v; }
)";

// --vsprobe (plan step 6 c probe): RayQuery in a VERTEX shader. On WARP the
// original; on the 1070 a hand split: pass 1 draws the same vertices as a
// point list (no pixel shader, every vertex offscreen) with A writing a node
// keyed by (SV_VertexID, SV_InstanceID) into hashed lists, Q runs the
// queries, pass 2 is the real draw with B finding its node by key. An
// indexed grid with shared vertices, a base vertex of 3 and two instances.
// --nokeyvs: B ignores the instance (the poison).
static bool g_vsProbe = false, g_noKeyVs = false;
static const char* kVsCommon = R"(
RaytracingAccelerationStructure scene : register(t0);
RWByteAddressBuffer buf : register(u0);
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
RayDesc Ray(float4 p, uint vid, uint iid) {
    RayDesc r;
    r.Origin = float3(p.x * 1.6 + (vid % 3) * 0.05, p.y * 1.6 + iid * 0.3, 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    return r;
}
float4 Moved(float4 p, uint iid) { p.x += iid * 0.1; p.z = 0.5 - 0.2 * iid; return p; }
)";
static const char* kVsOrig = R"(
VO main(float4 p : POSITION, uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    VO o; o.p = Moved(p, iid);
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, Ray(p, vid, iid));
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    o.v = float4(hit ? q.CommittedRayT() : -1.0, hit ? q.CommittedTriangleBarycentrics().x : 0.0,
                 hit ? q.CommittedTriangleBarycentrics().y : 0.0, iid);
    return o;
}
)";
static std::string VsA(bool nokey) { return std::string(R"(
float4 main(float4 p : POSITION, uint vid : SV_VertexID, uint iid : SV_InstanceID) : SV_Position {
    const RayDesc r = Ray(p, vid, iid);
    uint n;
    buf.InterlockedAdd(0, 1, n);
    if (n < 65536) {
        const uint b = 4 + 65536 * 4 + n * 32;
        buf.Store2(b, uint2(vid, iid));
        buf.Store2(b + 12, asuint(r.Origin.xy));
        uint prev;
        buf.InterlockedExchange(4 + ((vid * 31 + )") + (nokey ? "0" : "iid * 7") + R"() & 0xFFFF) * 4, n, prev);
        buf.Store(b + 28, prev);
    }
    return float4(2, 2, 0, 1);   // outside the clip volume: nothing rasterized
}
)"; }
static std::string VsB(bool nokey) {
    return std::string(R"(
VO main(float4 p : POSITION, uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    VO o; o.p = Moved(p, iid);
    uint n = buf.Load(4 + ((vid * 31 + )") + (nokey ? "0" : "iid * 7") + R"() & 0xFFFF) * 4);
    uint b = 0;
    [loop] while (n != 0xFFFFFFFF) {
        b = 4 + 65536 * 4 + n * 32;
        if (buf.Load(b) == vid && )" + std::string(nokey ? "true" : "buf.Load(b + 4) == iid") + R"() break;
        n = buf.Load(b + 28);
    }
    if (n == 0xFFFFFFFF) { o.v = float4(-7, -7, -7, -7); return o; }
    const uint3 v = buf.Load3(b + 16);
    o.v = float4(asfloat(v.x), asfloat(v.y), asfloat(v.z), iid);
    return o;
}
)";
}
static const char* kVsQ = R"(
RaytracingAccelerationStructure scene : register(t0);
RWByteAddressBuffer buf : register(u0);
[numthreads(64, 1, 1)]
void main(uint3 t : SV_DispatchThreadID) {
    if (t.x >= buf.Load(0) || t.x >= 65536) return;
    const uint b = 4 + 65536 * 4 + t.x * 32;
    RayDesc r;
    r.Origin = float3(asfloat(buf.Load2(b + 12)), 2.0);
    r.Direction = float3(0, 0, -1); r.TMin = 0; r.TMax = 10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene, 0, 0xFF, r);
    q.Proceed();
    const bool hit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    buf.Store3(b + 16, uint3(asuint(hit ? q.CommittedRayT() : -1.0),
                             asuint(hit ? q.CommittedTriangleBarycentrics().x : 0.0),
                             asuint(hit ? q.CommittedTriangleBarycentrics().y : 0.0)));
}
)";
static const char* kVsPS = R"(
struct VO { float4 p : SV_Position; float4 v : TEXCOORD0; };
float4 main(VO i) : SV_Target { return i.v; }
)";

static std::string ReadText(const std::string& path) {
    std::string s;
    FILE* fi = std::fopen(path.c_str(), "rb");
    if (!fi) throw std::runtime_error("cannot read " + path);
    char buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof(buf), fi)) > 0;) s.append(buf, n);
    std::fclose(fi);
    return s;
}

static int Run(bool warp, const char* outPath, bool split, bool nokey) {
    ComPtr<IDXGIFactory4> f;
    HR(CreateDXGIFactory1(IID_PPV_ARGS(&f)), "factory");
    ComPtr<IDXGIAdapter1> ad;
    if (warp) HR(f->EnumWarpAdapter(IID_PPV_ARGS(&ad)), "warp");
    else HR(f->EnumAdapters1(0, &ad), "adapter");
    Gpu g;
    const bool debug = GetEnvironmentVariableA("DXR_TIER11_DEBUGLAYER", nullptr, 0) > 0;
    if (debug) {
        ComPtr<ID3D12Debug> dbg;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dbg)))) dbg->EnableDebugLayer();
    }
    struct Drain {
        ID3D12Device* d = nullptr;
        ~Drain() {
            ComPtr<ID3D12InfoQueue> q;
            if (!d || FAILED(d->QueryInterface(IID_PPV_ARGS(&q)))) return;
            for (UINT64 i = 0; i < q->GetNumStoredMessages(); ++i) {
                SIZE_T n = 0; q->GetMessage(i, nullptr, &n);
                std::vector<char> b(n); auto* m = (D3D12_MESSAGE*)b.data();
                q->GetMessage(i, m, &n);
                if (m->Severity <= D3D12_MESSAGE_SEVERITY_WARNING) std::printf("  debug: %s\n", m->pDescription);
            }
        }
    } drain;
    HR(D3D12CreateDevice(ad.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&g.dev)), "D3D12CreateDevice");
    drain.d = g.dev.Get();
    D3D12_COMMAND_QUEUE_DESC qd{}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    HR(g.dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&g.queue)), "queue");
    HR(g.dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g.alloc)), "alloc");
    HR(g.dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g.alloc.Get(), nullptr, IID_PPV_ARGS(&g.list)), "list");
    HR(g.dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g.fence)), "fence");
    g.evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5{};
    g.dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof(o5));
    D3D12_FEATURE_DATA_D3D12_OPTIONS7 o7{};
    g.dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &o7, sizeof(o7));
    D3D12_FEATURE_DATA_D3D12_OPTIONS3 o3{};
    g.dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS3, &o3, sizeof(o3));
    std::printf("[%s] RaytracingTier 0x%x, MeshShaderTier %d, BarycentricsSupported %d\n", warp ? "warp" : "hw",
                (unsigned)o5.RaytracingTier, (int)o7.MeshShaderTier, (int)o3.BarycentricsSupported);

    // The ray scene: one triangle at z = 0, as raytest's.
    std::vector<ComPtr<ID3D12Resource>> keep;
    const float tri[9] = { 0, 1, 0, 1, -1, 0, -1, -1, 0 };
    auto vbAs = Upload(g, tri, sizeof(tri));
    D3D12_RAYTRACING_GEOMETRY_DESC geo{};
    geo.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    geo.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
    geo.Triangles.VertexBuffer.StartAddress = vbAs->GetGPUVirtualAddress();
    geo.Triangles.VertexBuffer.StrideInBytes = 12;
    geo.Triangles.VertexCount = 3;
    geo.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS bi{};
    bi.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    bi.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    bi.NumDescs = 1; bi.pGeometryDescs = &geo;
    auto blas = BuildAS(g, bi, keep);
    D3D12_RAYTRACING_INSTANCE_DESC inst{};
    inst.Transform[0][0] = inst.Transform[1][1] = inst.Transform[2][2] = 1.0f;
    inst.InstanceMask = 0xFF;
    inst.AccelerationStructure = blas->GetGPUVirtualAddress();
    auto instBuf = Upload(g, &inst, sizeof(inst));
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS ti{};
    ti.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    ti.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    ti.NumDescs = 1; ti.InstanceDescs = instBuf->GetGPUVirtualAddress();
    auto tlas = BuildAS(g, ti, keep);
    g.flush();

    // Three triangles to draw (clip space, z the depth): far, nearer drawn
    // over it, behind both drawn last.
    // A fourth, in front of all, only the command a count buffer holds back
    // draws (--count, 0.93.0).
    const float draw[4][3][4] = {
        { { -0.9f, -0.9f, 0.6f, 1 }, { -0.9f, 0.9f, 0.6f, 1 }, { 0.9f, -0.9f, 0.6f, 1 } },
        { { -0.5f, -0.6f, 0.3f, 1 }, { -0.2f, 0.7f, 0.3f, 1 }, { 0.8f, 0.1f, 0.3f, 1 } },
        { { -1.0f, 0.0f, 0.8f, 1 }, { 0.2f, 1.0f, 0.8f, 1 }, { 1.0f, -1.0f, 0.8f, 1 } },
        { { -0.4f, -0.4f, 0.1f, 1 }, { 0.0f, 0.5f, 0.1f, 1 }, { 0.4f, -0.4f, 0.1f, 1 } },
    };
    auto vb = Upload(g, draw, sizeof(draw));
    D3D12_VERTEX_BUFFER_VIEW vbv{ vb->GetGPUVirtualAddress(), sizeof(draw), 16 };
    // --vs (plan step 6 c): the grid instead.
    std::vector<float> gridV;
    std::vector<uint16_t> gridI;
    if (!g_vsFile.empty()) {
        const int G = 16;
        gridV.assign(4 * 3, 0.0f);
        for (int y = 0; y <= G; ++y)
            for (int x = 0; x <= G; ++x) {
                gridV.push_back(-0.9f + 1.8f * x / G); gridV.push_back(-0.9f + 1.8f * y / G);
                gridV.push_back(0.5f); gridV.push_back(1.0f);
            }
        for (int y = 0; y < G; ++y)
            for (int x = 0; x < G; ++x) {
                const uint16_t a0 = (uint16_t)(y * (G + 1) + x), b0 = (uint16_t)(a0 + 1),
                               c0 = (uint16_t)(a0 + G + 1), d0 = (uint16_t)(c0 + 1);
                for (uint16_t v : { a0, b0, c0, b0, d0, c0 }) gridI.push_back(v);
            }
        vb = Upload(g, gridV.data(), gridV.size() * 4);
        vbv = { vb->GetGPUVirtualAddress(), (UINT)(gridV.size() * 4), 16 };
        g_indexed = true;
    }
    const UINT gridN = (UINT)gridI.size();

    // --indirect (0.93.0): the draw as an ExecuteIndirect of three commands,
    // one triangle each, so every command's triangle is primitive 0; --count
    // adds a fourth, the front triangle, which a count buffer of 3 holds
    // back; --indexed draws indexed. All in default-heap buffers the GPU
    // reads as arguments.
    std::vector<ComPtr<ID3D12Resource>> held;
    ComPtr<ID3D12CommandSignature> drawSig;
    ComPtr<ID3D12Resource> argBuf, countBuf, ib;
    std::vector<UINT> drawArgs;   // --rootargs: the draw arguments, laid out after the root signature
    D3D12_INDEX_BUFFER_VIEW ibv{};
    UINT commands = 0;
    if (g_indirect && g_msFile.empty()) {
        commands = g_count ? 4 : 3;
        D3D12_INDIRECT_ARGUMENT_DESC ad{};
        ad.Type = g_indexed ? D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED : D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
        const UINT stride = g_indexed ? 20 : 16;
        D3D12_COMMAND_SIGNATURE_DESC sd{ stride, 1, &ad, 0 };
        if (!g_rootArgs)
            HR(g.dev->CreateCommandSignature(&sd, nullptr, IID_PPV_ARGS(&drawSig)), "CreateCommandSignature");
        std::vector<UINT> a;
        for (UINT i = 0; i < commands; ++i) {
            if (gridN) {
                // The grid's indices, a share each command (a multiple of 3).
                const UINT per = gridN / commands;
                a.push_back(per); a.push_back(g_inst); a.push_back(per * i); a.push_back(3); a.push_back(0);
            } else if (g_indexed) { a.push_back(3); a.push_back(g_inst); a.push_back(3 * i); a.push_back(0); a.push_back(0); }
            else { a.push_back(3); a.push_back(g_inst); a.push_back(3 * i); a.push_back(0); }
        }
        auto put = [&](const void* data, size_t n, D3D12_RESOURCE_STATES st) {
            auto up = Upload(g, data, n);
            auto r = Buffer(g.dev.Get(), n, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
            g.list->CopyBufferRegion(r.Get(), 0, up.Get(), 0, n);
            Barrier(g.list.Get(), r.Get(), D3D12_RESOURCE_STATE_COPY_DEST, st);
            held.push_back(up);
            return r;
        };
        if (!g_rootArgs) argBuf = put(a.data(), a.size() * 4, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        else drawArgs = a;
        if (g_count) {
            const UINT c[4] = { 0, 3, 0, 0 };   // the count at offset 4
            countBuf = put(c, sizeof(c), D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        }
        if (g_indexed && !gridN) {
            uint16_t idx[12];
            for (int i = 0; i < 12; ++i) idx[i] = (uint16_t)i;
            ib = put(idx, sizeof(idx), D3D12_RESOURCE_STATE_INDEX_BUFFER);
            ibv = { ib->GetGPUVirtualAddress(), sizeof(idx), DXGI_FORMAT_R16_UINT };
        }
    }
    if (gridN) {
        ib = Upload(g, gridI.data(), gridI.size() * 2);
        ibv = { ib->GetGPUVirtualAddress(), gridN * 2, DXGI_FORMAT_R16_UINT };
    }

    // Render target and depth.
    D3D12_HEAP_PROPERTIES hpd{}; hpd.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width = kW; td.Height = kH;
    td.DepthOrArraySize = 1; td.MipLevels = 1; td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; td.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    const float clear[4] = { -9, -9, -9, -9 };
    D3D12_CLEAR_VALUE cv{}; cv.Format = td.Format; std::memcpy(cv.Color, clear, sizeof(clear));
    ComPtr<ID3D12Resource> rt, ds;
    HR(g.dev->CreateCommittedResource(&hpd, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_RENDER_TARGET, &cv,
                                       IID_PPV_ARGS(&rt)), "rt");
    td.Format = DXGI_FORMAT_D32_FLOAT; td.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE dv{}; dv.Format = td.Format; dv.DepthStencil.Depth = 1.0f;
    HR(g.dev->CreateCommittedResource(&hpd, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_DEPTH_WRITE, &dv,
                                       IID_PPV_ARGS(&ds)), "ds");
    ComPtr<ID3D12DescriptorHeap> rtvH, dsvH;
    D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.NumDescriptors = 1; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    HR(g.dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvH)), "rtv heap");
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    HR(g.dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&dsvH)), "dsv heap");
    g.dev->CreateRenderTargetView(rt.Get(), nullptr, rtvH->GetCPUDescriptorHandleForHeapStart());
    g.dev->CreateDepthStencilView(ds.Get(), nullptr, dsvH->GetCPUDescriptorHandleForHeapStart());

    // Root signature: t0 the scene, u0 the node buffer, b0 two constants.
    D3D12_ROOT_PARAMETER rp[4] = {};
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    rp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[2].Constants.Num32BitValues = 2;
    rp[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    // --rootargs (0.123.0): a root CBV at b1, set per command.
    rp[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; rp[3].Descriptor.ShaderRegister = 1;
    rp[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rsd{ g_rootArgs ? 4u : 3u, rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                                       (g_so ? D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT
                                             : D3D12_ROOT_SIGNATURE_FLAG_NONE) };
    ComPtr<ID3DBlob> rsb, err;
    HR(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsb, &err), "serialize rs");
    ComPtr<ID3D12RootSignature> rs;
    HR(g.dev->CreateRootSignature(0, rsb->GetBufferPointer(), rsb->GetBufferSize(), IID_PPV_ARGS(&rs)), "rs");
    // --rootargs (0.123.0): five cbuffers of four float4 thresholds, 256
    // bytes each: one a command (up to 4), the last the decoy bound before
    // the ExecuteIndirect, which commits every candidate. The signature: b0's
    // two constants, the CBV, then the draw (or DispatchMesh) arguments.
    ComPtr<ID3D12Resource> rootCb;
    auto rootSig = [&](D3D12_INDIRECT_ARGUMENT_TYPE draw, UINT drawBytes, UINT stride,
                       ComPtr<ID3D12CommandSignature>* out) {
        D3D12_INDIRECT_ARGUMENT_DESC ad[3] = {};
        ad[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
        ad[0].Constant.RootParameterIndex = 2;
        ad[0].Constant.Num32BitValuesToSet = 2;
        ad[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT_BUFFER_VIEW;
        ad[1].ConstantBufferView.RootParameterIndex = 3;
        ad[2].Type = draw;
        (void)drawBytes;
        D3D12_COMMAND_SIGNATURE_DESC sd{ stride, 3, ad, 0 };
        HR(g.dev->CreateCommandSignature(&sd, rs.Get(), IID_PPV_ARGS(out->ReleaseAndGetAddressOf())),
           "CreateCommandSignature (root arguments)");
    };
    // Command i's root arguments: its constants and its cbuffer's address.
    auto rootWords = [&](UINT i, std::vector<UINT>* a) {
        const D3D12_GPU_VIRTUAL_ADDRESS cb = rootCb->GetGPUVirtualAddress() + 256ull * i;
        a->push_back(3 * i + 1); a->push_back(10 + i);
        a->push_back((UINT)cb); a->push_back((UINT)(cb >> 32));
    };
    if (g_rootArgs) {
        float t[5][64] = {};
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 4; ++j) {
                t[i][4 * j] = i == 4 ? 2.0f : 0.1f + 0.15f * ((i + j) % 4);
                t[i][4 * j + 1] = i == 4 ? 0.0f : 0.25f * ((i * 3 + j) % 3);
            }
        rootCb = Upload(g, t, sizeof(t));
        if (g_indirect && g_msFile.empty()) {
            const UINT per = g_indexed ? 5 : 4, stride = 16 + 4 * per;
            std::vector<UINT> a;
            for (UINT i = 0; i < commands; ++i) {
                rootWords(i, &a);
                for (UINT k = 0; k < per; ++k) a.push_back(drawArgs[per * i + k]);
            }
            auto up = Upload(g, a.data(), a.size() * 4);
            argBuf = Buffer(g.dev.Get(), a.size() * 4, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
            g.list->CopyBufferRegion(argBuf.Get(), 0, up.Get(), 0, a.size() * 4);
            Barrier(g.list.Get(), argBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
            held.push_back(up);
            rootSig(g_indexed ? D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED : D3D12_INDIRECT_ARGUMENT_TYPE_DRAW,
                    4 * per, stride, &drawSig);
        }
    }

    Dxc dxc; dxc.init();
    if (g_vsProbe) {
        // The grid: 17 x 17 vertices after 3 unused ones (the base vertex),
        // two triangles a cell, indexed.
        const int G = 16;
        std::vector<float> vtx(4 * 3, 0.0f);
        for (int y = 0; y <= G; ++y)
            for (int x = 0; x <= G; ++x) {
                vtx.push_back(-0.9f + 1.8f * x / G); vtx.push_back(-0.9f + 1.8f * y / G);
                vtx.push_back(0.5f); vtx.push_back(1.0f);
            }
        std::vector<uint16_t> idx;
        for (int y = 0; y < G; ++y)
            for (int x = 0; x < G; ++x) {
                const uint16_t a = (uint16_t)(y * (G + 1) + x), b = (uint16_t)(a + 1),
                               c = (uint16_t)(a + G + 1), d = (uint16_t)(c + 1);
                for (uint16_t v : { a, b, c, b, d, c }) idx.push_back(v);
            }
        auto vb2 = Upload(g, vtx.data(), vtx.size() * 4);
        auto ib2 = Upload(g, idx.data(), idx.size() * 2);
        D3D12_VERTEX_BUFFER_VIEW vv{ vb2->GetGPUVirtualAddress(), (UINT)(vtx.size() * 4), 16 };
        D3D12_INDEX_BUFFER_VIEW iv{ ib2->GetGPUVirtualAddress(), (UINT)(idx.size() * 2), DXGI_FORMAT_R16_UINT };
        D3D12_INPUT_ELEMENT_DESC ie2{ "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0,
                                      D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
        auto mk = [&](IDxcBlob* vsb, IDxcBlob* psb, bool points) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
            d.pRootSignature = rs.Get();
            d.VS = { vsb->GetBufferPointer(), vsb->GetBufferSize() };
            if (psb) d.PS = { psb->GetBufferPointer(), psb->GetBufferSize() };
            d.BlendState.RenderTarget[0].RenderTargetWriteMask = psb ? D3D12_COLOR_WRITE_ENABLE_ALL : 0;
            d.SampleMask = 0xFFFFFFFF;
            d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            d.RasterizerState.DepthClipEnable = TRUE;
            d.DepthStencilState.DepthEnable = psb ? TRUE : FALSE;
            d.DepthStencilState.DepthWriteMask = psb ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
            d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
            d.InputLayout = { &ie2, 1 };
            d.PrimitiveTopologyType = points ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            d.NumRenderTargets = 1;
            d.RTVFormats[0] = DXGI_FORMAT_R32G32B32A32_FLOAT;
            d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            d.SampleDesc.Count = 1;
            ComPtr<ID3D12PipelineState> p;
            HR(g.dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&p)), "CreateGraphicsPipelineState (vs probe)");
            return p;
        };
        auto ps2 = dxc.compile(kVsPS, L"ps_6_5");
        const UINT bufBytes2 = 4 + 65536 * 4 + 65536 * 32;
        auto nodes2 = Buffer(g.dev.Get(), bufBytes2, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST,
                             D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        std::vector<uint32_t> init2(1 + 65536, 0xFFFFFFFFu);
        init2[0] = 0;
        auto initB = Upload(g, init2.data(), init2.size() * 4);
        g.list->CopyBufferRegion(nodes2.Get(), 0, initB.Get(), 0, init2.size() * 4);
        Barrier(g.list.Get(), nodes2.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        auto rtv2 = rtvH->GetCPUDescriptorHandleForHeapStart();
        auto dsv2 = dsvH->GetCPUDescriptorHandleForHeapStart();
        g.list->ClearRenderTargetView(rtv2, clear, 0, nullptr);
        g.list->ClearDepthStencilView(dsv2, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        D3D12_VIEWPORT vp2{ 0, 0, (float)kW, (float)kH, 0, 1 };
        D3D12_RECT sc2{ 0, 0, (LONG)kW, (LONG)kH };
        auto draw = [&](ID3D12PipelineState* p, bool points) {
            g.list->SetPipelineState(p);
            g.list->SetGraphicsRootSignature(rs.Get());
            g.list->SetGraphicsRootShaderResourceView(0, tlas->GetGPUVirtualAddress());
            g.list->SetGraphicsRootUnorderedAccessView(1, nodes2->GetGPUVirtualAddress());
            const UINT wh3[2] = { kW, kH };
            g.list->SetGraphicsRoot32BitConstants(2, 2, wh3, 0);
            g.list->OMSetRenderTargets(1, &rtv2, FALSE, &dsv2);
            g.list->RSSetViewports(1, &vp2);
            g.list->RSSetScissorRects(1, &sc2);
            g.list->IASetPrimitiveTopology(points ? D3D_PRIMITIVE_TOPOLOGY_POINTLIST : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g.list->IASetVertexBuffers(0, 1, &vv);
            g.list->IASetIndexBuffer(&iv);
            g.list->DrawIndexedInstanced((UINT)idx.size(), 2, 0, 3, 0);
        };
        std::vector<ComPtr<ID3D12PipelineState>> live2;
        if (!split) {
            auto vs = dxc.compile(std::string(kVsCommon) + kVsOrig, L"vs_6_5");
            auto p = mk(vs.Get(), ps2.Get(), false);
            live2.push_back(p);
            draw(p.Get(), false);
        } else {
            auto va = dxc.compile(std::string(kVsCommon) + VsA(g_noKeyVs), L"vs_6_5");
            auto vbB = dxc.compile(std::string(kVsCommon) + VsB(g_noKeyVs), L"vs_6_5");
            auto q = dxc.compile(kVsQ, L"cs_6_5");
            auto p1 = mk(va.Get(), nullptr, true);
            auto p2 = mk(vbB.Get(), ps2.Get(), false);
            D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
            cd.pRootSignature = rs.Get();
            cd.CS = { q->GetBufferPointer(), q->GetBufferSize() };
            ComPtr<ID3D12PipelineState> pq;
            HR(g.dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&pq)), "CreateComputePipelineState (vs Q)");
            live2.push_back(p1); live2.push_back(p2); live2.push_back(pq);
            draw(p1.Get(), true);
            UavBarrier(g.list.Get());
            g.list->SetPipelineState(pq.Get());
            g.list->SetComputeRootSignature(rs.Get());
            g.list->SetComputeRootShaderResourceView(0, tlas->GetGPUVirtualAddress());
            g.list->SetComputeRootUnorderedAccessView(1, nodes2->GetGPUVirtualAddress());
            g.list->Dispatch(65536 / 64, 1, 1);
            UavBarrier(g.list.Get());
            draw(p2.Get(), false);
        }
        const UINT pitch2 = kW * 16;
        auto rb2 = Buffer(g.dev.Get(), (UINT64)pitch2 * kH, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
        auto nrb = Buffer(g.dev.Get(), 4, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
        Barrier(g.list.Get(), rt.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        Barrier(g.list.Get(), nodes2.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        g.list->CopyBufferRegion(nrb.Get(), 0, nodes2.Get(), 0, 4);
        D3D12_TEXTURE_COPY_LOCATION dst2{}, src2{};
        dst2.pResource = rb2.Get(); dst2.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst2.PlacedFootprint.Footprint = { DXGI_FORMAT_R32G32B32A32_FLOAT, kW, kH, 1, pitch2 };
        src2.pResource = rt.Get(); src2.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        g.list->CopyTextureRegion(&dst2, 0, 0, 0, &src2, nullptr);
        g.flush();
        void* pm = nullptr;
        HR(nrb->Map(0, nullptr, &pm), "map count");
        std::printf("[%s] vertex nodes written: %u (indices %u x 2 instances)\n", warp ? "warp" : "hw",
                    *static_cast<UINT*>(pm), (unsigned)idx.size());
        nrb->Unmap(0, nullptr);
        HR(rb2->Map(0, nullptr, &pm), "map readback");
        FILE* fo = std::fopen(outPath, "wb");
        if (!fo) throw std::runtime_error("cannot write the output");
        std::fwrite(pm, 1, (size_t)pitch2 * kH, fo);
        std::fclose(fo);
        rb2->Unmap(0, nullptr);
        std::printf("[%s] wrote %s\n", warp ? "warp" : "hw", outPath);
        return 0;
    }
    if (!g_replayIn.empty()) {
        std::vector<char> img(kW * kH * 16);
        FILE* fi = std::fopen(g_replayIn.c_str(), "rb");
        if (!fi || std::fread(img.data(), 1, img.size(), fi) != img.size())
            throw std::runtime_error("cannot read " + g_replayIn);
        std::fclose(fi);
        auto up = Upload(g, img.data(), img.size());
        auto buf = Buffer(g.dev.Get(), img.size(), D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST,
                          D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        g.list->CopyBufferRegion(buf.Get(), 0, up.Get(), 0, img.size());
        Barrier(g.list.Get(), buf.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        auto cs = dxc.compile(ReadText(g_csFile), L"cs_6_5");
        D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
        cd.pRootSignature = rs.Get();
        cd.CS = { cs->GetBufferPointer(), cs->GetBufferSize() };
        ComPtr<ID3D12PipelineState> pc;
        HR(g.dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&pc)), "CreateComputePipelineState (replay)");
        const UINT wh2[2] = { kW, kH };
        g.list->SetPipelineState(pc.Get());
        g.list->SetComputeRootSignature(rs.Get());
        g.list->SetComputeRootShaderResourceView(0, tlas->GetGPUVirtualAddress());
        g.list->SetComputeRootUnorderedAccessView(1, buf->GetGPUVirtualAddress());
        g.list->SetComputeRoot32BitConstants(2, 2, wh2, 0);
        g.list->Dispatch((kW * kH + 63) / 64, 1, 1);
        Barrier(g.list.Get(), buf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        auto rb = Buffer(g.dev.Get(), img.size(), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
        g.list->CopyBufferRegion(rb.Get(), 0, buf.Get(), 0, img.size());
        g.flush();
        void* p = nullptr;
        HR(rb->Map(0, nullptr, &p), "map replay");
        FILE* fo = std::fopen(outPath, "wb");
        if (!fo) throw std::runtime_error("cannot write the output");
        std::fwrite(p, 1, img.size(), fo);
        std::fclose(fo);
        rb->Unmap(0, nullptr);
        std::printf("[%s] replayed %s through %s into %s\n", warp ? "warp" : "hw", g_replayIn.c_str(),
                    g_csFile.c_str(), outPath);
        return 0;
    }
    const bool vsDxil = g_vsFile.size() > 5 && g_vsFile.substr(g_vsFile.size() - 5) == ".dxil";
    auto vs = vsDxil ? dxc.load(ReadText(g_vsFile)) : !g_vsFile.empty() ? dxc.compile(ReadText(g_vsFile), g_vsFile.find("sm66") != std::string::npos
                                                                     ? L"vs_6_6" : L"vs_6_5")
                                : dxc.compile(g_inst > 1 ? kVSInst : kVS, L"vs_6_5");
    ComPtr<IDxcBlob> gs;
    if (!g_gsFile.empty()) gs = dxc.compile(ReadText(g_gsFile), L"gs_6_5");
    ComPtr<IDxcBlob> hs, dsh;
    if (!g_hsFile.empty()) hs = dxc.compile(ReadText(g_hsFile), L"hs_6_5");
    if (!g_dsFile.empty()) dsh = dxc.compile(ReadText(g_dsFile), L"ds_6_5");
    D3D12_INPUT_ELEMENT_DESC ie{ "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0,
                                 D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
    auto pso = [&](ID3DBlob*, IDxcBlob* ps, bool colour, bool depthWrite) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
        d.pRootSignature = rs.Get();
        d.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
        if (gs) d.GS = { gs->GetBufferPointer(), gs->GetBufferSize() };
        if (hs) d.HS = { hs->GetBufferPointer(), hs->GetBufferSize() };
        if (dsh) d.DS = { dsh->GetBufferPointer(), dsh->GetBufferSize() };
        d.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
        d.BlendState.RenderTarget[0].RenderTargetWriteMask = colour ? D3D12_COLOR_WRITE_ENABLE_ALL : 0;
        d.SampleMask = 0xFFFFFFFF;
        d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        d.RasterizerState.DepthClipEnable = TRUE;
        d.DepthStencilState.DepthEnable = TRUE;
        d.DepthStencilState.DepthWriteMask = depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        d.InputLayout = { &ie, 1 };
        d.PrimitiveTopologyType = hs ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        d.NumRenderTargets = 1;
        d.RTVFormats[0] = DXGI_FORMAT_R32G32B32A32_FLOAT;
        d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        d.SampleDesc.Count = 1;
        if (g_so) {
            d.StreamOutput.pSODeclaration = g_soExtra ? kSoDeclExtra : kSoDecl;
            d.StreamOutput.NumEntries = g_soExtra ? 3 : 2;
            d.StreamOutput.pBufferStrides = g_soExtra ? &kSoStrideExtra : &kSoStride;
            d.StreamOutput.NumStrides = 1;
            d.StreamOutput.RasterizedStream = g_so == 2 ? D3D12_SO_NO_RASTERIZED_STREAM : 0;
        }
        ComPtr<ID3D12PipelineState> p;
        if (g_stream) {
            // --stream (0.97.0): the same pipeline through CreatePipelineState,
            // as an engine with a unified cache makes it: DEPTH_STENCIL1, and
            // no BLEND subobject when the default (every channel) is meant.
            std::vector<BYTE> sb;
            auto add = [&](D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t, const void* v, size_t size, size_t align) {
                const size_t at = (sizeof(UINT) + align - 1) & ~(align - 1);
                const size_t step = (at + size + sizeof(void*) - 1) & ~(sizeof(void*) - 1);
                const size_t base = sb.size();
                sb.resize(base + step, 0);
                std::memcpy(&sb[base], &t, sizeof(UINT));
                std::memcpy(&sb[base + at], v, size);
            };
#define ADD(T, v) add(T, &(v), sizeof(v), alignof(decltype(v)))
            ID3D12RootSignature* r = d.pRootSignature;
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE, r);
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS, d.VS);
            if (d.HS.pShaderBytecode) ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS, d.HS);
            if (d.DS.pShaderBytecode) ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS, d.DS);
            if (d.GS.pShaderBytecode) ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS, d.GS);
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, d.PS);
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_INPUT_LAYOUT, d.InputLayout);
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY, d.PrimitiveTopologyType);
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER, d.RasterizerState);
            D3D12_DEPTH_STENCIL_DESC1 ds{};
            ds.DepthEnable = d.DepthStencilState.DepthEnable;
            ds.DepthWriteMask = d.DepthStencilState.DepthWriteMask;
            ds.DepthFunc = d.DepthStencilState.DepthFunc;
            ds.StencilReadMask = ds.StencilWriteMask = 0xFF;
            for (auto* f : { &ds.FrontFace, &ds.BackFace }) {
                f->StencilFailOp = f->StencilDepthFailOp = f->StencilPassOp = D3D12_STENCIL_OP_KEEP;
                f->StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            }
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1, ds);
            if (!colour) ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND, d.BlendState);
            D3D12_RT_FORMAT_ARRAY rtf{};
            rtf.NumRenderTargets = 1; rtf.RTFormats[0] = d.RTVFormats[0];
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS, rtf);
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT, d.DSVFormat);
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC, d.SampleDesc);
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK, d.SampleMask);
            if (g_so) ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_STREAM_OUTPUT, d.StreamOutput);
#undef ADD
            ComPtr<ID3D12Device2> d2;
            HR(g.dev.As(&d2), "ID3D12Device2");
            D3D12_PIPELINE_STATE_STREAM_DESC sd{ sb.size(), sb.data() };
            HR(d2->CreatePipelineState(&sd, IID_PPV_ARGS(&p)), "CreatePipelineState");
            return p;
        }
        HR(g.dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&p)), "CreateGraphicsPipelineState");
        return p;
    };

    // The node buffer: counter 0, every list head empty.
    const UINT bufBytes = kNodeBase + kNodes * kNodeBytes;
    auto nodes = Buffer(g.dev.Get(), bufBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST,
                        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    std::vector<uint32_t> init(kNodeBase / 4, 0xFFFFFFFFu);
    init[0] = 0;
    auto initBuf = Upload(g, init.data(), init.size() * 4);
    g.list->CopyBufferRegion(nodes.Get(), 0, initBuf.Get(), 0, init.size() * 4);
    Barrier(g.list.Get(), nodes.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

    auto rtvh = rtvH->GetCPUDescriptorHandleForHeapStart();
    auto dsvh = dsvH->GetCPUDescriptorHandleForHeapStart();
    g.list->ClearRenderTargetView(rtvh, clear, 0, nullptr);
    g.list->ClearDepthStencilView(dsvh, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    D3D12_VIEWPORT vp{ 0, 0, (float)kW, (float)kH, 0, 1 };
    D3D12_RECT sc{ 0, 0, (LONG)kW, (LONG)kH };
    const UINT wh[2] = { kW, kH };
    // --so (0.102.0): the stream output buffer and its filled size, zero.
    ComPtr<ID3D12Resource> soBuf, soFill;
    if (g_so) {
        soBuf = Buffer(g.dev.Get(), kSoBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
        Barrier(g.list.Get(), soBuf.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_STREAM_OUT);
        soFill = Buffer(g.dev.Get(), 64, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
        const UINT64 zero[8] = {};
        auto z = Upload(g, zero, sizeof(zero));
        g.list->CopyBufferRegion(soFill.Get(), 0, z.Get(), 0, sizeof(zero));
        Barrier(g.list.Get(), soFill.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_STREAM_OUT);
        g.flush();
    }
    // --query (0.103.0).
    ComPtr<ID3D12QueryHeap> qHeap;
    ComPtr<ID3D12Resource> qRb;
    D3D12_QUERY_TYPE qType = D3D12_QUERY_TYPE_OCCLUSION;
    if (g_query) {
        D3D12_QUERY_HEAP_DESC qd{};
        qd.Count = 1;
        qd.Type = g_query == 1 ? D3D12_QUERY_HEAP_TYPE_OCCLUSION
                : g_query == 2 ? D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS : D3D12_QUERY_HEAP_TYPE_SO_STATISTICS;
        qType = g_query == 1 ? D3D12_QUERY_TYPE_OCCLUSION
              : g_query == 2 ? D3D12_QUERY_TYPE_PIPELINE_STATISTICS : D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0;
        HR(g.dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&qHeap)), "CreateQueryHeap");
        qRb = Buffer(g.dev.Get(), 256, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    }
    auto bindDraw = [&](ID3D12PipelineState* p) {
        g.list->SetPipelineState(p);
        g.list->SetGraphicsRootSignature(rs.Get());
        g.list->SetGraphicsRootShaderResourceView(0, tlas->GetGPUVirtualAddress());
        g.list->SetGraphicsRootUnorderedAccessView(1, nodes->GetGPUVirtualAddress());
        g.list->SetGraphicsRoot32BitConstants(2, 2, wh, 0);
        g.list->OMSetRenderTargets(1, &rtvh, FALSE, &dsvh);
        g.list->RSSetViewports(1, &vp);
        g.list->RSSetScissorRects(1, &sc);
        g.list->IASetPrimitiveTopology(hs ? D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST
                                          : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g.list->IASetVertexBuffers(0, 1, &vbv);
        auto issue = [&] {
            if (g_indirect) {
                if (g_indexed) g.list->IASetIndexBuffer(&ibv);
                if (g_rootArgs) g.list->SetGraphicsRootConstantBufferView(3, rootCb->GetGPUVirtualAddress() + 1024);
                g.list->ExecuteIndirect(drawSig.Get(), commands, argBuf.Get(), 0, countBuf.Get(), countBuf ? 4 : 0);
            } else {
                if (gridN) {
                    g.list->IASetIndexBuffer(&ibv);
                    g.list->DrawIndexedInstanced(gridN, g_inst, 0, 3, 0);
                } else {
                    g.list->DrawInstanced(9, g_inst, 0, 0);
                }
            }
        };
        if (g_queryOuter) issue();   // outside the query: must not count
        if (g_query) g.list->BeginQuery(qHeap.Get(), qType, 0);
        if (g_so) {
            if (g_soProbe) {
                D3D12_STREAM_OUTPUT_BUFFER_VIEW none[4] = {};
                g.list->SOSetTargets(0, 4, g_soProbe == 1 ? none : nullptr);
                issue();
            }
            D3D12_STREAM_OUTPUT_BUFFER_VIEW v{ soBuf->GetGPUVirtualAddress(), kSoBytes, soFill->GetGPUVirtualAddress() };
            g.list->SOSetTargets(0, 1, &v);
        }
        issue();
        if (g_query) {
            g.list->EndQuery(qHeap.Get(), qType, 0);
            g.list->ResolveQueryData(qHeap.Get(), qType, 0, 1, qRb.Get(), 0);
        }
        if (g_queryOuter) issue();
    };
    std::vector<ComPtr<ID3D12PipelineState>> live;   // held until the list has run
    ComPtr<ID3D12CommandSignature> msSig;            // an indirect DispatchMesh's (0.107.0), likewise
    ComPtr<ID3D12Resource> msArgs, msCount;
    if (!g_msFile.empty()) {
        D3D12_FEATURE_DATA_D3D12_OPTIONS7 m7{};
        g.dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &m7, sizeof(m7));
        if (m7.MeshShaderTier == D3D12_MESH_SHADER_TIER_NOT_SUPPORTED)
            throw std::runtime_error("this device has no mesh shaders");
        const wchar_t* msModel = g_msFile.find("sm66") != std::string::npos ? L"ms_6_6" : L"ms_6_5";
        auto msb = dxc.compile(ReadText(g_msFile), msModel);
        ComPtr<IDxcBlob> asb;
        if (!g_asFile.empty())
            asb = dxc.compile(ReadText(g_asFile), g_asFile.find("sm66") != std::string::npos ? L"as_6_6" : L"as_6_5");
        // --ps (0.108.0): a RayQuery pixel shader behind the mesh shader.
        auto psb = g_psFile.empty() ? dxc.compile(kVsGridPS, L"ps_6_5")
                                    : dxc.compile(ReadText(g_psFile), g_psFile.find("sm66") != std::string::npos
                                                                          ? L"ps_6_6" : L"ps_6_5");
        std::vector<BYTE> sb;
        auto add = [&](D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t, const void* v, size_t size, size_t align) {
            const size_t at = (sizeof(UINT) + align - 1) & ~(align - 1);
            const size_t step = (at + size + sizeof(void*) - 1) & ~(sizeof(void*) - 1);
            const size_t base = sb.size();
            sb.resize(base + step, 0);
            std::memcpy(&sb[base], &t, sizeof(UINT));
            std::memcpy(&sb[base + at], v, size);
        };
#define ADD(T, v) add(T, &(v), sizeof(v), alignof(decltype(v)))
        ID3D12RootSignature* r = rs.Get();
        ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE, r);
        D3D12_SHADER_BYTECODE ms{ msb->GetBufferPointer(), msb->GetBufferSize() };
        ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS, ms);
        if (asb) {
            D3D12_SHADER_BYTECODE as{ asb->GetBufferPointer(), asb->GetBufferSize() };
            ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS, as);
        }
        D3D12_SHADER_BYTECODE psc{ psb->GetBufferPointer(), psb->GetBufferSize() };
        ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, psc);
        D3D12_RASTERIZER_DESC rd{};
        rd.FillMode = D3D12_FILL_MODE_SOLID; rd.CullMode = D3D12_CULL_MODE_NONE; rd.DepthClipEnable = TRUE;
        ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER, rd);
        D3D12_DEPTH_STENCIL_DESC1 dsd{};
        dsd.DepthEnable = TRUE; dsd.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL; dsd.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        dsd.StencilReadMask = dsd.StencilWriteMask = 0xFF;
        for (auto* f : { &dsd.FrontFace, &dsd.BackFace }) {
            f->StencilFailOp = f->StencilDepthFailOp = f->StencilPassOp = D3D12_STENCIL_OP_KEEP;
            f->StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        }
        ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1, dsd);
        D3D12_RT_FORMAT_ARRAY rtf{};
        rtf.NumRenderTargets = 1; rtf.RTFormats[0] = DXGI_FORMAT_R32G32B32A32_FLOAT;
        ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS, rtf);
        DXGI_FORMAT dfmt = DXGI_FORMAT_D32_FLOAT;
        ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT, dfmt);
        DXGI_SAMPLE_DESC sdc{ 1, 0 };
        ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC, sdc);
        UINT smask = 0xFFFFFFFF;
        ADD(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK, smask);
#undef ADD
        ComPtr<ID3D12Device2> d2;
        HR(g.dev.As(&d2), "ID3D12Device2");
        D3D12_PIPELINE_STATE_STREAM_DESC sdd{ sb.size(), sb.data() };
        ComPtr<ID3D12PipelineState> mp;
        HR(d2->CreatePipelineState(&sdd, IID_PPV_ARGS(&mp)), "CreatePipelineState (mesh)");
        live.push_back(mp);
        ComPtr<ID3D12GraphicsCommandList6> l6;
        HR(g.list.As(&l6), "ID3D12GraphicsCommandList6");
        g.list->SetPipelineState(mp.Get());
        g.list->SetGraphicsRootSignature(rs.Get());
        g.list->SetGraphicsRootShaderResourceView(0, tlas->GetGPUVirtualAddress());
        g.list->SetGraphicsRootUnorderedAccessView(1, nodes->GetGPUVirtualAddress());
        g.list->SetGraphicsRoot32BitConstants(2, 2, wh, 0);
        g.list->OMSetRenderTargets(1, &rtvh, FALSE, &dsvh);
        g.list->RSSetViewports(1, &vp);
        g.list->RSSetScissorRects(1, &sc);
        // --indirect (0.107.0): an ExecuteIndirect of DISPATCH_MESH commands,
        // stride 16, from a default-heap buffer: 8x8 groups, none (0x1x1),
        // then 16x16, so every command's groups start at 0 again and the last
        // draws what the first did not (behind the first's depth, the rest);
        // --count adds a count buffer of 2, which holds the 16x16 back.
        if (g_indirect) {
            D3D12_INDIRECT_ARGUMENT_DESC ad{};
            ad.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH;
            D3D12_COMMAND_SIGNATURE_DESC sd{ 16, 1, &ad, 0 };
            if (!g_rootArgs)
                HR(g.dev->CreateCommandSignature(&sd, nullptr, IID_PPV_ARGS(&msSig)), "CreateCommandSignature (mesh)");
            else rootSig(D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH, 12, 32, &msSig);
            const UINT n = asb ? 4 : 16, h = n / 2;
            std::vector<UINT> a = { h, h, 1, 0, 0, 1, 1, 0, n, n, 1, 0 };
            if (g_rootArgs) {
                // --rootargs (0.123.0): each command's root arguments first, 32 bytes a command.
                std::vector<UINT> r;
                for (UINT i = 0; i < 3; ++i) {
                    rootWords(i, &r);
                    for (UINT k = 0; k < 4; ++k) r.push_back(a[4 * i + k]);
                }
                a = r;
            }
            auto put = [&](const void* data, size_t bytes) {
                auto up = Upload(g, data, bytes);
                auto r = Buffer(g.dev.Get(), bytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
                g.list->CopyBufferRegion(r.Get(), 0, up.Get(), 0, bytes);
                Barrier(g.list.Get(), r.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
                held.push_back(up);
                return r;
            };
            msArgs = put(a.data(), a.size() * 4);
            if (g_count) {
                const UINT c[4] = { 0, 2, 0, 0 };   // the count at offset 4
                msCount = put(c, sizeof(c));
            }
        }
        if (g_query) g.list->BeginQuery(qHeap.Get(), qType, 0);
        if (g_rootArgs) g.list->SetGraphicsRootConstantBufferView(3, rootCb->GetGPUVirtualAddress() + 1024);
        if (g_indirect)
            g.list->ExecuteIndirect(msSig.Get(), 3, msArgs.Get(), 0, msCount.Get(), msCount ? 4 : 0);
        else
            l6->DispatchMesh(asb ? 4 : 16, asb ? 4 : 16, 1);
        if (g_query) {
            g.list->EndQuery(qHeap.Get(), qType, 0);
            g.list->ResolveQueryData(qHeap.Get(), qType, 0, 1, qRb.Get(), 0);
        }
    } else if (!split) {
        std::string src = !g_vsFile.empty() ? std::string(kVsGridPS) : kPS;
        const wchar_t* model = L"ps_6_5";
        if (!g_psFile.empty()) {
            FILE* fi = std::fopen(g_psFile.c_str(), "rb");
            if (!fi) throw std::runtime_error("cannot read " + g_psFile);
            src.clear();
            char buf[4096];
            for (size_t n; (n = std::fread(buf, 1, sizeof(buf), fi)) > 0;) src.append(buf, n);
            std::fclose(fi);
            if (g_psFile.find("sm66") != std::string::npos) model = L"ps_6_6";
        }
        const bool dxil = g_psFile.size() > 5 && g_psFile.substr(g_psFile.size() - 5) == ".dxil";
        auto ps = dxil ? dxc.load(src) : dxc.compile(src, model);
        auto p = pso(nullptr, ps.Get(), true, true);
        live.push_back(p);
        bindDraw(p.Get());
    } else {
        auto psa = dxc.compile(kPSA, L"ps_6_5");
        auto psb = dxc.compile(PSB(nokey), L"ps_6_5");
        auto q = dxc.compile(kQ, L"cs_6_5");
        auto p1 = pso(nullptr, psa.Get(), false, false);
        auto p2 = pso(nullptr, psb.Get(), true, true);
        D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
        cd.pRootSignature = rs.Get();
        cd.CS = { q->GetBufferPointer(), q->GetBufferSize() };
        ComPtr<ID3D12PipelineState> pq;
        HR(g.dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&pq)), "CreateComputePipelineState (Q)");
        live.push_back(p1); live.push_back(p2); live.push_back(pq);
        bindDraw(p1.Get());                       // pass 1
        UavBarrier(g.list.Get());
        g.list->SetPipelineState(pq.Get());       // the queries
        g.list->SetComputeRootSignature(rs.Get());
        g.list->SetComputeRootShaderResourceView(0, tlas->GetGPUVirtualAddress());
        g.list->SetComputeRootUnorderedAccessView(1, nodes->GetGPUVirtualAddress());
        g.list->Dispatch((kNodes + 63) / 64, 1, 1);
        UavBarrier(g.list.Get());
        bindDraw(p2.Get());                       // pass 2
    }
    // Read the target back.
    const UINT pitch = kW * 16;
    auto rb = Buffer(g.dev.Get(), (UINT64)pitch * kH, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    Barrier(g.list.Get(), rt.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
    dst.pResource = rb.Get(); dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint = { DXGI_FORMAT_R32G32B32A32_FLOAT, kW, kH, 1, pitch };
    src.pResource = rt.Get(); src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    g.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    ComPtr<ID3D12Resource> uRb;
    if (g_uavOut) {
        uRb = Buffer(g.dev.Get(), 64, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
        Barrier(g.list.Get(), nodes.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        g.list->CopyBufferRegion(uRb.Get(), 0, nodes.Get(), 0, 64);
    }
    ComPtr<ID3D12Resource> soRb;
    if (g_so) {
        soRb = Buffer(g.dev.Get(), kSoBytes + 64, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
        Barrier(g.list.Get(), soBuf.Get(), D3D12_RESOURCE_STATE_STREAM_OUT, D3D12_RESOURCE_STATE_COPY_SOURCE);
        Barrier(g.list.Get(), soFill.Get(), D3D12_RESOURCE_STATE_STREAM_OUT, D3D12_RESOURCE_STATE_COPY_SOURCE);
        g.list->CopyBufferRegion(soRb.Get(), 0, soFill.Get(), 0, 8);
        g.list->CopyBufferRegion(soRb.Get(), 64, soBuf.Get(), 0, kSoBytes);
    }
    g.flush();
    void* p = nullptr;
    HR(rb->Map(0, nullptr, &p), "map readback");
    FILE* fo = std::fopen(outPath, "wb");
    if (!fo) throw std::runtime_error("cannot write the output");
    std::fwrite(p, 1, (size_t)pitch * kH, fo);
    std::fclose(fo);
    rb->Unmap(0, nullptr);
    if (g_so) {
        HR(soRb->Map(0, nullptr, &p), "map stream output");
        UINT64 filled = *static_cast<UINT64*>(p);
        if (filled > kSoBytes) filled = kSoBytes;   // written as it came; past the buffer the rest is lost
        FILE* fs = std::fopen((std::string(outPath) + ".so").c_str(), "wb");
        if (!fs) throw std::runtime_error("cannot write the stream output");
        std::fwrite(p, 1, 8, fs);
        std::fwrite(static_cast<char*>(p) + 64, 1, (size_t)filled, fs);
        std::fclose(fs);
        soRb->Unmap(0, nullptr);
        std::printf("[%s] stream output %llu bytes\n", warp ? "warp" : "hw", *static_cast<unsigned long long*>(p));
    }
    if (g_uavOut) {
        HR(uRb->Map(0, nullptr, &p), "map u0");
        FILE* fu = std::fopen((std::string(outPath) + ".u").c_str(), "wb");
        if (!fu) throw std::runtime_error("cannot write u0");
        std::fwrite(p, 1, 64, fu);
        std::fclose(fu);
        const UINT* u = static_cast<const UINT*>(p);
        std::printf("[%s] u0 %u %u %u %u\n", warp ? "warp" : "hw", u[0], u[1], u[2], u[3]);
        uRb->Unmap(0, nullptr);
    }
    if (g_query) {
        HR(qRb->Map(0, nullptr, &p), "map query");
        UINT64 v[12] = {};
        v[0] = (UINT64)g_query;
        std::memcpy(v + 1, p, 11 * 8);
        qRb->Unmap(0, nullptr);
        FILE* fq = std::fopen((std::string(outPath) + ".q").c_str(), "wb");
        if (!fq) throw std::runtime_error("cannot write the query");
        std::fwrite(v, 8, 12, fq);
        std::fclose(fq);
        std::printf("[%s] query %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu\n", warp ? "warp" : "hw",
                    v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]);
    }
    std::printf("[%s] wrote %s\n", warp ? "warp" : "hw", outPath);
    return 0;
}

static int Diff(const char* a, const char* b) {
    auto read = [](const char* path) {
        std::vector<float> v(kW * kH * 4);
        FILE* f = std::fopen(path, "rb");
        if (!f || std::fread(v.data(), 4, v.size(), f) != v.size()) throw std::runtime_error("cannot read input");
        std::fclose(f);
        return v;
    };
    auto x = read(a), y = read(b);
    UINT bad = 0, drawn = 0, hits = 0, prims[3] = { 0, 0, 0 };
    for (UINT i = 0; i < kW * kH; ++i) {
        bool same = true;
        for (int c = 0; c < 4; ++c) if (std::fabs(x[i * 4 + c] - y[i * 4 + c]) > 1e-4f) same = false;
        if (!same) ++bad;
        if (x[i * 4] > -8.5f) {
            ++drawn;
            if (x[i * 4] >= 0) ++hits;
            const int pr = (int)x[i * 4 + 1];
            if (pr >= 0 && pr < 3) ++prims[pr];
        }
    }
    std::printf("pixels drawn %u (primitive 0/1/2: %u %u %u), of them hit %u; pixels differing %u\n", drawn,
                prims[0], prims[1], prims[2], hits, bad);
    // The stream output (0.102.0), when the first was written with it: its
    // filled size, then every dword as a float.
    auto readAll = [](const std::string& path, std::vector<char>* v) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        char b[65536];
        for (size_t n; (n = std::fread(b, 1, sizeof(b), f)) > 0;) v->insert(v->end(), b, b + n);
        std::fclose(f);
        return true;
    };
    std::vector<char> sa, sb;
    if (readAll(std::string(a) + ".so", &sa)) {
        if (!readAll(std::string(b) + ".so", &sb)) sb.clear();
        UINT64 fa = 0, fb = 0;
        if (sa.size() >= 8) std::memcpy(&fa, sa.data(), 8);
        if (sb.size() >= 8) std::memcpy(&fb, sb.data(), 8);
        UINT sbad = 0;
        const size_t n = (std::min)(sa.size(), sb.size());
        for (size_t i = 8; i + 4 <= n; i += 4) {
            float x0, y0;
            std::memcpy(&x0, &sa[i], 4); std::memcpy(&y0, &sb[i], 4);
            if (!(std::fabs(x0 - y0) <= 1e-4f)) ++sbad;
        }
        std::printf("stream output %llu and %llu bytes, values differing %u\n", (unsigned long long)fa,
                    (unsigned long long)fb, sbad);
        if (fa != fb || sa.size() != sb.size() || sbad) ++bad;
    }
    // u0 (0.103.0), when the first was written with it: exactly.
    std::vector<char> ua, ub;
    if (readAll(std::string(a) + ".u", &ua)) {
        if (!readAll(std::string(b) + ".u", &ub)) ub.clear();
        UINT x0[4] = {}, y0[4] = {};
        if (ua.size() >= 16) std::memcpy(x0, ua.data(), 16);
        if (ub.size() >= 16) std::memcpy(y0, ub.data(), 16);
        const bool same = ua == ub;
        std::printf("u0 %u %u against %u %u, %s\n", x0[0], x0[1], y0[0], y0[1], same ? "the same" : "different");
        if (!same) ++bad;
    }
    // The query (0.103.0), when the first was written with one.
    std::vector<char> qa, qb;
    if (readAll(std::string(a) + ".q", &qa)) {
        if (!readAll(std::string(b) + ".q", &qb)) qb.clear();
        UINT64 x0[12] = {}, y0[12] = {};
        if (qa.size() >= sizeof(x0)) std::memcpy(x0, qa.data(), sizeof(x0));
        if (qb.size() >= sizeof(y0)) std::memcpy(y0, qb.data(), sizeof(y0));
        // Pipeline statistics: IAVertices, IAPrimitives, VSInvocations,
        // GSInvocations, GSPrimitives, CInvocations, CPrimitives, PSInvocations,
        // HSInvocations, DSInvocations, CSInvocations (fields 1..11).
        static const bool exactStats[12] = { true, true, true, false, true, true, true, false, false, true, false, true };
        const int n = x0[0] == 1 ? 2 : x0[0] == 2 ? 12 : 3;
        UINT qbad = qa.size() != qb.size() || x0[0] != y0[0];
        std::string sx, sy;
        for (int i = 1; i < n; ++i) {
            if ((x0[0] != 2 || exactStats[i]) && x0[i] != y0[i]) ++qbad;
            sx += " " + std::to_string(x0[i]);
            sy += " " + std::to_string(y0[i]);
        }
        std::printf("query%s against%s, fields differing %u\n", sx.c_str(), sy.c_str(), qbad);
        if (qbad) ++bad;
    }
    std::printf("RESULT: %s\n", bad ? "DIVERGE" : "MATCH");
    return bad ? 1 : 0;
}

int main(int argc, char** argv) {
    try {
        if (argc >= 4 && std::string(argv[1]) == "diff") return Diff(argv[2], argv[3]);
        if (argc < 3) { std::printf("pstest.exe warp|hw out.bin [--split] [--nokey] | diff a b\n"); return 2; }
        bool split = false, nokey = false;
        for (int i = 3; i < argc; ++i) {
            if (std::string(argv[i]) == "--split") split = true;
            if (std::string(argv[i]) == "--nokey") nokey = true;
            if (std::string(argv[i]) == "--ps" && i + 1 < argc) g_psFile = argv[++i];
            if (std::string(argv[i]) == "--gs" && i + 1 < argc) g_gsFile = argv[++i];
            if (std::string(argv[i]) == "--hs" && i + 1 < argc) g_hsFile = argv[++i];
            if (std::string(argv[i]) == "--ds" && i + 1 < argc) g_dsFile = argv[++i];
            if (std::string(argv[i]) == "--replay" && i + 1 < argc) g_replayIn = argv[++i];
            if (std::string(argv[i]) == "--vsprobe") g_vsProbe = true;
            if (std::string(argv[i]) == "--vs" && i + 1 < argc) g_vsFile = argv[++i];
            if (std::string(argv[i]) == "--nokeyvs") g_noKeyVs = true;
            if (std::string(argv[i]) == "--cs" && i + 1 < argc) g_csFile = argv[++i];
            if (std::string(argv[i]) == "--inst" && i + 1 < argc) g_inst = (UINT)std::atoi(argv[++i]);
            if (std::string(argv[i]) == "--indirect") g_indirect = true;
            if (std::string(argv[i]) == "--stream") g_stream = true;
            if (std::string(argv[i]) == "--so") g_so = (std::max)(g_so, 1);
            if (std::string(argv[i]) == "--sonoraster") g_so = 2;
            if (std::string(argv[i]) == "--soextra") { g_so = (std::max)(g_so, 1); g_soExtra = true; }
            if (std::string(argv[i]) == "--soprobe" && i + 1 < argc) g_soProbe = std::atoi(argv[++i]);
            if (std::string(argv[i]) == "--query" && i + 1 < argc) {
                const std::string q = argv[++i];
                g_query = q == "occ" ? 1 : q == "stats" ? 2 : q == "so" ? 3 : 0;
            }
            if (std::string(argv[i]) == "--queryctl") g_queryOuter = true;
            if (std::string(argv[i]) == "--uavout") g_uavOut = true;
            if (std::string(argv[i]) == "--twice") g_twice = true;
            if (std::string(argv[i]) == "--ms" && i + 1 < argc) g_msFile = argv[++i];
            if (std::string(argv[i]) == "--as" && i + 1 < argc) g_asFile = argv[++i];
            if (std::string(argv[i]) == "--count") g_indirect = g_count = true;
            if (std::string(argv[i]) == "--rootargs") g_indirect = g_rootArgs = true;
            if (std::string(argv[i]) == "--indexed") g_indirect = g_indexed = true;
        }
        return Run(std::string(argv[1]) == "warp", argv[2], split, nokey);
    } catch (const std::exception& e) {
        std::printf("[FATAL] %s\n", e.what());
        return 1;
    }
}
