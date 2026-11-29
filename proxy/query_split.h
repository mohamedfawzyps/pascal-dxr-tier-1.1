// An application's query across the shim's own work (0.103.0).
//
// A split cuts the application's command list in two and runs work on lists
// of the shim's own, and a draw of a RayQuery pixel or vertex shader is drawn
// in several passes. A query (occlusion, pipeline statistics, stream output
// statistics) open across that was ended in another command list than it was
// begun in, which D3D12 refuses: the segment's Close failed ("queries
// outstanding", measured), and with it the application's list. Unreal opens a
// pipeline statistics query around EVERY direct command list whenever it is
// built with stats (`D3D12RHI_ENABLE_PIPELINE_STATISTICS`), so in a
// Development build every split did this.
//
// So the shim ends and resolves each open query where its own work begins (a
// PART), begins it again after, and counts the work that stands for the
// application's (the split draw's last pass) in a part of its own on its own
// list. When the application resolves the query the parts are added in.
#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <memory>
#include <vector>

namespace qsplit {

// What this tracks: everything but timestamps.
bool Tracked(D3D12_QUERY_TYPE t);
// The bytes one resolved value takes.
UINT Bytes(D3D12_QUERY_TYPE t);

// One part: a default buffer holding one resolved value, zero until
// written, in COPY_DEST between uses; and, for a part the shim counts
// itself, a query heap of one.
struct Part {
    Microsoft::WRL::ComPtr<ID3D12Resource> buf;
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> heap;
    D3D12_QUERY_TYPE type = D3D12_QUERY_TYPE_OCCLUSION;
};
using Parts = std::vector<std::shared_ptr<Part>>;

// A new part, zeroed on `cl` (where `owner` records) unless `zero` is
// false (a resolve on `cl` fills it next). Null on failure.
std::shared_ptr<Part> New(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, D3D12_QUERY_TYPE t, bool withHeap,
                          const void* owner, bool zero = true);

// The query ended at (heap, index) had these parts (an empty list forgets
// any it had): what a later resolve of it adds. Recording order.
void Remember(ID3D12QueryHeap* heap, UINT index, const Parts& parts);
Parts Recall(ID3D12QueryHeap* heap, UINT index);

// After the application resolved (heap, index) into `dest` at `offset` on
// `cl`: the value with every part added in, written there. The caller gives
// the application's compute state back after. False with *why on failure.
bool Add(ID3D12GraphicsCommandList* cl, ID3D12Device* dev, ID3D12QueryHeap* heap, D3D12_QUERY_TYPE t, UINT index,
         const Parts& parts, ID3D12Resource* dest, UINT64 offset, const void* owner, const char** why);

}  // namespace qsplit
