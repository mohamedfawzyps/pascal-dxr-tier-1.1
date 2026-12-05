# End to end: a RayQuery COMPUTE shader running on the GTX 1070.
#
# This is the whole project in one test. The application compiles RayQuery,
# creates a compute pipeline and calls Dispatch. None of that can work on Tier
# 1.0 hardware. Through the shim it does:
#
#   CheckFeatureSupport      reports Tier 1.1  (only with DXR_TIER11=1)
#   CreateComputePipelineState  lowers the DXIL, builds a state object and
#                               shader table, returns a stand-in
#   SetPipelineState         recognises the stand-in
#   Dispatch                 becomes DispatchRays, groups times numthreads
#
# WARP running the same shader natively is the oracle, every run.
#
#   .\tools\run_dispatch_test.ps1
#   .\tools\run_dispatch_test.ps1 -Only ms            one section
#   .\tools\run_dispatch_test.ps1 -Only ms -Match 'ms_asq'   and some of its cases
#
# A partial run says so on its last line: it is not the suite.

param(
    # Only these sections: compute (raytest and gitest), ps (pstest: pixel,
    # vertex, geometry and tessellation stages), ms (mesh and amplification).
    [string[]]$Only = @(),
    # Within them only the cases whose name or arguments match this regex,
    # and none of the checks tied to no one case.
    [string]$Match = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
# -Only, split on commas too (powershell -File passes one string).
$Only = @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$known = @('compute', 'ps', 'ms')
foreach ($s in $Only) { if ($known -notcontains $s) { Write-Host "unknown section '$s'; sections: $($known -join ', ')"; Pop-Location; exit 1 } }
function Use-Section($s) { (-not $Only.Count) -or ($Only -contains $s) }
# The cases of a list whose description (made by $key) matches -Match.
function Select-Cases($list, $key) {
    if (-not $Match) { return $list }
    return @($list | Where-Object { (& $key $_) -match $Match })
}


if (-not (Test-Path '.\d3d12.dll')) {
    Write-Host 'd3d12.dll missing; run build_proxy.bat first.'
    Pop-Location; exit 1
}
foreach ($dll in @('dxcompiler.dll', 'dxil.dll')) {
    if (-not (Test-Path ".\$dll")) {
        Write-Host "$dll must sit beside the shim; the rewriter loads it by full path."
        Pop-Location; exit 1
    }
}

# pattern is what raytest builds the scene for; cs picks the shader.
$cases = @(
    @{ name = 'opaque';  pat = 'opaque'; extra = @();
       desc = 'built-in opaque RayQuery, numthreads(8,8,1)' },
    @{ name = 'alpha';   pat = 'alpha';  extra = @();
       desc = 'built-in alpha-tested RayQuery, generated any-hit' },
    @{ name = 'indep';   pat = 'alpha';  extra = @('--cs', 'phase5\cases\rayquery_indep.hlsl');
       desc = 'independent shader, resource read in the Proceed loop, numthreads(16,16,1)' },
    @{ name = 'sm66';    pat = 'alpha';  extra = @('--cs', 'phase5\cases\rayquery_sm66.hlsl');
       desc = 'Shader Model 6.6 binding, which is what Unreal compiles its RayQuery shaders at' },
    @{ name = 'proc';    pat = 'alpha';  extra = @('--cs', 'phase5\cases\rayquery_proc.hlsl', '--proc');
       desc = 'procedural primitives, generated intersection shader' },
    @{ name = 'abort';   pat = 'alpha';  extra = @('--cs', 'phase5\cases\rayquery_abort.hlsl', '--multi');
       desc = 'Abort(), order-independent observable only' },
    @{ name = 'acc';     pat = 'alpha';  extra = @('--cs', 'phase5\cases\rayquery_acc.hlsl', '--multi');
       desc = 'the 11 accessors from the Unreal survey, end to end' },
    @{ name = 'ids';     pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_ids.hlsl', '--multi');
       desc = 'CommittedInstanceIndex and CommittedPrimitiveIndex' },
    # The instances carry DIFFERENT hit group contributions, so the shader
    # table has to be sized to the scene rather than to one record. Measured:
    # with a single record this scene loses exactly the hits belonging to the
    # instance contributing 1, 9248 of 18496, silently. So this case fails if
    # the table stops growing.
    @{ name = 'contrib'; pat = 'alpha';  extra = @('--cs', 'phase5\cases\rayquery_acc.hlsl', '--multi', '--contrib');
       desc = 'nonzero InstanceContributionToHitGroupIndex, table sized to the scene' },
    # A triangle-only shader on a scene that ALSO holds procedural geometry.
    # The shim's hit group is triangles-only and the procedural geometry simply
    # reports nothing, which is the same answer Tier 1.1 gives, since the
    # shader never commits a procedural candidate either. Measured, not assumed:
    # the debug layer is silent on this and on the case that IS wrong, so it
    # settles nothing.
    @{ name = 'mixedtri'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_acc.hlsl', '--mixed');
       desc = 'triangle-only shader on a scene holding procedural geometry too' },
    # The case the shim could not serve at all until per-index typed records.
    # A shader that COMMITS procedural hits, on a scene that also holds
    # triangles, with the two kinds on different records. Slot 0 gets a
    # TRIANGLES hit group whose any-hit always ignores, so the triangle
    # geometry is traversed with a record of the right type and produces
    # nothing. Measured: with that rejecting record replaced by the real one,
    # this scene gives 15418 hits against WARP's 7396, the 8022 difference
    # being exactly the triangle hits. So this case fails if the typing stops.
    @{ name = 'mixedproc'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc.hlsl', '--mixed', '--contrib');
       desc = 'procedural shader on a mixed scene, triangles on their own record' },
    # The last shader-side gap: ONE Proceed loop that commits BOTH kinds. It
    # lowers to an any-hit AND an intersection shader from the same body, plus
    # two closest-hits, because a triangle hit reports committed status 1 and a
    # procedural one 2. Two REAL hit groups, one per record.
    @{ name = 'both'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_both.hlsl', '--mixed', '--contrib');
       desc = 'a query committing BOTH triangle and procedural hits' },
    # Resource arrays through a descriptor table, now that RunRayQuery honours
    # --table and these can run as compute shaders at all. --table binds the
    # real output at slot 2 and decoys at 0, 1 and 3, so a mishandled index
    # writes nowhere visible and the case reports 0 hits.
    @{ name = 'table'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_table.hlsl', '--table');
       desc = 'resource array at a CONSTANT index, through a descriptor table' },
    # The index is a cbuffer load, so the element is reached by a real
    # getelementptr INSTRUCTION rather than a folded constant expression.
    # Measured, with the index poisoned to a constant 0: 0 hits, not 14450.
    @{ name = 'dyn'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dyn.hlsl', '--table');
       desc = 'DYNAMIC descriptor indexing, the index computed at runtime' },
    # The same through NonUniformResourceIndex, which marks the getelementptr
    # with !dx.nonuniform. The value is wave-uniform so the RESULT is the same;
    # what this checks is that the metadata survives the whole path.
    @{ name = 'dynnu'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dynnu.hlsl', '--table');
       desc = 'dynamic index through NonUniformResourceIndex' },
    # The SAME shader, created through CreatePipelineState, the pipeline STREAM
    # form, instead of CreateComputePipelineState.
    #
    # This is not a variation on the lowering, it is a different D3D12 entry
    # point, and it is the one a real engine uses. Unreal creates every PSO
    # through the stream form, and until this case existed the shim's
    # substitution covered only the struct form, so every RayQuery shader in a
    # real game reached the driver unexamined. The driver rejected them, and
    # Unreal treats a failed compute PSO as fatal.
    #
    # The stream the harness builds puts the ROOT SIGNATURE FIRST, deliberately,
    # because that is what an engine does and it is exactly what the first
    # version of the walker could not get past.
    @{ name = 'stream'; pat = 'opaque'; extra = @('--stream');
       desc = 'the stream form of CreatePipelineState, which is what Unreal uses' },
    # GeometryIndex, the accessor this project called impossible for longest,
    # and the one a real Unreal 5.8 run refused 108 shaders on.
    #
    # --geom is one bottom-level structure holding FOUR geometries, a quad per
    # quadrant. Every other scene here has one geometry per structure, so the
    # right answer is 0 everywhere and a lowering that dropped the index would
    # pass. Here the candidate values GATE THE COMMIT: geometry + contribution
    # == 3 is skipped, so without --contrib the missing quadrant is geometry 3
    # and with it geometry 1. The gap MOVES, so neither accessor can be a
    # constant and both have to be right.
    @{ name = 'geom'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom');
       desc = 'GeometryIndex, baked into the hit shader copy its record points at' },
    # RayFlags (195), read BOTH inside the Proceed loop and outside it, which
    # take different routes: dx.op.rayFlags in the generated any-hit, where it
    # is legal, and a folded constant in the raygen, where it is not. A
    # lowering using the constant in both places passes a test that reads it in
    # only one.
    #
    # The flags are a UNION of the template argument and the TraceRayInline
    # argument, 0x002 | 0x200 = 0x202, so dropping either half is visible. The
    # loop read gates the commit, so a wrong value there empties the image.
    @{ name = 'flags'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_flags.hlsl');
       desc = 'RayFlags, folded in the raygen and intrinsic in the any-hit' },
    # Values computed BEFORE the Proceed loop and read INSIDE it: a cbuffer
    # threshold and a value derived from the thread id. The ordinary shape of a
    # real alpha test, and what Unreal refused 59 shaders on.
    #
    # Neither is caller state: a cbuffer is bound by the GLOBAL root signature
    # and the ray index is the same ray, so the generated hit shader rebuilds
    # the chain rather than being refused. The two arrive differently, a
    # cbuffer load and a DispatchRaysIndex, so both are exercised.
    # The same shader with the TraceRayInline flags computed at RUNTIME.
    #
    # Unreal does this in 118 shaders. The lowering used to fold the flags into
    # the TraceRay call, so it could only accept a constant; dx.op.traceRay
    # takes RayFlags as an ordinary i32 operand, so it does not have to.
    # Expected answer identical to the static case, 0x202, which is the point:
    # same result, different route. Dropping the operand loses the runtime half
    # and RayFlags() reports 0x002.
    @{ name = 'dynflags'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_dynflags.hlsl');
       desc = 'ray flags computed at runtime, passed through rather than folded' },
    # A loop body with real CONTROL FLOW, so DXC emits a phi inside the loop,
    # and a [branch] hint, so it emits a distinct metadata node.
    #
    # Both were bugs. A phi writes its predecessors as [ %val, %bb12 ] with
    # no label keyword, so the operand scan counted the predecessor BLOCKS as
    # values and refused 118 of Unreal's shaders for reading them. And the
    # metadata scan did not match distinct, so that id stayed invisible and
    # the fresh-id counter handed it out again.
    @{ name = 'phi'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_phi.hlsl');
       desc = 'a phi in the loop body, and a distinct metadata node beside it' },
    # A phi whose predecessor is the ENTRY BLOCK, which DXC gives no label
    # because nothing can branch to it. Normalisation had nothing to rename, so
    # the phi referenced a block that was never defined and the assembler said
    # "use of undefined value '%bb0'".
    #
    # It survived the whole of Phase 5 because EVERY other case here opens with
    # `if (tid.x >= width) return;`, and that guard puts a block between the
    # entry and everything else. One shared habit across every test, hiding one
    # bug.
    @{ name = 'entryphi'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_entryphi.hlsl');
       desc = 'a phi whose predecessor is the entry block, which has no label' },
    @{ name = 'param'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_param.hlsl');
       desc = 'loop body reads a cbuffer threshold and a ray-index value from outside' },
    @{ name = 'geomcontrib'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib');
       desc = 'the same, with a nonzero contribution, so the record index is contribution + geometry' },
    # The same at Shader Model 6.6, which is what Unreal uses, and where the
    # record handle has to be ANNOTATED: a bare createHandleForLib on a local
    # root signature resource is what crashed the Pascal driver.
    @{ name = 'geomsm66'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom_sm66.hlsl', '--geom', '--contrib');
       desc = 'GeometryIndex and contribution at Shader Model 6.6, record handle annotated' },
    # The record constants are BAKED into a copy of the hit shaders per pair,
    # because a hit shader reading a local root signature crashes the Pascal
    # driver (phase5/cases/driver-crash/). `geom` only copies AnyHit and
    # ClosestHit; this copies all four, and needs a triangle AND a procedural
    # hit group per pair. Every commit is gated on the contribution the record
    # reports, so a record pointing at the wrong copy loses its whole instance:
    # measured, with every record forced onto copy 0, 7396 mismatches, which
    # is exactly the procedural hit count.
    @{ name = 'bothgeom'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_bothgeom.hlsl', '--mixed', '--contrib');
       desc = 'both kinds, each commit gated on its baked contribution, four hit shaders copied per pair' },
    # SV_GroupID, SV_GroupThreadID and SV_GroupIndex, which a raygen does not
    # have; rebuilt from DispatchRaysIndex and numthreads. The pixel comes only
    # from the group values and SV_GroupIndex gates the commit in the any-hit.
    # Measured: swapping the axes' group sizes gives 5999 mismatches, and a
    # wrong row stride in the flattening gives 5398. The first version of the
    # gate could not see the row stride at all and passed with it wrong.
    @{ name = 'group'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_group.hlsl');
       desc = 'SV_GroupID, SV_GroupThreadID and SV_GroupIndex, numthreads(16,8,1)' },
    # ExecuteIndirect with a DISPATCH signature, which is how Unreal issues
    # most of its Lumen and MegaLights inline passes. Until 0.39.0 the shim
    # forwarded it and the GPU ran the do-nothing carrier, silently. The
    # arguments are GPU-written, in a COMBINED read state, at byte 36 among
    # decoys of 3 groups, so an ignored dispatch draws nothing and a wrong
    # offset draws a corner.
    @{ name = 'indirect'; pat = 'alpha'; extra = @('--indirect');
       desc = 'indirect compute dispatch, group counts read back from the GPU' },
    @{ name = 'indirectup'; pat = 'opaque'; extra = @('--indirectup');
       desc = 'indirect compute dispatch from an upload buffer, read at record time' },
    # The record pairs are only known at dispatch, so this one REBAKES inside
    # the queue hook, at submit time, on the thread that submits.
    @{ name = 'indirectgeom'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--indirect');
       desc = 'indirect dispatch of a shader whose hit shaders are baked per record pair' },
    # The top-level structure is rebuilt IN PLACE with new contributions after
    # a first dispatch, as an engine does when a level loads. 0.39.0 read each
    # address once and kept a one-record table: 9248 of 18496 hits, and in
    # Escher's open world a GPU hang. Measured separately: with the re-read
    # poisoned, the table padding alone still matches, since this shader bakes
    # no record data and pads with its own record.
    @{ name = 'rebuild'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_acc.hlsl', '--multi', '--contrib', '--rebuild');
       desc = 'top-level structure rebuilt in place with new contributions between dispatches' },
    # A new record layout after the real dispatch, twelve times, in the SAME
    # list before it is submitted, so the real dispatch's table is evicted from
    # the shim's cache while nothing has run. 0.40.1 kept every evicted table
    # until the pipeline died, about 3 GB in Escher's open world; 0.40.2 reuses
    # and frees them, and must never do so while a list that reads one can
    # still run. The gate below turns that check off and must diverge.
    @{ name = 'churn'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--churn', '12');
       desc = 'twelve more record layouts recorded after the real dispatch, before submitting' },
    # The same, submitted and waited for after every layout, so evicted tables
    # become idle and the reuse path actually runs.
    @{ name = 'churnflush'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--churn', '20', '--churnflush');
       desc = 'twenty more record layouts, each submitted, so shader table buffers are reused' },
    # The scene moves to a new top-level structure with a different layout and
    # the old one is never built again, as Unreal does when its structure
    # outgrows its buffer. 0.40.2 kept the old one live for 64 builds, the two
    # disagreed about records, and the dispatch was refused: 9248 hit/miss
    # mismatches here, two bursts of refusals per Escher session.
    @{ name = 'move'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--move');
       desc = 'top-level structure moved to a new address with a different layout' },
    # The instances in GPU memory, as Unreal writes them, and the scene rebuilt
    # in place with a different layout. The shim reads GPU-written instances
    # a submission late, so at the dispatch it knows only the OLDER build:
    # 0.51.0 drew from that build's table, 9248 hit/miss and 4624 value
    # mismatches, nothing logged. The dispatch now waits for submit and takes
    # the table from exactly the build it traces.
    @{ name = 'stalegpu'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--rebuild', '--gpuinst');
       desc = 'GPU-written instances, scene rebuilt in place with a new layout' },
    # The same, twelve layouts in one list after the real dispatch: each
    # deferred dispatch needs ITS build's instances, not the latest.
    @{ name = 'churngpu'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--churn', '12', '--gpuinst');
       desc = 'GPU-written instances, twelve layouts in one list' },
    @{ name = 'indirectgpuinst'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--rebuild', '--indirect', '--gpuinst');
       desc = 'GPU-written instances, rebuilt in place, indirect dispatch' },
    # The rebuild recorded in ANOTHER list, submitted in the same
    # ExecuteCommandLists call just before the dispatch's: until 0.52.2 its
    # read was stamped only after the whole call, and the dispatch was refused.
    @{ name = 'sameecl'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--rebuild', '--sameecl', '--gpuinst');
       desc = 'rebuild in another list of the same submission, GPU-written instances' },
    @{ name = 'sameeclind'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--rebuild', '--sameecl', '--gpuinst', '--indirect');
       desc = 'the same, indirect dispatch' },
    # After the dispatch, the bottom-level structure is rebuilt at the SAME
    # address with one geometry instead of four, in a list submitted after
    # the dispatch's. The dispatch traces four. 0.52.2 parsed the instances
    # at submit against the latest structure RECORDED there: a 3-record table
    # where 6 are reached, 9248 hit/miss mismatches, drawn, nothing logged.
    # Unreal reuses addresses as it streams geometry, recording ahead.
    @{ name = 'blasreuse'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--blasreuse', '--gpuinst');
       desc = 'bottom-level address reused by a later-recorded build, GPU-written instances' },
    # Structures made by CopyRaytracingAccelerationStructure, which the shim
    # never sees built. Unreal COMPACTs its bottom-level structures; a CLONE is
    # the same structure too. 0.52.3 drew the cloned bottom-level case with 0
    # hits of 13872, nothing logged, and refused the cloned top-level one.
    @{ name = 'blasclone'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--blasclone');
       desc = 'instance on a CLONE of the bottom-level structure' },
    @{ name = 'blasclonegpu'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--blasclone', '--gpuinst');
       desc = 'the same, GPU-written instances' },
    @{ name = 'tlasclonegpu'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--tlasclone', '--gpuinst');
       desc = 'dispatch traces a CLONE of the top-level structure, its read still pending' },
    # A second LIVE top-level structure whose layout conflicts with the real
    # one. Judged over every live structure this is refused; the shim has to
    # resolve the scene the dispatch traces (0.49.0). And the same with the
    # scene taken from the descriptor heap, Unreal's bindless form, the index
    # in the root CBV and the decoy in the neighbouring slots and at t0.
    @{ name = 'decoy'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--decoy');
       desc = 'a second live structure with a conflicting layout, scene resolved through the root SRV' },
    @{ name = 'bindlessrq'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom_bindless_sm66.hlsl', '--geom', '--contrib', '--bindless');
       desc = 'the scene from the descriptor heap, index in the root CBV, conflicting decoy beside it' },
    # A Proceed loop that APPENDS a record per candidate, the MegaLights and
    # Lumen shape. The records land in traversal order, which is undefined, so
    # raytest sorts them into <out>.append and those must be identical too.
    @{ name = 'append'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_append_sm66.hlsl', '--multi', '--append');
       desc = 'a Proceed loop that appends a record per candidate through a UAV counter'; append = $true },
    # Values LOADED before the loop and used inside it, MegaLights' shape: the
    # thread's own output slot (a UAV, prefilled) and a read-only buffer. The
    # UAV value travels in the payload, the SRV is read again in the hit
    # shader. The gate below runs the two sides with different prefill seeds
    # and must diverge, so the pre-read value is shown to drive the image.
    @{ name = 'preload'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_preload_sm66.hlsl', '--prefill', '1');
       desc = 'values loaded before the loop, one carried in the payload, one re-read' },
    # Two RayQuery objects one after the other, the shape of 33 Lumen and
    # Niagara shaders: two traces, one shared any-hit choosing the loop body by
    # a query id in the payload. The bodies commit opposite triangle halves;
    # measured on WARP, swapping them changes 11536 rays, so running the wrong
    # one for either trace cannot match.
    @{ name = 'twoq'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_twoq_sm66.hlsl', '--multi', '--prefill', '1');
       desc = 'two queries in sequence, one any-hit picking the loop body by query id' },
    # The shim's OWN record layout (0.61.0), for scenes the application's
    # records cannot serve, each refused and drawn as nothing until then. Two
    # instances of a four-geometry structure, the second's contribution one
    # past the first's, so record c + 1 is geometry 1 of one and geometry 0 of
    # the other: 6936 hits on WARP, 0 drawn on 0.60.0.
    @{ name = 'overlap'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--overlap');
       desc = 'two instances disagree about a record: the shim''s own layout' },
    @{ name = 'overlapgpu'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--overlap', '--gpuinst');
       desc = 'the same, GPU-written instances, drawn at submit' },
    @{ name = 'overlapind'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--overlap', '--indirect');
       desc = 'the same, indirect dispatch' },
    # Triangles and procedural primitives on ONE record, which a record
    # cannot serve for a shader committing procedural hits: in the shim's
    # layout each (instance, geometry) has a record of its own kind.
    @{ name = 'collapse'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc.hlsl', '--mixed');
       desc = 'both kinds on one record, procedural shader' },
    @{ name = 'collapseboth'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_both.hlsl', '--mixed');
       desc = 'both kinds on one record, a shader committing both' },
    # Two live scenes that disagree about a record, BOTH traced: the scene
    # picked per ray from the heap (a keyed slot), slot 3 or 4.
    @{ name = 'heapkey'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom_heapkey_sm66.hlsl', '--geom', '--contrib', '--bindless');
       desc = 'two conflicting scenes, picked per ray from the heap' },
    # DESERIALIZED structures, as Unreal loads offline ones: what they hold is
    # decoded by the driver for tools (0.61.0). 0.52.3 drew the first with 0
    # hits of 13872; 0.53.0 to 0.61.0 refused them by name.
    @{ name = 'deser'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--deserialize');
       desc = 'an instance on a deserialized bottom-level structure' },
    @{ name = 'desergpu'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--deserialize', '--gpuinst');
       desc = 'the same, GPU-written instances' },
    @{ name = 'deserind'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--deserialize', '--indirect');
       desc = 'the same, indirect dispatch' },
    @{ name = 'tlasdeser'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--tlasdeser');
       desc = 'the dispatch traces a deserialized top-level structure' },
    @{ name = 'tlasdesergpu'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--tlasdeser', '--gpuinst');
       desc = 'the same, GPU-written instances' },
    # Plan step 3 (0.65.0): a switch through the Proceed loop, which the CFG
    # model did not follow, and resource arrays at Shader Model 6.6, where a
    # constant index bound element 0 (0 hits of 14450) and a dynamic one was
    # refused.
    @{ name = 'switch'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_switch.hlsl', '--geom');
       desc = 'a switch inside the Proceed loop and after it' },
    @{ name = 'switchc'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_switch.hlsl', '--geom', '--contrib');
       desc = 'the same, contribution 2' },
    @{ name = 'table66'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_table_sm66.hlsl', '--table');
       desc = '6.6 resource array, constant index' },
    @{ name = 'dyn66'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dyn_sm66.hlsl', '--table');
       desc = '6.6 resource array, dynamic index' },
    @{ name = 'dynnu66'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dynnu_sm66.hlsl', '--table');
       desc = '6.6 resource array, NonUniformResourceIndex' },
    # Loop state (0.65.0): a count, the nearest t and a value chosen with it,
    # carried across Proceed iterations and out of the loop in the payload.
    @{ name = 'carryout'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_carryout.hlsl', '--geom');
       desc = 'state carried across candidates and out of the loop' },
    @{ name = 'carryoutm'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_carryout.hlsl', '--multi');
       desc = 'the same, two instances' },
    # Committed state read inside the Proceed loop (0.66.0): the any-hit keeps
    # it in the payload, the ray traced forced non-opaque and the original
    # opacity applied by the any-hit from each record's third word. Single
    # candidates per ray (--geom), so what the body sees is comparable; the
    # stacked scene compares only the final hit, the order-free result.
    @{ name = 'cmt'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_committed.hlsl', '--geom'); desc = 'committed state read in the loop' },
    @{ name = 'cmtop'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_committed.hlsl', '--geom', '--opaquemix'); desc = 'the same, two quadrants opaque' },
    @{ name = 'cmtopc'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_committed.hlsl', '--geom', '--opaquemix', '--contrib'); desc = 'the same, contribution 2' },
    @{ name = 'cmtif8'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_committed.hlsl', '--geom', '--opaquemix', '--instflags', '8'); desc = 'the instance forced non-opaque' },
    @{ name = 'cmtif4'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_committed.hlsl', '--geom', '--opaquemix', '--instflags', '4'); desc = 'the instance forced opaque' },
    @{ name = 'cmtstack'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_committed_stack.hlsl', '--geom', '--opaquemix', '--stack'); desc = 'two candidates per ray, the final hit' },
    @{ name = 'cmtcullop'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_committed_cullop.hlsl', '--geom', '--opaquemix'); desc = 'RAY_FLAG_CULL_OPAQUE' },
    @{ name = 'cmtcullnop'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_committed_cullnop.hlsl', '--geom', '--opaquemix'); desc = 'RAY_FLAG_CULL_NON_OPAQUE' },
    @{ name = 'cmtfnop'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_committed_forcenop.hlsl', '--geom', '--opaquemix'); desc = 'RAY_FLAG_FORCE_NON_OPAQUE' },
    @{ name = 'cmttwoq'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_committed_twoq.hlsl', '--geom', '--opaquemix'); desc = 'two queries, both reading committed state' },
    @{ name = 'proccmt'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_committed.hlsl', '--proc'); desc = 'procedural: CommittedRayT is RayTCurrent' },
    @{ name = 'proccmtmix'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_committed.hlsl', '--mixed', '--contrib'); desc = 'the same, a mixed scene' },
    # Writes in the loop body and Abort() made exact (0.67.0). One candidate
    # per ray (--geom) for the writes, so each store is comparable; the stacked
    # scenes compare only order-free results.
    @{ name = 'writes'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_writes.hlsl', '--geom'); desc = 'a store and an atomic in the loop body' },
    @{ name = 'writesop'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_writes.hlsl', '--geom', '--opaquemix'); desc = 'the same, two quadrants opaque' },
    @{ name = 'abortflag'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_abortflag.hlsl', '--geom', '--stack'); desc = 'Abort(), committed state never read: the search ends' },
    @{ name = 'abortcmt'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_abortcommit.hlsl', '--geom', '--opaquemix'); desc = 'commit then Abort(), and a bare Abort()' },
    @{ name = 'abortcmtc'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_abortcommit.hlsl', '--geom', '--opaquemix', '--contrib'); desc = 'the same, contribution 2' },
    @{ name = 'abortstack'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_abortstack.hlsl', '--geom', '--opaquemix', '--stack'); desc = 'nothing commits after Abort(), order-free' },
    @{ name = 'abortmix'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_abortstack.hlsl', '--geom', '--stackmix'); desc = 'the same, an opaque candidate behind a non-opaque one' },
    # Writes in a body that becomes an INTERSECTION shader (0.68.0): one box,
    # two stacked boxes (the atomic counts the body's runs per ray), a mixed
    # scene.
    @{ name = 'procwrites'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_writes.hlsl', '--proc'); desc = 'a store and an atomic in a procedural body' },
    @{ name = 'procwrites2'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_writes.hlsl', '--proc', '--stack'); desc = 'the same, two boxes per ray' },
    @{ name = 'procwritesmix'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_writes.hlsl', '--mixed', '--contrib'); desc = 'the same, a mixed scene' },
    # A procedural query treats triangles too (0.69.0): its body runs for a
    # non-opaque triangle candidate, and an opaque one is committed.
    @{ name = 'proctricand'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_tricand.hlsl', '--mixed', '--contrib'); desc = 'procedural query, body runs for triangle candidates' },
    @{ name = 'procopaquetri'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_proc_status.hlsl', '--mixed', '--contrib'); desc = 'procedural query, an opaque triangle committed' },
    @{ name = 'procstatus'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_status.hlsl', '--mixed', '--contrib'); desc = 'the same, the triangle non-opaque' },
    # A procedural candidate's opacity, computed (0.70.0): an opaque box, a
    # non-opaque one, and the opaque box in a mixed scene.
    @{ name = 'procopaque'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_proc_opacity.hlsl', '--proc'); desc = 'CandidateProceduralPrimitiveNonOpaque on an opaque box' },
    @{ name = 'procnonopaque'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_opacity.hlsl', '--proc'); desc = 'the same, a non-opaque box' },
    @{ name = 'procopaquemix'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_proc_opacity.hlsl', '--mixed', '--contrib'); desc = 'the same, an opaque box and triangle' },
    # Exact Abort() in a procedural query (0.71.0): the body runs once per ray
    # whatever the order, and the committed state survives the abort.
    @{ name = 'procwriteabort'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_writeabort.hlsl', '--proc', '--stack'); desc = 'a write beside Abort() in a procedural body, two boxes' },
    @{ name = 'procabortmix'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_abortmix.hlsl', '--mixed', '--contrib'); desc = 'Abort() on either kind in a procedural query' },
    @{ name = 'procabortcmt'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_abortcmt.hlsl', '--mixed', '--contrib'); desc = 'commit then Abort(), committed state read' },
    @{ name = 'procabortcmtop'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_proc_abortcmt.hlsl', '--mixed', '--contrib'); desc = 'the same, opaque geometry' },
    @{ name = 'procabortcmt1'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_abortcmt.hlsl', '--proc'); desc = 'the same, one box' },
    @{ name = 'procabortorder'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_abort.hlsl', '--proc', '--stack'); desc = 'Abort() on the first candidate: never the near box' },
    # And a triangle query's body runs for procedural candidates (0.69.0).
    @{ name = 'triproccand'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_tri_proccand.hlsl', '--mixed', '--contrib'); desc = 'triangle query, body runs for procedural candidates' },
    # A 128 byte payload removes the 1070's device when dispatched; the
    # lowering pads it to 132 (0.67.0).
    @{ name = 'carry128'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_carry128.hlsl', '--geom', '--opaquemix'); desc = 'a payload that would be 128 bytes' },
    @{ name = 'deserboth'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--tlasdeser', '--deserialize');
       desc = 'a deserialized top-level structure over a deserialized bottom-level one' },
    # A break or return out of the loop body, and loops with several exits
    # (0.72.0, plan step 3 e). Order-free: on --stack both layers have the
    # same barycentrics, and a box test commits only the box it computes.
    @{ name = 'break'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_break.hlsl', '--geom'); desc = 'a break, with and without a commit' },
    @{ name = 'breakstack'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_break.hlsl', '--geom', '--stack'); desc = 'the same, two candidates: a break ends the search' },
    @{ name = 'return'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_return.hlsl', '--geom'); desc = 'a return out of the loop body' },
    @{ name = 'returnstack'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_return.hlsl', '--geom', '--stack'); desc = 'the same, two candidates' },
    @{ name = 'twoexits'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_twoexits.hlsl', '--geom'); desc = 'a loop left top-tested, two exits with code of their own' },
    @{ name = 'procbreak'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_break.hlsl', '--proc'); desc = 'a break and a return out of a procedural body' },
    @{ name = 'procbreakstack'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_break.hlsl', '--proc', '--stack'); desc = 'the same, two boxes' },
    @{ name = 'procbreakmix'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proc_break.hlsl', '--mixed', '--contrib'); desc = 'the same, a triangle beside the box' },
    # One query traced more than once (0.73.0, plan step 3 f): each search
    # its own TraceRay; a branch choosing the ray, merged by phis.
    @{ name = 'retrace'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_retrace.hlsl', '--geom'); desc = 'one query traced twice' },
    @{ name = 'retracemulti'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_retrace.hlsl', '--multi'); desc = 'the same, two instances' },
    @{ name = 'retracebranch'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_retracebranch.hlsl', '--geom'); desc = 'one query traced on either arm of a branch' },
    @{ name = 'retracebranch1'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_retracebranch.hlsl'); desc = 'the same, one triangle' },
    @{ name = 'retraceloop'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_retraceloop.hlsl', '--geom'); desc = 'one TraceRayInline run in a loop' },
    @{ name = 'retraceloopm'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_retraceloop.hlsl', '--multi'); desc = 'the same, two instances' },
    # Proceed() without a loop (0.74.0, plan step 3 g): the k-th candidate
    # runs the k-th call's body, the last call ends the search; and a query
    # never asked to Proceed() is never searched (0.73.0 drew 14450 hits).
    @{ name = 'proceed1'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proceed1.hlsl', '--geom'); desc = 'Proceed() once, without a loop' },
    @{ name = 'proceed1s'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proceed1.hlsl', '--geom', '--stack'); desc = 'the same, two candidates: the body runs once' },
    @{ name = 'proceed2'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proceed2.hlsl', '--geom'); desc = 'Proceed() twice, one candidate' },
    @{ name = 'proceed2s'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proceed2.hlsl', '--geom', '--stack'); desc = 'the same, two candidates: a body each' },
    @{ name = 'proceedbare'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proceedbare.hlsl', '--geom', '--opaquemix'); desc = 'a bare Proceed(), opaque quadrants committed, the others not' },
    @{ name = 'proceedbares'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_proceedbare.hlsl', '--geom', '--opaquemix', '--stack'); desc = 'the same, two layers' },
    @{ name = 'noproceed'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_noproceed.hlsl'); desc = 'never asked to Proceed(), never searched' },
    # Abort() outside the loop (0.75.0, plan step 3 i): before the search it
    # searches nothing (traced with instance mask 0), after it changes nothing.
    @{ name = 'abortpre'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_abortpre.hlsl', '--geom'); desc = 'Abort() before the Proceed loop' },
    @{ name = 'abortpres'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_abortpre.hlsl', '--geom', '--stack'); desc = 'the same, two candidates' },
    @{ name = 'abortpost'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_abortpost.hlsl', '--geom'); desc = 'Abort() after the Proceed loop' },
    @{ name = 'abortopaque'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_abortopaque.hlsl'); desc = 'Abort() before the one Proceed() of an opaque query' },
    @{ name = 'abortchain'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_abortchain.hlsl', '--geom'); desc = 'Abort() before a Proceed() without a loop' },
    @{ name = 'abortchains'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_abortchain.hlsl', '--geom', '--stack'); desc = 'the same, two candidates' },
    # Carried values past 16 and of other types (0.76.0, plan step 3 j): the
    # GTX 1070 measured right to an 8192 byte payload.
    @{ name = 'carrymany'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_carrymany.hlsl', '--geom', '--stack'); desc = '77 carried values, a 400 byte payload' },
    @{ name = 'carrytypes'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_carrytypes.hlsl', '--geom'); desc = 'double, i64 and half carried' },
    @{ name = 'carrytypess'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_carrytypes.hlsl', '--geom', '--stack'); desc = 'the same, two candidates' },
    @{ name = 'carrytypesm'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_carrytypes.hlsl', '--multi'); desc = 'the same, two instances' },
    @{ name = 'toploopstate'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_toploopstate.hlsl', '--geom'); desc = 'a top-tested loop whose state leaves it' },
    @{ name = 'toploopstatem'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_toploopstate.hlsl', '--multi'); desc = 'the same, two instances' },
    # Several queries, one needing an intersection shader (0.77.0, plan step
    # 3 k): each query its own hit shaders and records, in the own layout.
    @{ name = 'twoqproc'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_twoqproc.hlsl', '--mixed'); desc = 'two procedural queries with different bodies' },
    @{ name = 'twoqprocc'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_twoqproc.hlsl', '--mixed', '--contrib'); desc = 'the same, the kinds on their own records' },
    @{ name = 'twoqprocp'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_twoqproc.hlsl', '--proc'); desc = 'the same, boxes only' },
    @{ name = 'twoqmix'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_twoqmix.hlsl', '--mixed'); desc = 'a triangle query and a procedural one' },
    @{ name = 'twoqmixc'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_twoqmix.hlsl', '--mixed', '--contrib'); desc = 'the same, the kinds on their own records' },
    # Tracked procedural queries in the own layout (0.77.0): until then its
    # state object had no AnyHitProc and failed to build (E_INVALIDARG).
    @{ name = 'ownprocabort'; pat = 'alpha'; envv = 'DXR_TIER11_RQOWN'; extra = @('--cs', 'phase5\cases\rayquery_proc_abortmix.hlsl', '--mixed', '--contrib'); desc = 'Abort() in a procedural query, the own layout forced' },
    @{ name = 'ownprocbreak'; pat = 'alpha'; envv = 'DXR_TIER11_RQOWN'; extra = @('--cs', 'phase5\cases\rayquery_proc_break.hlsl', '--proc', '--stack'); desc = 'a break out of a procedural body, the own layout forced' },
    # A resource array indexed at run time inside the loop (0.78.0, plan step
    # 3 l): --table puts the real output at slot 2, decoys at 0, 1 and 3.
    @{ name = 'dynloop'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dynloop.hlsl', '--table'); desc = 'a resource indexed at run time in the loop, the index rebuilt' },
    @{ name = 'dynloop_sm66'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dynloop_sm66.hlsl', '--table'); desc = 'a resource indexed at run time in the loop, the index rebuilt, at 6.6' },
    @{ name = 'dynloopc'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dynloopc.hlsl', '--table'); desc = 'the same, the index carried in the payload' },
    @{ name = 'dynloopc_sm66'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dynloopc_sm66.hlsl', '--table'); desc = 'the same, the index carried in the payload, at 6.6' },
    @{ name = 'dynloopnu'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dynloopnu.hlsl', '--table'); desc = 'the same through NonUniformResourceIndex' },
    @{ name = 'dynloopnu_sm66'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dynloopnu_sm66.hlsl', '--table'); desc = 'the same through NonUniformResourceIndex, at 6.6' },
    @{ name = 'dynlooph'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dynlooph.hlsl', '--table'); desc = 'the handle made before the loop, rebuilt from its carried index' },
    @{ name = 'dynlooph_sm66'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_dynlooph_sm66.hlsl', '--table'); desc = 'the handle made before the loop, rebuilt from its carried index, at 6.6' },
    # A query inside another's loop (0.79.0, plan step 3 l): the outer query
    # stepped, its loop kept in the raygen.
    @{ name = 'nested'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_nested.hlsl', '--geom', '--stack'); desc = 'a query inside another query''s loop' },
    @{ name = 'nestedop'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\rayquery_nestedop.hlsl', '--geom', '--opaquemix', '--stack'); desc = 'the same, opaque geometry committed by traversal' },
    @{ name = 'nestedloop'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_nestedloop.hlsl', '--geom', '--stack'); desc = 'an inner query with a loop of its own' },
    @{ name = 'nestedfront'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_nestedfront.hlsl', '--geom', '--stack'); desc = 'the front layer committed' },
    @{ name = 'nestedmix'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_nestedfront.hlsl', '--mixed', '--contrib'); desc = 'the same on a mixed scene' },
    @{ name = 'nestedstep'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\probe_nested_step.hlsl', '--geom', '--stack'); desc = 'the stepped form written by hand' },
    @{ name = 'retraceinloop'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_retraceinloop.hlsl', '--geom', '--stack'); desc = 'a query traced again inside its own loop, stepped' },
    @{ name = 'looped'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\rayquery_looped.hlsl'); desc = 'a query proceeded once per iteration of an ordinary loop' },
    # Beside groupshared memory, barriers and wave ops (0.84.0, plan step 5):
    # split at the query, A and B compute shaders around the lowered query,
    # values and groupshared arrays through the shim's scratch buffer. The
    # gates below poison the split and must diverge.
    @{ name = 'split'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\split\gs_orig.hlsl'); desc = 'groupshared, two barriers and a wave op around an opaque query' },
    @{ name = 'splitsm66'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\split\gs_orig_sm66.hlsl'); desc = 'the same at 6.6' },
    @{ name = 'splitsave'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_save.hlsl'); desc = 'groupshared saved across an alpha-tested query, an early return before it' },
    @{ name = 'splitsavesm66'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_save_sm66.hlsl'); desc = 'the same at 6.6' },
    @{ name = 'splitstale'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_save.hlsl', '--rebuild', '--gpuinst'); desc = 'the query deferred to submit, B in the segment after it' },
    @{ name = 'splitmixed'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_save.hlsl', '--mixed', '--contrib'); desc = 'the same on a mixed scene' },
    @{ name = 'splitgeom'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_save_sm66.hlsl', '--geom', '--contrib'); desc = 'the same on four geometries' },
    # Indirect (0.85.0, step 5 b): A, Q and B issued at submit, the group
    # counts read back.
    @{ name = 'splitindirect'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_save.hlsl', '--indirect'); desc = 'an indirect dispatch of a split pipeline' },
    @{ name = 'splitindirectgpu'; pat = 'opaque'; extra = @('--cs', 'phase5\cases\split\gs_orig_sm66.hlsl', '--indirect', '--gpuinst', '--rebuild'); desc = 'the same, its scene GPU-written and rebuilt' },
    @{ name = 'splitindirectup'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_save_sm66.hlsl', '--indirectup'); desc = 'the same, the arguments in an upload heap' },
    # A path around the query that joins it after (0.85.0): `if (c) { query }`.
    @{ name = 'splitaround'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_around.hlsl'); desc = 'the query under a divergent if, groupshared and barriers on both sides' },
    @{ name = 'splitaroundsm66'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_around_sm66.hlsl', '--mixed', '--contrib'); desc = 'the same at 6.6 on a mixed scene' },
    @{ name = 'splitaroundind'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_around.hlsl', '--indirect'); desc = 'the same, dispatched indirectly' },
    # Other shapes crossing (0.86.0): groupshared double and uint64_t arrays,
    # local arrays carried into Q and B (Q writes one back).
    @{ name = 'splitshapes'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_shapes.hlsl'); desc = 'groupshared double and uint64_t, local float and uint64_t arrays' },
    @{ name = 'splitshapessm66'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_shapes_sm66.hlsl', '--geom', '--contrib'); desc = 'the same at 6.6 on four geometries' },
    @{ name = 'splitshapesind'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_shapes.hlsl', '--indirect'); desc = 'the same, dispatched indirectly' },
    # A path around the query rejoining past P (0.87.0): the else of an if
    # holding the query.
    @{ name = 'splitpast'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_past.hlsl'); desc = 'an else-branch joining after the query rejoins, and a path around to P' },
    @{ name = 'splitpastsm66'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_past_sm66.hlsl', '--mixed', '--contrib'); desc = 'the same at 6.6 on a mixed scene' },
    @{ name = 'splitpastind'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_past.hlsl', '--indirect'); desc = 'the same, dispatched indirectly' },
    # The query inside a loop (0.88.0): rounds of A, Q, B at submit until no
    # thread goes round; groups leave the loop in different rounds.
    @{ name = 'splitloop'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_loop.hlsl'); desc = 'the query in a loop, 1 to 3 iterations a group, groupshared exchanged between them' },
    @{ name = 'splitloopsm66'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_loop_sm66.hlsl', '--mixed', '--contrib'); desc = 'the same at 6.6 on a mixed scene' },
    @{ name = 'splitloopind'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_loop.hlsl', '--indirect'); desc = 'the same, dispatched indirectly' },
    @{ name = 'splitloopstale'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_loop.hlsl', '--rebuild', '--gpuinst'); desc = 'the same, its scene GPU-written and rebuilt' },
    # A barrier and a wave op between the query's ops, outside its body
    # (0.89.0): the trace moved down, the committed reads up.
    @{ name = 'splitmid'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_mid.hlsl'); desc = 'a barrier between the trace and Proceed(), a wave op before a committed read' },
    @{ name = 'splitmidsm66'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_mid_sm66.hlsl', '--mixed', '--contrib'); desc = 'the same at 6.6 on a mixed scene' },
    @{ name = 'splitmidind'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_mid.hlsl', '--indirect'); desc = 'the same, dispatched indirectly' },
    # A wave op and groupshared memory inside the Proceed body (0.90.0): the
    # loop de-rotated and stepped, its body in compute, a candidate a round.
    @{ name = 'splitbody'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_body.hlsl'); desc = 'a wave op and a groupshared read in the Proceed body' },
    @{ name = 'splitbodystack'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_body_sm66.hlsl', '--geom', '--stack'); desc = 'the same at 6.6, two layers a ray' },
    @{ name = 'splitbodymixed'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_body_sm66.hlsl', '--mixed', '--contrib'); desc = 'the same on a mixed scene' },
    @{ name = 'splitbodyind'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_body.hlsl', '--indirect'); desc = 'the same, dispatched indirectly' },
    @{ name = 'splitbodystale'; pat = 'alpha'; extra = @('--cs', 'phase5\cases\split\gs_body.hlsl', '--rebuild', '--gpuinst'); desc = 'the same, its scene GPU-written and rebuilt' }
)

$failed = 0
if (Use-Section 'compute') {
# Sections are not indented, to keep the history readable: each "if"
# opened for -Only or -Match closes at a comment naming it.
$env:DXR_TIER11 = '1'
$cases = Select-Cases $cases { param($c) (@($c.name) + $c.extra) -join ' ' }
foreach ($c in $cases) {
    $n = $c.name
    Write-Host ''
    Write-Host "=== $n : $($c.desc) ==="
    $a = "dp_${n}_a.bin"; $b = "dp_${n}_b.bin"

    # WARP runs RayQuery natively; the 1070 runs it only because of the shim.
    & .\raytest.exe warp rayquery $c.pat $a @($c.extra) | Out-Null
    # A case may set one variable for the hardware run (0.77.0).
    if ($c.envv) { Set-Item "env:$($c.envv)" '1' }
    & .\raytest.exe hw   rayquery $c.pat $b @($c.extra) | Out-Null
    $hwExit = $LASTEXITCODE
    if ($c.envv) { Remove-Item "env:$($c.envv)" }
    if ($hwExit -ne 0) {
        Write-Host '  the hardware run FAILED; the dispatch path did not take over'
        $failed++
        Remove-Item $a, $b -ErrorAction SilentlyContinue
        continue
    }
    $diff = & .\raytest.exe diff $a $b 2>&1
    $diff | Where-Object { $_ -match 'rays|mismatches|max|RESULT' } |
        ForEach-Object { "  $($_.Trim())" }
    $appendOk = $true
    if ($c.append) {
        $appendOk = (Test-Path "$a.append") -and (Test-Path "$b.append") -and
            ((Get-FileHash "$a.append").Hash -eq (Get-FileHash "$b.append").Hash)
        $recs = if (Test-Path "$a.append") { [BitConverter]::ToUInt32([IO.File]::ReadAllBytes("$a.append"), 0) } else { 0 }
        Write-Host "  appended records   : $recs, sorted sets $(if ($appendOk) { 'identical' } else { 'DIFFER' })"
        Remove-Item "$a.append", "$b.append" -ErrorAction SilentlyContinue
    }
    if (($diff -match 'RESULT: MATCH') -and $appendOk) { Write-Host "  $n : PASS" }
    else { Write-Host "  $n : FAIL"; $failed++ }
    Remove-Item $a, $b -ErrorAction SilentlyContinue
}
$env:DXR_TIER11 = ''
# The checks below are each tied to no one case: skipped under -Match.
if (-not $Match) {

# Tier 1.1 is ON by default now: a proxy DLL only sits beside an executable
# because somebody put it there, and that is the opt-in. What has to be proven
# instead is that the OFF switch still works, because it is the only way back
# short of deleting the file, and because it is what a bug report will be asked
# to try first.
#
# A non-zero exit is the EXPECTED outcome in the off cases, so stop 'Stop'
# aborting.
$ErrorActionPreference = 'Continue'

Write-Host ''
Write-Host '=== a shader table still in flight is never reused ==='
# DXR_TIER11_NOHOLD=1 makes the shim treat every evicted table as idle. The
# churn case must then DIVERGE: if it still matched, it could not see a table
# reused too early and its pass above would mean nothing.
$env:DXR_TIER11 = '1'
$x = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--churn', '12')
& .\raytest.exe warp rayquery alpha dp_hold_a.bin @x | Out-Null
$env:DXR_TIER11_NOHOLD = '1'
& .\raytest.exe hw rayquery alpha dp_hold_b.bin @x | Out-Null
$env:DXR_TIER11_NOHOLD = $null
$env:DXR_TIER11 = ''
$diff = & .\raytest.exe diff dp_hold_a.bin dp_hold_b.bin 2>&1
Remove-Item dp_hold_a.bin, dp_hold_b.bin -ErrorAction SilentlyContinue
if ($diff -match 'RESULT: DIVERGE') {
    Write-Host '  diverges with the check off, so the churn case can see it'
} else {
    Write-Host '  NOT SENSITIVE: churn matched with in-flight tables reused'
    $failed++
}

Write-Host ''
Write-Host '=== the value read before the loop drives the image ==='
# The preload case with prefill seed 1 on WARP and seed 2 on the 1070 must
# DIVERGE: if the image did not depend on the pre-read, a lowering that
# carried or re-read the wrong value would pass the case above.
$env:DXR_TIER11 = '1'
$x = @('--cs', 'phase5\cases\rayquery_preload_sm66.hlsl', '--prefill')
& .\raytest.exe warp rayquery alpha dp_pre_a.bin @x 1 | Out-Null
& .\raytest.exe hw rayquery alpha dp_pre_b.bin @x 2 | Out-Null
$env:DXR_TIER11 = ''
$diff = & .\raytest.exe diff dp_pre_a.bin dp_pre_b.bin 2>&1
Remove-Item dp_pre_a.bin, dp_pre_b.bin -ErrorAction SilentlyContinue
if ($diff -match 'RESULT: DIVERGE') {
    Write-Host '  diverges with different prefills, so the preload case can see it'
} else {
    Write-Host '  NOT SENSITIVE: preload matched with different prefilled values'
    $failed++
}

Write-Host ''
Write-Host '=== an EMPTY scene draws all misses ==='
# A top-level structure with no instances, as Unreal's is on the first frame
# of a level. WARP crashes tracing one (divide by zero, RayQuery and TraceRay
# alike), so the oracle is the definition: every ray misses. The output is
# prefilled, so a dispatch that is not drawn leaves the pattern's hits
# behind; until 0.52.2 it was refused and left 49154.
foreach ($m in @(@('--gpuinst'), @())) {
    $out = & .\raytest.exe hw rayquery alpha dp_empty.bin --cs phase5\cases\rayquery_geom.hlsl --geom --contrib --empty --prefill 7 @m 2>&1
    Remove-Item dp_empty.bin -ErrorAction SilentlyContinue
    $what = if ($m.Count) { 'GPU-written instances' } else { 'CPU-visible instances' }
    if ($out -match '65536 rays, 0 hits') {
        Write-Host "  $what : drawn, every ray missed"
    } else {
        Write-Host "  $what : NOT DRAWN or wrong: $(($out | Select-String 'rays,').Line)"
        $failed++
    }
}

Write-Host ''
Write-Host '=== an instance with a NULL structure is inactive ==='
# Unreal writes every culled instance with AccelerationStructure 0, which the
# spec calls legal but inactive, discarded at build. 0.53.0 refused the scene
# for it (30 dispatches in Escher). WARP access-violates on one, so the oracle
# is the definition: the scene WITHOUT that instance, drawn on WARP.
$prevTier = $env:DXR_TIER11
$env:DXR_TIER11 = '1'
$g = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib')
& .\raytest.exe warp rayquery alpha dp_null_a.bin @g | Out-Null
foreach ($m in @(@('--gpuinst'), @())) {
    & .\raytest.exe hw rayquery alpha dp_null_b.bin @g --nullinst @m | Out-Null
    $diff = & .\raytest.exe diff dp_null_a.bin dp_null_b.bin 2>&1
    $what = if ($m.Count) { 'GPU-written instances' } else { 'CPU-visible instances' }
    if ($diff -match 'RESULT: MATCH') {
        Write-Host "  $what : MATCH, the inactive instance changed nothing"
    } else {
        Write-Host "  $what : DIVERGE or not drawn"
        $failed++
    }
    Remove-Item dp_null_b.bin -ErrorAction SilentlyContinue
}
Remove-Item dp_null_a.bin -ErrorAction SilentlyContinue
$env:DXR_TIER11 = $prevTier

Write-Host ''
Write-Host '=== tier 1.1 is on by default ==='
$env:DXR_TIER11 = ''
$out = & .\raytest.exe hw rayquery opaque dp_gate.bin 2>&1
Remove-Item dp_gate.bin -ErrorAction SilentlyContinue
if ($out -match 'needs Tier 1\.1') {
    Write-Host '  DEFAULT BROKEN: RayQuery was refused with no configuration at all'
    $failed++
} else {
    Write-Host '  accepted with no configuration at all, as it must'
}

Write-Host ''
Write-Host '=== DXR_TIER11=0 turns it off ==='
$env:DXR_TIER11 = '0'
$out = & .\raytest.exe hw rayquery opaque dp_gate.bin 2>&1
$env:DXR_TIER11 = ''
Remove-Item dp_gate.bin -ErrorAction SilentlyContinue
if ($out -match 'needs Tier 1\.1') {
    Write-Host '  refused with DXR_TIER11=0, as it must'
} else {
    Write-Host '  OFF SWITCH BROKEN: RayQuery was accepted with DXR_TIER11=0'
    $failed++
}

# And through the file, which is the path a user without a terminal takes. The
# env var is cleared above, so this proves the file alone is enough.
Write-Host ''
Write-Host '=== dxr-tier-11.ini turns it off too ==='
'tier11 = 0' | Set-Content dxr-tier-11.ini -Encoding ascii
$out = & .\raytest.exe hw rayquery opaque dp_gate.bin 2>&1
Remove-Item dxr-tier-11.ini, dp_gate.bin -ErrorAction SilentlyContinue
if ($out -match 'needs Tier 1\.1') {
    Write-Host '  refused with tier11 = 0 in dxr-tier-11.ini, as it must'
} else {
    Write-Host '  INI IGNORED: RayQuery was accepted with tier11 = 0 in dxr-tier-11.ini'
    $failed++
}

$ErrorActionPreference = 'Stop'

# The shim's own record layout (0.61.0) carries the cases above that the
# application's records cannot serve, which were refused until then. Each of
# its three parts is shown to carry the result: a poison that touches only the
# own layout must turn a MATCH into a DIVERGE.
#   DXR_TIER11_RQOWN_POISON=1  every record's pair from the first instance
#   DXR_TIER11_RQOWN_POISON=2  every record the shader's own hit group, whatever its kind
#   DXR_TIER11_KEY_POISON=1    every key to the first scene
Write-Host ''
Write-Host '=== the shim''s own record layout carries the result ==='
$env:DXR_TIER11 = '1'
$own = @(
    @{ what = 'record pairs (overlap)'; var = 'DXR_TIER11_RQOWN_POISON'; val = '1';
       x = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib', '--overlap') },
    @{ what = 'record kinds (collapse)'; var = 'DXR_TIER11_RQOWN_POISON'; val = '2';
       x = @('--cs', 'phase5\cases\rayquery_proc.hlsl', '--mixed') },
    @{ what = 'scene keys (heapkey)'; var = 'DXR_TIER11_KEY_POISON'; val = '1';
       x = @('--cs', 'phase5\cases\rayquery_geom_heapkey_sm66.hlsl', '--geom', '--contrib', '--bindless') }
)
foreach ($o in $own) {
    $x = $o.x
    & .\raytest.exe warp rayquery alpha dp_own_a.bin @x | Out-Null
    Set-Item "env:$($o.var)" $o.val
    & .\raytest.exe hw rayquery alpha dp_own_b.bin @x | Out-Null
    Remove-Item "env:$($o.var)"
    $diff = & .\raytest.exe diff dp_own_a.bin dp_own_b.bin 2>&1
    Remove-Item dp_own_a.bin, dp_own_b.bin -ErrorAction SilentlyContinue
    if ($diff -match 'RESULT: DIVERGE') {
        Write-Host "  $($o.what): diverges poisoned, so the case can see it"
    } else {
        Write-Host "  NOT SENSITIVE: $($o.what) matched poisoned"
        $failed++
    }
}
$env:DXR_TIER11 = ''

Write-Host ''
Write-Host '=== the split at a query carries the result (0.84.0) ==='
# DXR_TIER11_SPLITPOISON=1 tells part B one group fewer a row, so it reads
# other threads' values; =2 skips part A. Each must DIVERGE, direct and
# indirect (issued at submit).
$env:DXR_TIER11 = '1'
foreach ($p in @('1', '2')) {
    foreach ($s in @(@{ pat = 'opaque'; f = 'gs_orig'; ind = $false }, @{ pat = 'alpha'; f = 'gs_save_sm66'; ind = $false },
                     @{ pat = 'alpha'; f = 'gs_save'; ind = $true })) {
        $x = @('--cs', "phase5\cases\split\$($s.f).hlsl")
        if ($s.ind) { $x += '--indirect' }
        & .\raytest.exe warp rayquery $s.pat dp_sp_a.bin @x | Out-Null
        $env:DXR_TIER11_SPLITPOISON = $p
        & .\raytest.exe hw rayquery $s.pat dp_sp_b.bin @x | Out-Null
        Remove-Item env:DXR_TIER11_SPLITPOISON
        $diff = & .\raytest.exe diff dp_sp_a.bin dp_sp_b.bin 2>&1
        Remove-Item dp_sp_a.bin, dp_sp_b.bin -ErrorAction SilentlyContinue
        $w = "$($s.f)$(if ($s.ind) { ' --indirect' })"
        if ($diff -match 'RESULT: DIVERGE') { Write-Host "  $w, DXR_TIER11_SPLITPOISON=${p}: diverges" }
        else { Write-Host "  POISON NOT SEEN: $w, DXR_TIER11_SPLITPOISON=$p"; $failed++ }
    }
}
# =3: a path around the query stores the alive flag 1, so Q runs for it.
# =4: Q does not copy out the local arrays it may write.
# =5: a path past P stores the alive flag 2, so B resumes it at P.
# =6: a split in a loop gets no round after the first.
foreach ($pf in @(@('3', 'gs_around'), @('3', 'gs_around_sm66'), @('4', 'gs_shapes'), @('4', 'gs_shapes_sm66'),
                  @('5', 'gs_past'), @('5', 'gs_past_sm66'), @('6', 'gs_loop'), @('6', 'gs_loop_sm66'),
                  @('1', 'gs_loop'), @('2', 'gs_loop_sm66'), @('1', 'gs_mid'), @('2', 'gs_mid_sm66'),
                  @('6', 'gs_body'), @('1', 'gs_body_sm66'))) {
    $p = $pf[0]; $f = $pf[1]
    $x = @('--cs', "phase5\cases\split\$f.hlsl")
    & .\raytest.exe warp rayquery alpha dp_sp_a.bin @x | Out-Null
    $env:DXR_TIER11_SPLITPOISON = $p
    & .\raytest.exe hw rayquery alpha dp_sp_b.bin @x | Out-Null
    Remove-Item env:DXR_TIER11_SPLITPOISON
    $diff = & .\raytest.exe diff dp_sp_a.bin dp_sp_b.bin 2>&1
    Remove-Item dp_sp_a.bin, dp_sp_b.bin -ErrorAction SilentlyContinue
    if ($diff -match 'RESULT: DIVERGE') { Write-Host "  $f, DXR_TIER11_SPLITPOISON=${p}: diverges" }
    else { Write-Host "  POISON NOT SEEN: $f, DXR_TIER11_SPLITPOISON=$p"; $failed++ }
}
$env:DXR_TIER11 = ''

# Past the local root signature size the GTX 1070 takes, the shim's own
# layouts carry their scene copies in ONE descriptor table, in a reserve at
# the end of the bound heap (0.63.0; until then refused by name).
# DXR_TIER11_LRS_TABLE=1 uses it everywhere: the own-layout cases above must
# still match; DXR_TIER11_RANGE_POISON=1 writes every descriptor of a range
# as its first, so heapkey (two scenes) must diverge. gitest --biglrs pads the
# application's raygen signature to 191 dwords of 192, so there the table is
# the only way, and gitest --twoconflict with the table everywhere, poisoned,
# must diverge too.
Write-Host ''
Write-Host '=== the scene copies in a descriptor table ==='
$env:DXR_TIER11 = '1'
$env:DXR_TIER11_LRS_TABLE = '1'
foreach ($o in $own) {
    $x = $o.x
    & .\raytest.exe warp rayquery alpha dp_tab_a.bin @x | Out-Null
    $env:DXR_TIER11_RQOWN = '1'
    & .\raytest.exe hw rayquery alpha dp_tab_b.bin @x | Out-Null
    $diff = & .\raytest.exe diff dp_tab_a.bin dp_tab_b.bin 2>&1
    $ok = $diff -match 'RESULT: MATCH'
    $sens = $true
    if ($o.var -eq 'DXR_TIER11_KEY_POISON') {
        $env:DXR_TIER11_RANGE_POISON = '1'
        & .\raytest.exe hw rayquery alpha dp_tab_b.bin @x | Out-Null
        Remove-Item env:DXR_TIER11_RANGE_POISON
        $sens = (& .\raytest.exe diff dp_tab_a.bin dp_tab_b.bin 2>&1) -match 'RESULT: DIVERGE'
    }
    Remove-Item env:DXR_TIER11_RQOWN
    Remove-Item dp_tab_a.bin, dp_tab_b.bin -ErrorAction SilentlyContinue
    if ($ok -and $sens) { Write-Host "  $($o.what): matches in the table form$(if ($o.var -eq 'DXR_TIER11_KEY_POISON') { ', diverges with the range poisoned' })" }
    else { Write-Host "  TABLE FORM FAILED: $($o.what) match=$ok sensitive=$sens"; $failed++ }
}
$gi = & .\gitest.exe --twoconflict 2>&1
$ok = $gi -match 'ALL MATCH'
$env:DXR_TIER11_RANGE_POISON = '1'
$gi = & .\gitest.exe --twoconflict 2>&1
Remove-Item env:DXR_TIER11_RANGE_POISON
if ($ok -and ($gi -match 'DIVERGE')) { Write-Host '  gitest --twoconflict: matches in the table form, diverges with the range poisoned' }
else { Write-Host "  TABLE FORM FAILED: gitest --twoconflict match=$ok"; $failed++ }
Remove-Item env:DXR_TIER11_LRS_TABLE
foreach ($l in @('--localscene', '--localscenetable')) {
    $gi = & .\gitest.exe $l --biglrs 2>&1
    if ($gi -match 'ALL MATCH') { Write-Host "  gitest $l --biglrs (191 dwords of the application's): all layouts match" }
    else { Write-Host "  gitest $l --biglrs: NOT ALL MATCH"; $failed++ }
}

# RayQuery in an APPLICATION's raygen (0.81.0, plan step 4 b): gitest's
# raygen runs an inline query beside its own TraceRay, through the shim's
# tables (the application's records, then the shim's block). Every layout,
# both shader models, the scene bound every way one scene can be, the
# argument and table placements. Poisons: 1 the miss index at the
# application's miss, 2 every record of the shim's block the first
# instance's contribution; both must DIVERGE. A scene picked per ray among
# several is refused by name and drawn nowhere, which the log must say.
Write-Host ''
Write-Host '=== RayQuery in an application raygen, closest-hit and miss (gitest --rgquery, --chquery) ==='
foreach ($a in @(@(), @('--sm66'), @('--table'), @('--bindless'), @('--bindlessrc'), @('--dynmiss'),
                 @('--indirect'), @('--indirectgpu'), @('--gpusbt'), @('--gpuinst'), @('--twoscenes'),
                 @('--sm66', '--dynmiss'), @('--sm66', '--indirectgpu'), @('--sm66', '--gpusbt'),
                 @('--gpuinst', '--samelist'), @('--sm66', '--gpuinst', '--samelist'))) {
    $gi = & .\gitest.exe --rgquery @a 2>&1
    if ($gi -match 'ALL MATCH') { Write-Host "  gitest --rgquery $($a -join ' '): all layouts match" }
    else { Write-Host "  gitest --rgquery $($a -join ' '): NOT ALL MATCH"; $failed++; $gi | Where-Object { "$_" -notmatch '^\w+\s+MATCH|^$' } | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" } }
}
foreach ($p in @('1', '2')) {
    $env:DXR_TIER11_RGQ_POISON = $p
    $gi = & .\gitest.exe --rgquery mult 2>&1
    Remove-Item env:DXR_TIER11_RGQ_POISON
    if ($gi -match 'DIVERGE') { Write-Host "  gitest --rgquery, DXR_TIER11_RGQ_POISON=${p}: diverges" }
    else { Write-Host "  POISON NOT SEEN: gitest --rgquery, DXR_TIER11_RGQ_POISON=$p"; $failed++ }
}
# RayQuery in an application's closest-hit and miss (0.82.0, plan step 4 c):
# gitest --chquery, the closest-hit querying from beside its hit, the lower
# half of the rays missing and the miss querying from the ray's origin; with
# --rgquery all three hosted in one pipeline. WARP removes its device on a
# heap-indexed scene traced from a closest-hit or miss, so the heap cases bind
# WARP's scene globally (--warpglobal).
foreach ($a in @(@(), @('--sm66'), @('--table'), @('--bindless', '--warpglobal'), @('--bindlessrc', '--warpglobal'),
                 @('--dynmiss'), @('--indirect'), @('--indirectgpu'), @('--gpusbt'), @('--gpuinst'),
                 @('--twoscenes'), @('--rgquery'), @('--rgquery', '--sm66'), @('--sm66', '--indirectgpu'),
                 @('--gpuinst', '--samelist'), @('--rgquery', '--gpuinst', '--samelist'))) {
    $gi = & .\gitest.exe --chquery @a 2>&1
    if ($gi -match 'ALL MATCH') { Write-Host "  gitest --chquery $($a -join ' '): all layouts match" }
    else { Write-Host "  gitest --chquery $($a -join ' '): NOT ALL MATCH"; $failed++; $gi | Where-Object { "$_" -notmatch '^\w+\s+MATCH|^$' } | Select-Object -Last 12 | ForEach-Object { Write-Host "    $_" } }
}
$env:DXR_TIER11_RGQ_POISON = '2'
$gi = & .\gitest.exe --chquery mult 2>&1
Remove-Item env:DXR_TIER11_RGQ_POISON
if ($gi -match 'DIVERGE') { Write-Host '  gitest --chquery, DXR_TIER11_RGQ_POISON=2: diverges' }
else { Write-Host '  POISON NOT SEEN: gitest --chquery, DXR_TIER11_RGQ_POISON=2'; $failed++ }
# A scene whose instances are written on the GPU, built in the list that
# traces it (--samelist): not read when the dispatch is recorded, so it is
# deferred to submit (0.112.0). Refused at record time, as before, it draws
# nothing: every layout diverges.
foreach ($q in @('--rgquery', '--chquery')) {
    $env:DXR_TIER11_RGQ_NODEFER = '1'
    $gi = & .\gitest.exe $q --gpuinst --samelist mult 2>&1
    Remove-Item env:DXR_TIER11_RGQ_NODEFER
    if ($gi -match 'DIVERGE') { Write-Host "  gitest $q --gpuinst --samelist, DXR_TIER11_RGQ_NODEFER=1: diverges" }
    else { Write-Host "  POISON NOT SEEN: gitest $q --gpuinst --samelist, DXR_TIER11_RGQ_NODEFER=1"; $failed++ }
}
# Collections, Unreal's way (0.83.0, plan step 4 d): every shader in a
# collection of its own, exports renamed (the hit collection exports
# ClosestHit as CH_a), linked into a pipeline or added by AddToStateObject
# (--grow). --rgsplit compiles the hit collection's library apart, with no
# RayQuery, so the shim builds it again with the configs the raygen's query
# needs. Poison 3 tells every shader the pipeline has one query slot.
foreach ($a in @(@('--rgquery', '--collections'), @('--chquery', '--collections'),
                 @('--chquery', '--rgquery', '--collections'), @('--rgquery', '--grow'), @('--chquery', '--grow'),
                 @('--chquery', '--rgquery', '--grow'), @('--rgquery', '--collections', '--sm66'),
                 @('--chquery', '--grow', '--sm66'), @('--rgquery', '--collections', '--rgsplit'),
                 @('--rgquery', '--grow', '--rgsplit'), @('--rgquery', '--collections', '--rgsplit', '--sm66'))) {
    $gi = & .\gitest.exe @a 2>&1
    if ($gi -match 'ALL MATCH') { Write-Host "  gitest $($a -join ' '): all layouts match" }
    else { Write-Host "  gitest $($a -join ' '): NOT ALL MATCH"; $failed++ }
}
foreach ($t in @(@('1', '--rgquery', '--collections'), @('2', '--chquery', '--collections'),
                 @('3', '--chquery', '--rgquery'), @('3', '--chquery', '--rgquery', '--collections'))) {
    $env:DXR_TIER11_RGQ_POISON = $t[0]
    $gi = & .\gitest.exe $t[1..($t.Count - 1)] mult 2>&1
    Remove-Item env:DXR_TIER11_RGQ_POISON
    if ($gi -match 'DIVERGE') { Write-Host "  gitest $($t[1..($t.Count - 1)] -join ' '), DXR_TIER11_RGQ_POISON=$($t[0]): diverges" }
    else { Write-Host "  POISON NOT SEEN: gitest $($t[1..($t.Count - 1)] -join ' '), DXR_TIER11_RGQ_POISON=$($t[0])"; $failed++ }
}
$rlog = Join-Path $PWD 'rgq_refuse.log'
Remove-Item $rlog -ErrorAction SilentlyContinue
$env:DXR_TIER11_LOG = $rlog
& .\gitest.exe --rgquery --scenearray mult 2>&1 | Out-Null
Remove-Item env:DXR_TIER11_LOG
$said = Get-Content $rlog -ErrorAction SilentlyContinue
if ($said -match 'NOT DRAWN: a query in an application.s DXR shader whose scene is picked per ray among several') {
    Write-Host '  refused by name: a scene picked per ray among several'
} else { Write-Host '  REFUSAL NOT LOGGED: --scenearray with --rgquery'; $failed++ }
Remove-Item $rlog -ErrorAction SilentlyContinue
$env:DXR_TIER11 = ''

# Spec Tier 1.1 item 7: the vertex formats Tier 1.1 adds for bottom-level
# builds (and the Tier 1.0 ones as controls), with the packed strides the
# spec allows. MEASURED native on the GTX 1070 (0.64.0): no emulation, every
# format bit-exact against WARP. Sensitivity: 8-bit positions against float
# ones must DIVERGE, so the case sees the format.
Write-Host ''
Write-Host '=== vertex formats (Tier 1.1 adds seven) ==='
$env:DXR_TIER11 = '1'
$vf = @(@(6,0),@(10,0),@(13,0),@(11,0),@(35,0),@(24,0),@(28,0),@(49,0),@(31,0),@(51,0),@(28,3),@(31,3),@(11,6))
$bad = @()
foreach ($c in $vf) {
    $x = @('--vformat', "$($c[0])"); if ($c[1]) { $x += @('--vstride', "$($c[1])") }
    & .\raytest.exe warp rayquery opaque dp_vf_a.bin @x | Out-Null
    & .\raytest.exe hw rayquery opaque dp_vf_b.bin @x | Out-Null
    if (-not ((& .\raytest.exe diff dp_vf_a.bin dp_vf_b.bin 2>&1) -match 'RESULT: MATCH')) { $bad += "$($c[0])/$($c[1])" }
}
& .\raytest.exe hw rayquery opaque dp_vf_b.bin --vformat 6 | Out-Null
& .\raytest.exe warp rayquery opaque dp_vf_a.bin --vformat 28 | Out-Null
$sens = (& .\raytest.exe diff dp_vf_a.bin dp_vf_b.bin 2>&1) -match 'RESULT: DIVERGE'
Remove-Item dp_vf_a.bin, dp_vf_b.bin -ErrorAction SilentlyContinue
if (-not $bad.Count -and $sens) { Write-Host "  $($vf.Count) format/stride cases match WARP; 8-bit against float diverges" }
else { Write-Host "  VERTEX FORMATS FAILED: $($bad -join ', ') sensitive=$sens"; $failed++ }
$env:DXR_TIER11 = ''

# Loop state (0.65.0): with DXR_TIER11_STATE_POISON=1 no iteration stores
# its state, so carryout must DIVERGE.
Write-Host ''
Write-Host '=== loop state carried in the payload ==='
$env:DXR_TIER11 = '1'
$x = @('--cs', 'phase5\cases\rayquery_carryout.hlsl', '--geom')
& .\raytest.exe warp rayquery alpha dp_st_a.bin @x | Out-Null
$env:DXR_TIER11_STATE_POISON = '1'
& .\raytest.exe hw rayquery alpha dp_st_b.bin @x | Out-Null
$env:DXR_TIER11_STATE_POISON = $null
if ((& .\raytest.exe diff dp_st_a.bin dp_st_b.bin 2>&1) -match 'RESULT: DIVERGE') { Write-Host '  carryout: diverges with the state poisoned' }
else { Write-Host '  NOT SENSITIVE: carryout matched with the state poisoned'; $failed++ }
foreach ($f in 'dp_st_a.bin', 'dp_st_b.bin') { if (Test-Path $f) { [IO.File]::Delete((Join-Path $PWD $f)) } }
$env:DXR_TIER11 = ''

# Committed state (0.66.0): with DXR_TIER11_OPACITY_POISON=1 every record
# says not opaque, so the opaque quadrants run the body: cmtop must DIVERGE.
Write-Host ''
Write-Host '=== committed state read inside the loop ==='
$env:DXR_TIER11 = '1'
$x = @('--cs', 'phase5\cases\rayquery_committed.hlsl', '--geom', '--opaquemix')
& .\raytest.exe warp rayquery alpha dp_op_a.bin @x | Out-Null
$env:DXR_TIER11_OPACITY_POISON = '1'
& .\raytest.exe hw rayquery alpha dp_op_b.bin @x | Out-Null
$env:DXR_TIER11_OPACITY_POISON = $null
if ((& .\raytest.exe diff dp_op_a.bin dp_op_b.bin 2>&1) -match 'RESULT: DIVERGE') { Write-Host '  cmtop: diverges with every record said not opaque' }
else { Write-Host '  NOT SENSITIVE: cmtop matched with the opacity poisoned'; $failed++ }
foreach ($f in 'dp_op_a.bin', 'dp_op_b.bin') { if (Test-Path $f) { [IO.File]::Delete((Join-Path $PWD $f)) } }
$env:DXR_TIER11 = ''

# Abort() (0.67.0): with DXR_TIER11_ABORT_POISON=1 an aborting query keeps
# its own flags, so traversal commits an opaque candidate met after the abort,
# as before 0.67.0. abortstack must DIVERGE, on --stackmix: with --stack
# --opaquemix no ray meets both kinds, and the poison matched (measured).
Write-Host ''
Write-Host '=== Abort() exactness ==='
$env:DXR_TIER11 = '1'
$x = @('--cs', 'phase5\cases\rayquery_abortstack.hlsl', '--geom', '--stackmix')
& .\raytest.exe warp rayquery alpha dp_ab_a.bin @x | Out-Null
$env:DXR_TIER11_ABORT_POISON = '1'
& .\raytest.exe hw rayquery alpha dp_ab_b.bin @x | Out-Null
$env:DXR_TIER11_ABORT_POISON = $null
if ((& .\raytest.exe diff dp_ab_a.bin dp_ab_b.bin 2>&1) -match 'RESULT: DIVERGE') { Write-Host '  abortstack: diverges with traversal committing after the abort' }
else { Write-Host '  NOT SENSITIVE: abortstack matched with the abort poisoned'; $failed++ }
foreach ($f in 'dp_ab_a.bin', 'dp_ab_b.bin') { if (Test-Path $f) { [IO.File]::Delete((Join-Path $PWD $f)) } }
$env:DXR_TIER11 = ''

# Writes in an intersection shader (0.68.0): with DXR_TIER11_WRITE_POISON=1
# the stores of a procedural body are dropped, and procwrites2 must DIVERGE.
# (DXR_TIER11_NODUP_POISON, the geometry flag left off, is NOT a gate: on the
# 1070 it changed nothing in these scenes, measured.)
Write-Host ''
Write-Host '=== writes in an intersection shader ==='
$env:DXR_TIER11 = '1'
$x = @('--cs', 'phase5\cases\rayquery_proc_writes.hlsl', '--proc', '--stack')
& .\raytest.exe warp rayquery alpha dp_pw_a.bin @x | Out-Null
$env:DXR_TIER11_WRITE_POISON = '1'
& .\raytest.exe hw rayquery alpha dp_pw_b.bin @x | Out-Null
$env:DXR_TIER11_WRITE_POISON = $null
if ((& .\raytest.exe diff dp_pw_a.bin dp_pw_b.bin 2>&1) -match 'RESULT: DIVERGE') { Write-Host '  procwrites2: diverges with the stores dropped' }
else { Write-Host '  NOT SENSITIVE: procwrites2 matched with the stores dropped'; $failed++ }
foreach ($f in 'dp_pw_a.bin', 'dp_pw_b.bin') { if (Test-Path $f) { [IO.File]::Delete((Join-Path $PWD $f)) } }
$env:DXR_TIER11 = ''

# Exact Abort() in a procedural body (0.71.0): with
# DXR_TIER11_PROCABORT_POISON=1 the intersection shader leaves its abort
# unreported, so traversal runs on and procwriteabort must DIVERGE.
Write-Host ''
Write-Host '=== Abort() in a procedural body ==='
$env:DXR_TIER11 = '1'
$x = @('--cs', 'phase5\cases\rayquery_proc_writeabort.hlsl', '--proc', '--stack')
& .\raytest.exe warp rayquery alpha dp_pa_a.bin @x | Out-Null
$env:DXR_TIER11_PROCABORT_POISON = '1'
& .\raytest.exe hw rayquery alpha dp_pa_b.bin @x | Out-Null
$env:DXR_TIER11_PROCABORT_POISON = $null
if ((& .\raytest.exe diff dp_pa_a.bin dp_pa_b.bin 2>&1) -match 'RESULT: DIVERGE') { Write-Host '  procwriteabort: diverges with the abort unreported' }
else { Write-Host '  NOT SENSITIVE: procwriteabort matched with the abort unreported'; $failed++ }
foreach ($f in 'dp_pa_a.bin', 'dp_pa_b.bin') { if (Test-Path $f) { [IO.File]::Delete((Join-Path $PWD $f)) } }
$env:DXR_TIER11 = ''

# A break or return out of the loop body (0.72.0): with
# DXR_TIER11_EXIT_POISON=1 an exit neither ends the search nor says which
# way it left, so breakstack (a second candidate runs the body), return and
# twoexits (the code after the loop that the original skipped) must DIVERGE;
# with the procedural abort poison, procbreakstack must too.
Write-Host ''
Write-Host '=== exits, retraces, chains, aborts outside the loop, carried values, records per query, run-time indices, nested queries ==='
$env:DXR_TIER11 = '1'
$xg = @(
    @{ n = 'breakstack'; v = 'DXR_TIER11_EXIT_POISON'; x = @('--cs', 'phase5\cases\rayquery_break.hlsl', '--geom', '--stack') },
    @{ n = 'return'; v = 'DXR_TIER11_EXIT_POISON'; x = @('--cs', 'phase5\cases\rayquery_return.hlsl', '--geom') },
    @{ n = 'twoexits'; v = 'DXR_TIER11_EXIT_POISON'; x = @('--cs', 'phase5\cases\rayquery_twoexits.hlsl', '--geom') },
    @{ n = 'procbreakstack'; v = 'DXR_TIER11_PROCABORT_POISON'; x = @('--cs', 'phase5\cases\rayquery_proc_break.hlsl', '--proc', '--stack') },
    # One query traced more than once (0.73.0): every search running the
    # first one's loop body, and a branch's ray always the first arm's.
    @{ n = 'retrace'; v = 'DXR_TIER11_RETRACE_POISON'; x = @('--cs', 'phase5\cases\rayquery_retrace.hlsl', '--geom') },
    @{ n = 'retracebranch'; v = 'DXR_TIER11_MERGE_POISON'; x = @('--cs', 'phase5\cases\rayquery_retracebranch.hlsl', '--geom') },
    # Proceed() without a loop (0.74.0): every candidate running the first
    # call's body, nothing ending the search.
    @{ n = 'proceed1s'; v = 'DXR_TIER11_CHAIN_POISON'; x = @('--cs', 'phase5\cases\rayquery_proceed1.hlsl', '--geom', '--stack') },
    @{ n = 'proceed2s'; v = 'DXR_TIER11_CHAIN_POISON'; x = @('--cs', 'phase5\cases\rayquery_proceed2.hlsl', '--geom', '--stack') },
    # Abort() before the search (0.75.0): the flag never read.
    @{ n = 'abortpre'; v = 'DXR_TIER11_PREABORT_POISON'; x = @('--cs', 'phase5\cases\rayquery_abortpre.hlsl', '--geom') },
    @{ n = 'abortopaque'; v = 'DXR_TIER11_PREABORT_POISON'; x = @('--cs', 'phase5\cases\rayquery_abortopaque.hlsl'); p = 'opaque' },
    # Carried values (0.76.0): the high word of an i64 or double dropped, and
    # no iteration storing its state.
    @{ n = 'carrytypes'; v = 'DXR_TIER11_CARRY_POISON'; x = @('--cs', 'phase5\cases\rayquery_carrytypes.hlsl', '--geom') },
    @{ n = 'carrymany'; v = 'DXR_TIER11_STATE_POISON'; x = @('--cs', 'phase5\cases\rayquery_carrymany.hlsl', '--geom', '--stack') },
    # Records per query (0.77.0): every query's boxes served by query 0's
    # intersection shader.
    @{ n = 'twoqproc'; v = 'DXR_TIER11_PERQUERY_POISON'; x = @('--cs', 'phase5\cases\rayquery_twoqproc.hlsl', '--mixed') },
    # A run-time index in the loop (0.78.0): every handle a hit shader
    # rebuilds from one takes element 0, a decoy.
    @{ n = 'dynloopc'; v = 'DXR_TIER11_DYNIDX_POISON'; p = 'opaque'; x = @('--cs', 'phase5\cases\rayquery_dynloopc.hlsl', '--table') },
    @{ n = 'dynlooph_sm66'; v = 'DXR_TIER11_DYNIDX_POISON'; p = 'opaque'; x = @('--cs', 'phase5\cases\rayquery_dynlooph_sm66.hlsl', '--table') },
    # A stepped query (0.79.0): an opaque hit a search found is not committed.
    # --opaquemix needs the alpha pattern: under opaque every geometry is.
    @{ n = 'nestedop'; v = 'DXR_TIER11_NEST_POISON'; x = @('--cs', 'phase5\cases\rayquery_nestedop.hlsl', '--geom', '--opaquemix', '--stack') }
)
foreach ($g in $xg) {
    $x = $g.x
    $pt = if ($g.p) { $g.p } else { 'alpha' }
    & .\raytest.exe warp rayquery $pt dp_xg_a.bin @x | Out-Null
    Set-Item "env:$($g.v)" '1'
    & .\raytest.exe hw rayquery $pt dp_xg_b.bin @x | Out-Null
    Remove-Item "env:$($g.v)"
    if ((& .\raytest.exe diff dp_xg_a.bin dp_xg_b.bin 2>&1) -match 'RESULT: DIVERGE') { Write-Host "  $($g.n): diverges with $($g.v)" }
    else { Write-Host "  NOT SENSITIVE: $($g.n) matched with $($g.v)"; $failed++ }
}
foreach ($f in 'dp_xg_a.bin', 'dp_xg_b.bin') { if (Test-Path $f) { [IO.File]::Delete((Join-Path $PWD $f)) } }
$env:DXR_TIER11 = ''

# Spec Tier 1.1 item 6: PIPELINE_CONFIG1 flags (0.64.0). The GTX 1070
# rejects the subobject (CreateStateObject E_INVALIDARG); the shim ORs the
# flags into every TraceRay (proxy/pipe_flags). tier11/pflagtest.exe against
# WARP: the hit kinds always, RayFlags() too except where the shim masks it
# as the spec says and WARP does not (--spec). The poison must DIVERGE.
Write-Host ''
Write-Host '=== pipeline flags (PIPELINE_CONFIG1) ==='
$pf = @(
    @{ a = @('--flags','0x100'); s = '' }, @{ a = @('--flags','0x200'); s = '' },
    @{ a = @('--flags','0x100','--dxil'); s = '' }, @{ a = @('--flags','0x200','--dxil'); s = '' },
    @{ a = @('--flags','0x100','--literal'); s = '0x100' }, @{ a = @('--flags','0x200','--literal','--dxil'); s = '0x200' },
    @{ a = @('--flags','0x100','--collection'); s = '' }, @{ a = @('--flags','0x200','--collection','--dxil'); s = '' },
    @{ a = @('--flags','0x100','--collection','--literal'); s = '0x100' },
    @{ a = @('--flags','0x100','--collection','--literal','--mixmask'); s = '' },
    @{ a = @('--flags','0x100','--grow'); s = '' }, @{ a = @('--flags','0x200','--grow','--literal'); s = '0x200' }
)
$bad = @()
foreach ($c in $pf) {
    $x = $c.a
    foreach ($f in 'dp_pf_a.bin', 'dp_pf_b.bin') { if (Test-Path $f) { [IO.File]::Delete((Join-Path $PWD $f)) } }
    & .\pflagtest.exe warp dp_pf_a.bin @x | Out-Null
    & .\pflagtest.exe hw dp_pf_b.bin @x | Out-Null
    $d = if ($c.s) { & .\pflagtest.exe diff dp_pf_a.bin dp_pf_b.bin --spec $c.s } else { & .\pflagtest.exe diff dp_pf_a.bin dp_pf_b.bin }
    if (-not ($d -match 'RESULT: MATCH')) { $bad += ($x -join ' ') }
}
$env:DXR_TIER11_PFLAGS_POISON = '1'
& .\pflagtest.exe hw dp_pf_b.bin --flags 0x100 | Out-Null
& .\pflagtest.exe warp dp_pf_a.bin --flags 0x100 | Out-Null
$env:DXR_TIER11_PFLAGS_POISON = $null
$sens = (& .\pflagtest.exe diff dp_pf_a.bin dp_pf_b.bin) -match 'RESULT: DIVERGE'
foreach ($f in 'dp_pf_a.bin', 'dp_pf_b.bin') { if (Test-Path $f) { [IO.File]::Delete((Join-Path $PWD $f)) } }
if (-not $bad.Count -and $sens) { Write-Host "  $($pf.Count) cases match; poisoned, the flags are seen missing" }
else { Write-Host "  PIPELINE FLAGS FAILED: $($bad -join '; ') sensitive=$sens"; $failed++ }

Write-Host '=== the driver''s decode of a DESERIALIZED structure carries the result ==='
# DXR_TIER11_DECODE_POISON=1 makes every decoded bottom-level structure one
# geometry short and every decoded instance's contribution one higher. The
# deserialize cases above, and gitest --deserialize (the GeometryIndex() side,
# 7 layouts; until 0.61.0 refused by name), must then DIVERGE.
$env:DXR_TIER11 = '1'
foreach ($x in @(@('--deserialize'), @('--tlasdeser'))) {
    $args3 = @('--cs', 'phase5\cases\rayquery_geom.hlsl', '--geom', '--contrib') + $x
    & .\raytest.exe warp rayquery alpha dp_dec_a.bin @args3 | Out-Null
    $env:DXR_TIER11_DECODE_POISON = '1'
    & .\raytest.exe hw rayquery alpha dp_dec_b.bin @args3 | Out-Null
    Remove-Item env:DXR_TIER11_DECODE_POISON
    $diff = & .\raytest.exe diff dp_dec_a.bin dp_dec_b.bin 2>&1
    Remove-Item dp_dec_a.bin, dp_dec_b.bin -ErrorAction SilentlyContinue
    if ($diff -match 'RESULT: DIVERGE') { Write-Host "  raytest $x : diverges poisoned, so the case can see it" }
    else { Write-Host "  NOT SENSITIVE: raytest $x matched with the decode poisoned"; $failed++ }
}
$env:DXR_TIER11 = ''
$gi = & .\gitest.exe --deserialize --gpuinst 2>&1
if ($gi -match 'ALL MATCH') { Write-Host '  gitest --deserialize --gpuinst : all layouts match WARP' }
else { Write-Host '  gitest --deserialize --gpuinst : NOT ALL MATCH'; $failed++ }
$env:DXR_TIER11_DECODE_POISON = '1'
$gi = & .\gitest.exe --deserialize --gpuinst 2>&1
Remove-Item env:DXR_TIER11_DECODE_POISON
if ($gi -match 'DIVERGE') { Write-Host '  gitest --deserialize --gpuinst : diverges poisoned' }
else { Write-Host '  NOT SENSITIVE: gitest --deserialize matched with the decode poisoned'; $failed++ }
} # -Match
} # section compute

if ((Use-Section 'ps') -or (Use-Section 'ms')) {
# Plan step 6 (0.91.0): a RayQuery PIXEL shader, split across its draw. pstest
# draws three overlapping triangles (overdraw passing the depth test, and one
# behind drawn last) with the case's pixel shader: natively on WARP, through
# the shim on the 1070. DXR_TIER11_SPLITPOISON=7 skips pass 1 (no nodes);
# =8 leaves the primitive out of the key, so an invocation can take another
# primitive's node at its pixel.
Write-Host ''
Write-Host '=== a RayQuery pixel shader, split across its draw (pstest) ==='
if (-not (Test-Path .\pstest.exe)) { Write-Host '  pstest.exe missing; run build_phase6.bat first.'; $failed++ }
else {
    $env:DXR_TIER11 = '1'
    # 0.92.0: the same cases instanced (--inst 3: three instances moved by
    # SV_InstanceID, each at its own depth, overlapping at one pixel with one
    # primitive id); =9 leaves the instance out of the key.
    # 0.93.0: indirect draws (--indirect: an ExecuteIndirect of three
    # commands, one triangle each, so every command's triangle is primitive
    # 0; --count: a fourth command, the front triangle, a count buffer of 3
    # holds back; --indexed: DRAW_INDEXED); =10 leaves the draw out of the
    # key (a root constant since 0.94.0), =11 ignores the count buffer.
    # x: pstest's arguments; p: the poisons that must diverge; m: those that
    # cannot show in this case, and why.
    $noInst = 'its ray does not depend on the instance'
    $noDraw = 'its ray is the same for every command at a pixel'
    $noPatch = 'its domain points tell its patches apart at every pixel'
    $tessTri = @('--hs', 'phase6\cases\tess\hs_tri.hlsl', '--ds', 'phase6\cases\tess\ds_fold.hlsl')
    $tessLine = @('--hs', 'phase6\cases\tess\hs_line.hlsl', '--ds', 'phase6\cases\tess\ds_line.hlsl')
    $noDrawVs = 'its ray is the same for a vertex in every command that draws it'
    $noPrimVs = 'no two triangles of one instance of the grid cover a pixel'
    $ctlPs = 'phase6\cases\tess\ps_gs_ctl.hlsl'
    $replayGs = @('phase6\cases\tess\ps_gs_ctl.hlsl', 'phase6\cases\tess\ps_gs_replay.hlsl')
    # 0.102.0: stream output (pstest --so: SV_Position and TEXCOORD0.xy,
    # compared beside the image; --sonoraster draws nothing; --soextra adds
    # NORMAL0). Written by the split's last pass alone: =19 lets every pass
    # write it, =20 none. Behind tessellation the oracle is the 1070's own
    # query-free run (its stream output too): WARP orders tessellated
    # triangles otherwise. =21 emits the pass-through geometry shader's
    # vertices in input order (0.99.0 to 0.101.0: the 1070 hands it each
    # triangle rotated by one, which moved the leading vertex, so every flat
    # attribute, and the stream output order); =22 leaves out the domain
    # shader outputs the pixel shader does not read (the pipeline is then
    # refused: no image).
    $replayFlat = @('phase6\cases\tess\ps_flat_ctl.hlsl', 'phase6\cases\tess\ps_gs_replay.hlsl')
    $tessCcw = @('--hs', 'phase6\cases\tess\hs_tri_ccw.hlsl', '--ds', 'phase6\cases\tess\ds_fold.hlsl')
    $tessQuad = @('--hs', 'phase6\cases\tess\hs_quad.hlsl', '--ds', 'phase6\cases\tess\ds_quad.hlsl')
    $tessExtra = @('--hs', 'phase6\cases\tess\hs_tri.hlsl', '--ds', 'phase6\cases\tess\ds_extra.hlsl')
    $psCases = @(
        @{ n = 'ps_base';        x = @(); p = @('7', '8'); m = @{}; d = 'the ray from the pixel and SV_PrimitiveID' },
        @{ n = 'ps_noprim';      x = @(); p = @('7'); m = @{ '8' = 'its ray does not depend on the primitive' };
           d = 'no SV_PrimitiveID read (the split adds it); a coordinate made again after the query, its derivative' },
        @{ n = 'ps_around';      x = @(); p = @('7', '8'); m = @{}; d = 'a discard, the query on one side of a branch, an alpha-tested Proceed loop' },
        @{ n = 'ps_base_sm66';   x = @(); p = @('7', '8'); m = @{}; d = 'the first at Shader Model 6.6' },
        @{ n = 'ps_around_sm66'; x = @(); p = @('7', '8'); m = @{}; d = 'the third at Shader Model 6.6' },
        @{ n = 'ps_draw';        x = @(); p = @('7', '8'); m = @{}; d = 'the ray from the pixel, its depth and SV_PrimitiveID' },
        # Not ps_noprim: its frac(uv.x * 7) amplifies how WARP and NVIDIA
        # interpolate differently (162 pixels apart with no query at all).
        @{ n = 'ps_inst';        x = @('--inst', '3'); p = @('7', '9'); m = @{};
           d = 'instanced, the ray from a coordinate each instance has its own of' },
        @{ n = 'ps_base';        x = @('--inst', '3'); p = @('7'); m = @{ '9' = $noInst }; d = 'instanced' },
        @{ n = 'ps_around';      x = @('--inst', '3'); p = @('7'); m = @{ '9' = $noInst }; d = 'instanced' },
        @{ n = 'ps_around_sm66'; x = @('--inst', '3'); p = @('7'); m = @{ '9' = $noInst }; d = 'instanced, at Shader Model 6.6' },
        @{ n = 'ps_draw';        x = @('--indirect'); p = @('7', '10'); m = @{}; d = 'an indirect draw of three commands' },
        @{ n = 'ps_draw';        x = @('--count'); p = @('7', '10', '11'); m = @{}; d = 'four commands, a count buffer of 3' },
        @{ n = 'ps_draw';        x = @('--indexed'); p = @('7', '10'); m = @{}; d = 'indirect DRAW_INDEXED' },
        @{ n = 'ps_draw';        x = @('--count', '--indexed'); p = @('7', '10', '11'); m = @{}; d = 'indexed, with a count buffer' },
        @{ n = 'ps_inst';        x = @('--indirect', '--inst', '3'); p = @('7', '9'); m = @{ '10' = $noDraw };
           d = 'an indirect draw of instanced commands' },
        @{ n = 'ps_around';      x = @('--count'); p = @('7', '11'); m = @{ '10' = $noDraw };
           d = 'a discard and an alpha-tested loop, with a count buffer' },
        # 0.94.0: a derivative after the query of a value carried across it,
        # through helper nodes; =12 writes none, so a helper lane finds none.
        @{ n = 'ps_deriv';       x = @(); p = @('7', '12'); m = @{}; d = 'ddx of the query''s result' },
        @{ n = 'ps_deriv_sm66';  x = @(); p = @('7', '12'); m = @{};
           d = 'ddx and ddy of the result and of a carried product, at Shader Model 6.6' },
        @{ n = 'ps_deriv';       x = @('--inst', '3'); p = @('7', '12'); m = @{}; d = 'instanced' },
        @{ n = 'ps_deriv_sm66';  x = @('--indirect', '--inst', '3'); p = @('7', '12'); m = @{};
           d = 'an indirect draw of instanced commands' },
        # 0.95.0: the query in a loop, rounds of A, Q and B over the draw,
        # the outputs written by part F; =6 stops after the first round.
        @{ n = 'ps_loop';        x = @(); p = @('6', '7'); m = @{};
           d = 'the query in a loop of a varying trip count, a discard after it' },
        @{ n = 'ps_loop_sm66';   x = @(); p = @('6', '7'); m = @{}; d = 'the same at Shader Model 6.6' },
        @{ n = 'ps_loop';        x = @('--count', '--inst', '3'); p = @('6', '7', '10', '11'); m = @{};
           d = 'an indirect draw of instanced commands, a count buffer' },
        # 0.96.0: outputs written before the query, by hand (DXC merges every
        # return into one exit after the query, as ps_early shows); =13 has B
        # not write them.
        @{ n = 'ps_early';       x = @(); p = @('7', '8'); m = @{ '13' = 'DXC wrote no output before the query' };
           d = 'a return before the query, merged by DXC into the exit after it' },
        @{ n = 'hand\ps_out';    f = 'phase6\cases\hand\ps_out.dxil'; x = @(); p = @('7', '8', '13'); m = @{};
           d = 'by hand: one component written before the query only, one before and after it' },
        @{ n = 'hand\ps_out';    f = 'phase6\cases\hand\ps_out.dxil'; x = @('--indirect', '--inst', '3');
           p = @('7', '13'); m = @{}; d = 'the same, an indirect draw of instanced commands' },
        @{ n = 'hand\ps_loop_out'; f = 'phase6\cases\hand\ps_loop_out.dxil'; x = @(); p = @('6', '7'); m = @{};
           d = 'by hand: an output before a query in a loop, part F writing it' },
        # 0.97.0: the pipeline through CreatePipelineState, a stream with
        # DEPTH_STENCIL1 and no BLEND; =14 leaves the stream's blend and depth
        # state on the passes that should test nothing.
        @{ n = 'ps_base';        x = @('--stream'); p = @('7', '8', '14'); m = @{}; d = 'the stream form' },
        @{ n = 'ps_loop';        x = @('--stream'); p = @('6', '7', '14'); m = @{}; d = 'the stream form, rounds and part F' },
        @{ n = 'ps_deriv_sm66';  x = @('--stream', '--indirect', '--inst', '3'); p = @('7', '12', '14'); m = @{};
           d = 'the stream form, helper nodes, an indirect draw of instanced commands' },
        @{ n = 'hand\ps_out';    f = 'phase6\cases\hand\ps_out.dxil'; x = @('--stream'); p = @('13', '14'); m = @{};
           d = 'the stream form, outputs before the query' },
        # 0.98.0: behind a geometry shader (gs_dup: instanced, a triangle and
        # a strip of two from each, overlapping), the key the shim has it
        # write; =15 leaves its emit out of the key.
        @{ n = 'ps_gs';          x = @('--gs', 'phase6\cases\gs\gs_dup.hlsl'); p = @('7', '8', '15'); m = @{};
           d = 'behind a geometry shader' },
        @{ n = 'ps_gs';          x = @('--gs', 'phase6\cases\gs\gs_dup.hlsl', '--indirect', '--inst', '3');
           p = @('7', '15'); m = @{}; d = 'behind a geometry shader, an indirect draw of instanced commands' },
        @{ n = 'ps_gs';          x = @('--gs', 'phase6\cases\gs\gs_dup.hlsl', '--stream'); p = @('14', '15'); m = @{};
           d = 'behind a geometry shader, the stream form' },
        # 0.99.0: behind tessellation (hs_tri + ds_fold: a patch a triangle,
        # tessellated 4 ways and folded over itself, so one SV_PrimitiveID
        # covers several triangles at a pixel), the key with the triangle's
        # domain points; =16 leaves them out of it.
        @{ n = 'ps_gs';          x = $tessTri; p = @('7', '8', '16'); m = @{};
           d = 'behind tessellation, a pass-through geometry shader added' },
        @{ n = 'ps_gs';          x = $tessTri + @('--indirect', '--inst', '3'); p = @('7', '9', '10', '16'); m = @{};
           d = 'behind tessellation, an indirect draw of instanced commands' },
        @{ n = 'ps_gs';          x = $tessTri + @('--stream'); p = @('14', '16'); m = @{};
           d = 'behind tessellation, the stream form' },
        @{ n = 'ps_inst';        x = $tessTri + @('--inst', '3'); p = @('7', '9', '16'); m = @{};
           d = 'behind tessellation, instanced' },
        @{ n = 'ps_base';        x = $tessTri; p = @('7', '8'); m = @{ '16' = 'its ray is the same for every triangle of a patch at a pixel' };
           d = 'behind tessellation, SV_PrimitiveID (the patch''s) through the pass-through' },
        @{ n = 'ps_deriv';       x = $tessTri; p = @('7', '12'); m = @{ '16' = 'its ray depends on the pixel alone' };
           d = 'behind tessellation, helper nodes' },
        @{ n = 'ps_loop';        x = $tessTri; p = @('6', '7', '16'); m = @{};
           d = 'behind tessellation, the query in a loop' },
        @{ n = 'ps_gs';          x = @('--hs', 'phase6\cases\tess\hs_point.hlsl', '--ds', 'phase6\cases\tess\ds_fold.hlsl');
           p = @('7', '16'); m = @{ '8' = $noPatch }; d = 'behind tessellation into points' },
        # The replay oracle (r: a query-free control drawn on the 1070, the
        # query run on WARP for each pixel's winning fragment): WARP draws
        # these as the 1070 does not (isolines: only each patch's horizontal
        # line; gs_dup's strips behind tessellation: ties in depth, the
        # tessellator's triangle order being the implementation's).
        @{ n = 'ps_gs';          x = $tessLine; r = $replayGs; p = @('7', '16'); m = @{ '8' = $noPatch };
           d = 'behind tessellation into isolines that cross' },
        @{ n = 'ps_gs';          x = $tessLine + @('--indirect', '--inst', '3'); r = $replayGs; p = @('7', '9', '16');
           m = @{ '10' = $noPatch }; d = 'isolines, an indirect draw of instanced commands' },
        @{ n = 'ps_gs';          x = $tessTri + @('--gs', 'phase6\cases\gs\gs_dup.hlsl'); r = $replayGs;
           p = @('7', '8', '15', '16'); m = @{}; d = 'behind tessellation and a geometry shader' },
        @{ n = 'ps_gs';          x = $tessTri + @('--gs', 'phase6\cases\gs\gs_dup.hlsl', '--stream'); r = $replayGs;
           p = @('14', '15', '16'); m = @{}; d = 'behind tessellation and a geometry shader, the stream form' },
        @{ n = 'ps_gs';          x = $tessTri + @('--gs', 'phase6\cases\gs\gs_dup.hlsl', '--indirect', '--inst', '3');
           r = $replayGs; p = @('7', '9', '10', '15', '16'); m = @{};
           d = 'behind tessellation and a geometry shader, an indirect draw of instanced commands' },
        # Plan step 6 c: a RayQuery VERTEX shader (v), drawn over pstest's
        # indexed grid (shared vertices, a base vertex of 3), keyed by its
        # vertex, instance and draw; =17 leaves the vertex out of the key. Not
        # =14 here: a pass before the query keeping the application's depth
        # test, with no position, cannot be created.
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; x = @('--inst', '2'); p = @('7', '9', '17');
           m = @{}; d = 'a RayQuery vertex shader, instanced' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; x = @('--inst', '2', '--indirect');
           p = @('7', '9', '17'); m = @{ '10' = $noDrawVs }; d = 'an indirect draw of instanced commands' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; x = @('--inst', '2', '--count');
           p = @('7', '11', '17'); m = @{ '10' = $noDrawVs }; d = 'four commands, a count buffer of 3' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; x = @('--inst', '2', '--stream');
           p = @('9', '17'); m = @{}; d = 'the stream form' },
        @{ n = 'vsq_base_sm66';  v = 'phase6\cases\vsq\vsq_base_sm66.hlsl'; x = @('--inst', '2', '--indirect');
           p = @('7', '9', '17'); m = @{ '10' = $noDrawVs }; d = 'at Shader Model 6.6, indirect and instanced' },
        @{ n = 'vsq_plain';      v = 'phase6\cases\vsq\vsq_plain.hlsl'; x = @('--ps', $ctlPs); p = @('7', '17'); m = @{};
           d = 'SV_VertexID and SV_InstanceID added for the key, an alpha-tested Proceed loop' },
        @{ n = 'vsq_loop';       v = 'phase6\cases\vsq\vsq_loop.hlsl'; x = @('--inst', '2'); p = @('6', '7', '9', '17');
           m = @{}; d = 'the query in a loop of a trip count by vertex' },
        @{ n = 'vsq_loop';       v = 'phase6\cases\vsq\vsq_loop.hlsl'; x = @('--inst', '2', '--count', '--stream');
           p = @('6', '11', '17'); m = @{}; d = 'rounds, a count buffer, the stream form' },
        @{ n = 'vsq_plain';      v = 'phase6\cases\vsq\vsq_plain.hlsl';
           x = @('--ps', $ctlPs, '--hs', 'phase6\cases\tess\hs_tri.hlsl', '--ds', 'phase6\cases\tess\ds_pass.hlsl');
           p = @('7', '17'); m = @{}; d = 'before tessellation' },
        @{ n = 'vsq_plain';      v = 'phase6\cases\vsq\vsq_plain.hlsl'; x = @('--ps', $ctlPs, '--gs', 'phase6\cases\gs\gs_grid.hlsl');
           p = @('7', '17'); m = @{}; d = 'before a geometry shader' },
        @{ n = 'hand\vsq_out';   v = 'phase6\cases\hand\vsq_out.dxil'; x = @('--inst', '2'); p = @('7', '17'); m = @{};
           d = 'by hand: the position and a component written before the query, one before and after it' },
        @{ n = 'hand\vsq_out_tex'; v = 'phase6\cases\hand\vsq_out_tex.dxil'; x = @('--inst', '2'); p = @('7', '13', '17');
           m = @{}; d = 'by hand: components before the query only' },
        # 0.101.0: a RayQuery vertex shader BESIDE a RayQuery pixel shader (v
        # and f): the vertex stage's pool at u1, the pixel shader split over
        # its part B. =18 empties the vertex stage's lists after its query.
        # =9 with vsq_back, whose first instance is in front: with vsq_base's
        # (in front last) a pixel mostly finds its own node anyway, 2 runs of
        # 20 matched.
        @{ n = 'vsq_back';       v = 'phase6\cases\vsq\vsq_back.hlsl'; f = 'phase6\cases\ps_vsq.hlsl'; x = @('--inst', '2');
           p = @('7', '9', '17', '18'); m = @{ '8' = $noPrimVs }; d = 'beside a RayQuery pixel shader, instanced' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; f = 'phase6\cases\ps_vsq.hlsl';
           x = @('--inst', '2', '--indirect'); p = @('17', '18'); m = @{ '10' = $noDrawVs };
           d = 'beside a RayQuery pixel shader, an indirect draw' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; f = 'phase6\cases\ps_vsq.hlsl';
           x = @('--inst', '2', '--count'); p = @('11', '17', '18'); m = @{}; d = 'beside a RayQuery pixel shader, a count buffer' },
        @{ n = 'vsq_back';       v = 'phase6\cases\vsq\vsq_back.hlsl'; f = 'phase6\cases\ps_vsq.hlsl';
           x = @('--inst', '2', '--stream'); p = @('9', '17', '18'); m = @{}; d = 'beside a RayQuery pixel shader, the stream form' },
        @{ n = 'vsq_base_sm66';  v = 'phase6\cases\vsq\vsq_base_sm66.hlsl'; f = 'phase6\cases\ps_vsq_sm66.hlsl';
           x = @('--inst', '2'); p = @('7', '17', '18'); m = @{};
           d = 'beside a RayQuery pixel shader, both at 6.6 (inputs loaded inside the query region, moved out)' },
        @{ n = 'vsq_loop';       v = 'phase6\cases\vsq\vsq_loop.hlsl'; f = 'phase6\cases\ps_vsq.hlsl'; x = @('--inst', '2');
           p = @('6', '17', '18'); m = @{}; d = 'beside a RayQuery pixel shader, the vertex query in a loop' },
        @{ n = 'vsq_back';       v = 'phase6\cases\vsq\vsq_back.hlsl'; f = 'phase6\cases\ps_vsq_loop.hlsl'; x = @('--inst', '2');
           p = @('6', '9', '17', '18'); m = @{}; d = 'beside a RayQuery pixel shader with its query in a loop' },
        @{ n = 'vsq_loop';       v = 'phase6\cases\vsq\vsq_loop.hlsl'; f = 'phase6\cases\ps_vsq_loop.hlsl';
           x = @('--inst', '2', '--count', '--stream'); p = @('6', '11', '17', '18'); m = @{};
           d = 'both queries in loops, a count buffer, the stream form' },
        @{ n = 'vsq_plain';      v = 'phase6\cases\vsq\vsq_plain.hlsl'; f = 'phase6\cases\ps_vsq_uv.hlsl';
           x = @('--hs', 'phase6\cases\tess\hs_tri.hlsl', '--ds', 'phase6\cases\tess\ds_pass.hlsl'); p = @('7', '17', '18');
           m = @{}; d = 'beside a RayQuery pixel shader, tessellation between' },
        @{ n = 'vsq_plain';      v = 'phase6\cases\vsq\vsq_plain.hlsl'; f = 'phase6\cases\ps_vsq_uv.hlsl';
           x = @('--gs', 'phase6\cases\gs\gs_grid.hlsl'); p = @('15', '17', '18'); m = @{};
           d = 'beside a RayQuery pixel shader, a geometry shader between' },
        # 0.102.0: stream output (see $replayFlat above).
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; x = @('--inst', '2', '--so'); p = @('17', '20');
           m = @{}; d = 'a RayQuery vertex shader with stream output' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; x = @('--inst', '2', '--sonoraster'); p = @('17', '20');
           m = @{}; d = 'stream output, nothing rasterized' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; x = @('--inst', '2', '--indirect', '--so');
           p = @('17', '20'); m = @{}; d = 'stream output, an indirect draw' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; x = @('--inst', '2', '--count', '--so');
           p = @('11', '20'); m = @{}; d = 'stream output, a count buffer' },
        @{ n = 'vsq_base_sm66';  v = 'phase6\cases\vsq\vsq_base_sm66.hlsl'; x = @('--inst', '2', '--stream', '--so');
           p = @('20'); m = @{}; d = 'stream output, at 6.6, the stream form' },
        @{ n = 'vsq_loop';       v = 'phase6\cases\vsq\vsq_loop.hlsl'; x = @('--inst', '2', '--count', '--stream', '--so');
           p = @('6', '20'); m = @{}; d = 'stream output, the query in a loop' },
        @{ n = 'vsq_plain';      v = 'phase6\cases\vsq\vsq_plain.hlsl'; x = @('--ps', $ctlPs, '--gs', 'phase6\cases\gs\gs_grid.hlsl', '--so');
           p = @('17', '20'); m = @{}; d = 'stream output from a geometry shader after it' },
        @{ n = 'ps_base';        x = @('--so'); p = @('7', '19', '20'); m = @{}; d = 'a RayQuery pixel shader, stream output' },
        @{ n = 'ps_base';        x = @('--sonoraster'); p = @('20'); m = @{};
           d = 'stream output, nothing rasterized (no invocation: its last pass still runs)' },
        @{ n = 'ps_loop';        x = @('--so'); p = @('6', '19', '20'); m = @{}; d = 'stream output, rounds and part F' },
        @{ n = 'ps_loop';        x = @('--sonoraster'); p = @('20'); m = @{}; d = 'stream output, rounds, nothing rasterized' },
        @{ n = 'ps_draw';        x = @('--count', '--indexed', '--so'); p = @('11', '19', '20'); m = @{};
           d = 'stream output, indexed with a count buffer' },
        @{ n = 'ps_inst';        x = @('--stream', '--inst', '3', '--so'); p = @('9', '19', '20'); m = @{};
           d = 'stream output, instanced, the stream form' },
        @{ n = 'ps_gs';          x = @('--gs', 'phase6\cases\gs\gs_dup.hlsl', '--so'); p = @('15', '19', '20'); m = @{};
           d = 'stream output from the geometry shader the shim rewrites' },
        @{ n = 'vsq_back';       v = 'phase6\cases\vsq\vsq_back.hlsl'; f = 'phase6\cases\ps_vsq.hlsl'; x = @('--inst', '2', '--so');
           p = @('18', '19', '20'); m = @{}; d = 'beside a RayQuery pixel shader, stream output' },
        @{ n = 'vsq_back';       v = 'phase6\cases\vsq\vsq_back.hlsl'; f = 'phase6\cases\ps_vsq.hlsl'; x = @('--inst', '2', '--sonoraster');
           p = @('17', '20'); m = @{}; d = 'beside a RayQuery pixel shader, stream output, nothing rasterized' },
        @{ n = 'vsq_loop';       v = 'phase6\cases\vsq\vsq_loop.hlsl'; f = 'phase6\cases\ps_vsq_loop.hlsl';
           x = @('--inst', '2', '--count', '--stream', '--so'); p = @('6', '19', '20'); m = @{};
           d = 'both queries in loops, stream output, a count buffer, the stream form' },
        @{ n = 'tess\ps_flat';   x = $tessTri; r = $replayFlat; p = @('16', '21'); m = @{};
           d = 'a flat attribute behind tessellation (wrong on every pixel before 0.102.0)' },
        @{ n = 'tess\ps_flat';   x = $tessCcw + @('--so'); r = $replayFlat; p = @('19', '21'); m = @{};
           d = 'a flat attribute, triangles wound counter-clockwise, stream output' },
        @{ n = 'tess\ps_flat';   x = $tessQuad + @('--so', '--indirect', '--inst', '3'); r = $replayFlat; p = @('20', '21'); m = @{};
           d = 'a flat attribute, the quad domain, stream output, an indirect draw of instanced commands' },
        @{ n = 'ps_gs';          x = $tessTri + @('--so'); r = $replayGs; p = @('16', '19', '20', '21'); m = @{};
           d = 'stream output from the pass-through behind tessellation' },
        @{ n = 'ps_gs';          x = $tessExtra + @('--soextra'); r = $replayGs; p = @('21', '22'); m = @{};
           d = 'stream output naming a domain shader output the pixel shader does not read' },
        @{ n = 'ps_gs';          x = $tessLine + @('--so'); r = $replayGs; p = @('19', '20'); m = @{ '21' = 'isolines are not rotated' };
           d = 'stream output behind isolines' },
        @{ n = 'ps_gs';          x = $tessTri + @('--so', '--stream'); r = $replayGs; p = @('14', '19', '21'); m = @{};
           d = 'stream output behind tessellation, the stream form' },
        # 0.103.0: an application query open across the split draw (pstest
        # --query occ|stats|so; --queryctl adds draws outside it), its fixed
        # values compared. =23 leaves it open across the shim's work (the
        # segment's Close fails: no image), =24 adds no parts, =25 does not
        # count the last pass, =26 keeps the pass-through geometry shader's
        # invocations behind tessellation. And the application's geometry or
        # hull shader writing a UAV (gs_count, hs_count, read back by
        # --uavout): =27 lets every pass write.
        @{ n = 'ps_base';        x = @('--query', 'occ'); p = @('7', '23', '24', '25'); m = @{};
           d = 'an occlusion query open across the split draw' },
        @{ n = 'ps_base';        x = @('--query', 'stats', '--queryctl'); p = @('24', '25'); m = @{};
           d = 'pipeline statistics, draws outside the query' },
        @{ n = 'ps_base';        x = @('--so', '--query', 'so'); p = @('25'); m = @{}; d = 'stream output statistics' },
        @{ n = 'ps_base';        x = @('--sonoraster', '--query', 'stats'); p = @('25'); m = @{};
           d = 'pipeline statistics, nothing rasterized' },
        @{ n = 'ps_inst';        x = @('--inst', '3', '--indirect', '--query', 'stats', '--queryctl'); p = @('25'); m = @{};
           d = 'pipeline statistics, an indirect draw of instanced commands' },
        @{ n = 'ps_loop';        x = @('--count', '--query', 'occ'); p = @('6', '25'); m = @{};
           d = 'an occlusion query, rounds and part F, a count buffer' },
        @{ n = 'ps_loop';        x = @('--stream', '--query', 'stats'); p = @('25'); m = @{};
           d = 'pipeline statistics, rounds, the stream form' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; x = @('--inst', '2', '--query', 'stats');
           p = @('17', '24', '25'); m = @{}; d = 'pipeline statistics, a RayQuery vertex shader' },
        @{ n = 'vsq_loop';       v = 'phase6\cases\vsq\vsq_loop.hlsl'; x = @('--inst', '2', '--so', '--query', 'so');
           p = @('25'); m = @{}; d = 'stream output statistics, the vertex query in a loop' },
        @{ n = 'vsq_back';       v = 'phase6\cases\vsq\vsq_back.hlsl'; f = 'phase6\cases\ps_vsq.hlsl';
           x = @('--inst', '2', '--query', 'stats'); p = @('18', '25'); m = @{}; d = 'pipeline statistics, both stages' },
        @{ n = 'vsq_loop';       v = 'phase6\cases\vsq\vsq_loop.hlsl'; f = 'phase6\cases\ps_vsq_loop.hlsl';
           x = @('--inst', '2', '--count', '--query', 'occ'); p = @('25'); m = @{}; d = 'an occlusion query, both in loops' },
        @{ n = 'ps_gs';          x = @('--gs', 'phase6\cases\gs\gs_dup.hlsl', '--query', 'stats'); p = @('15', '25'); m = @{};
           d = 'pipeline statistics behind a geometry shader' },
        @{ n = 'ps_gs';          x = $tessTri + @('--query', 'stats'); r = $replayGs; p = @('25', '26'); m = @{};
           d = 'pipeline statistics behind tessellation (the pass-through is not the application''s)' },
        @{ n = 'ps_gs';          x = $tessTri + @('--so', '--query', 'so'); r = $replayGs; p = @('25'); m = @{};
           d = 'stream output statistics behind tessellation' },
        @{ n = 'ps_gs';          x = @('--gs', 'phase6\cases\gs\gs_count.hlsl', '--uavout'); p = @('15', '27'); m = @{};
           d = 'a geometry shader counting itself in a UAV (9 for 3 before 0.103.0)' },
        @{ n = 'ps_gs';          x = @('--gs', 'phase6\cases\gs\gs_count.hlsl', '--uavout', '--indirect', '--inst', '3');
           p = @('27'); m = @{}; d = 'the same, an indirect draw of instanced commands' },
        @{ n = 'ps_gs';          x = @('--hs', 'phase6\cases\tess\hs_count.hlsl', '--ds', 'phase6\cases\tess\ds_fold.hlsl', '--uavout');
           r = $replayGs; p = @('27'); m = @{}; d = 'a hull shader counting its patches in a UAV' },
        @{ n = 'ps_gs';          x = $tessTri + @('--gs', 'phase6\cases\gs\gs_count.hlsl', '--uavout', '--query', 'stats');
           r = $replayGs; p = @('25', '27'); m = @{}; d = 'tessellation and a counting geometry shader, pipeline statistics' },
        @{ n = 'vsq_plain';      v = 'phase6\cases\vsq\vsq_plain.hlsl'; x = @('--ps', $ctlPs, '--gs', 'phase6\cases\gs\gs_count.hlsl', '--uavout');
           p = @('17'); m = @{ '27' = 'a vertex query''s passes before the last have no geometry shader' };
           d = 'a RayQuery vertex shader before a counting geometry shader' },
        # 0.123.0: an indirect draw whose signature sets root arguments (b0's
        # two constants and a root CBV at b1, each command its own, a decoy
        # CBV bound before), every command a split of its own, its arguments
        # captured and set on the query part's bindings at submit. =43 sets
        # none (the decoy), =44 command 0's for every command.
        @{ n = 'ps_rootargs';    x = @('--rootargs'); p = @('43', '44', '7'); m = @{}; d = 'an indirect draw whose signature sets root arguments' },
        @{ n = 'ps_rootargs';    x = @('--rootargs', '--count'); p = @('11', '43'); m = @{}; d = 'root arguments, a count buffer' },
        @{ n = 'ps_rootargs';    x = @('--rootargs', '--indexed'); p = @('44'); m = @{}; d = 'root arguments, indexed' },
        @{ n = 'ps_rootargs';    x = @('--rootargs', '--count', '--indexed'); p = @('11', '44'); m = @{}; d = 'root arguments, indexed, a count buffer' },
        @{ n = 'ps_rootargs';    x = @('--rootargs', '--inst', '3'); p = @('44'); m = @{}; d = 'root arguments, instanced commands' },
        @{ n = 'ps_rootargs_sm66'; x = @('--rootargs'); p = @('43'); m = @{}; d = 'root arguments at Shader Model 6.6' },
        @{ n = 'ps_rootargs';    x = @('--rootargs', '--twice'); p = @('44'); m = @{}; d = 'root arguments, the list executed twice' },
        @{ n = 'ps_rootargs';    x = @('--rootargs', '--query', 'stats'); p = @('25'); m = @{}; d = 'root arguments, pipeline statistics' },
        @{ n = 'ps_rootargs';    x = @('--rootargs', '--query', 'occ'); p = @('25'); m = @{}; d = 'root arguments, an occlusion query' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; f = 'phase6\cases\ps_rootargs.hlsl'; x = @('--rootargs');
           p = @('43', '44', '18'); m = @{}; d = 'root arguments, a RayQuery vertex shader beside the pixel shader' },
        @{ n = 'vsq_base';       v = 'phase6\cases\vsq\vsq_base.hlsl'; f = 'phase6\cases\ps_rootargs.hlsl'; x = @('--rootargs', '--count', '--inst', '2');
           p = @('11'); m = @{}; d = 'root arguments, both stages, a count buffer' })
    # 0.96.0: modules made by hand (phase6\cases\hand), DXIL DXC does not emit,
    # assembled and signed here; pstest takes the container on both sides.
    if (Use-Section 'ps') {
    foreach ($h in Get-ChildItem phase6\cases\hand\*.ll) {
        $said = & .\phase5out\dxilrt.exe asm $h.FullName ($h.FullName -replace '\.ll$', '.dxil') 2>&1 | Out-String
        if ($said -notmatch 'validated and signed ok') { Write-Host "  FAIL: $($h.Name) does not assemble"; $failed++ }
    }
    $k = 0
    $psCases = Select-Cases $psCases { param($c) (@($c.n, $c.v, $c.f) + $c.x) -join ' ' }
    foreach ($c in $psCases) {
        $k++
        $a = "ps_${k}_a.bin"; $b = "ps_${k}_b.bin"
        $file = if ($c.f) { $c.f } else { "phase6\cases\$($c.n).hlsl" }
        $args6 = if ($c.v -and $c.f) { @('--vs', $c.v, '--ps', $c.f) + $c.x }
                 elseif ($c.v) { @('--vs', $c.v) + $c.x } else { @('--ps', $file) + $c.x }
        Remove-Item $a, "$a.so", "$a.q", "$a.u", $b, "$b.so", "$b.q", "$b.u" -ErrorAction SilentlyContinue
        if ($c.r) {
            & .\pstest.exe hw "ps_${k}_c.bin" --ps $c.r[0] @($c.x) | Out-Null
            & .\pstest.exe warp $a --replay "ps_${k}_c.bin" --cs $c.r[1] | Out-Null
            # 0.102.0: its stream output is the 1070's own, the pixel shader's
            # query-free control writing the same.
            if (Test-Path "ps_${k}_c.bin.so") { Move-Item -Force "ps_${k}_c.bin.so" "$a.so" }
            # 0.103.0: its query and UAV results too, the 1070's own.
            if (Test-Path "ps_${k}_c.bin.q") { Move-Item -Force "ps_${k}_c.bin.q" "$a.q" }
            if (Test-Path "ps_${k}_c.bin.u") { Move-Item -Force "ps_${k}_c.bin.u" "$a.u" }
            Remove-Item "ps_${k}_c.bin" -ErrorAction SilentlyContinue
        } else {
            & .\pstest.exe warp $a @args6 | Out-Null
        }
        & .\pstest.exe hw $b @args6 | Out-Null
        $diff = & .\pstest.exe diff $a $b 2>&1
        $line = ($diff | Select-String 'pixels drawn').Line
        if ($diff -match 'stream output') { $line += '; ' + ($diff | Select-String 'stream output').Line }
        if ($diff -match 'query ') { $line += '; ' + ($diff | Select-String 'query ').Line }
        if ($diff -match 'u0 ') { $line += '; ' + ($diff | Select-String 'u0 ').Line }
        $name = (@($c.n) + $(if ($c.v -and $c.f) { @('+', (Split-Path -Leaf $c.f)) } else { @() }) + $c.x) -join ' '
        if ($diff -match 'RESULT: MATCH') { Write-Host "  $name : PASS ($($c.d)): $line" }
        else { Write-Host "  $name : FAIL ($($c.d)): $line"; $failed++ }
        foreach ($p in @($c.p) + @($c.m.Keys)) {
            $env:DXR_TIER11_SPLITPOISON = $p
            # 0.101.0: a run that writes no image must not compare as the last
            # one (a poison removing the device "matched" that way).
            # 0.108.0: one that crashed left no image and read as a poison not
            # seen (vsq_base --inst 2, =9, once in a run; 6 of 6 diverge
            # alone): run again, up to 3 times. =22 and =23 write none by design.
            for ($t = 0; $t -lt 3; $t++) {
                Remove-Item $b, "$b.so", "$b.q", "$b.u" -ErrorAction SilentlyContinue
                & .\pstest.exe hw $b @args6 | Out-Null
                if ((Test-Path $b) -or $p -eq '22' -or $p -eq '23') { break }
            }
            $diff = & .\pstest.exe diff $a $b 2>&1
            # 0.108.0: a poison that makes keys collide is seen only where a
            # lookup finds the other node, which depends on the order pass 1
            # wrote them in (vsq_base --inst 2 --stream, =9: 1 run in 10 drew
            # every visible vertex from its own node). One that matched is run
            # again, up to twice; one run diverging shows it.
            $tries = 1
            while ($tries -lt 3 -and -not ($c.m -and $c.m.ContainsKey($p)) -and (Test-Path $b) -and
                   $diff -match 'RESULT: MATCH') {
                Remove-Item $b, "$b.so", "$b.q", "$b.u" -ErrorAction SilentlyContinue
                & .\pstest.exe hw $b @args6 | Out-Null
                $diff = & .\pstest.exe diff $a $b 2>&1
                $tries++
            }
            Remove-Item env:DXR_TIER11_SPLITPOISON
            if ($tries -gt 1 -and $diff -match 'RESULT: DIVERGE') { Write-Host "  (=$p seen on run $tries of $tries)" }
            # 0.102.0: =22's pipeline is refused, so no image: it diverges.
            # 0.103.0: =23's segment Close fails, so no image either.
            if (-not (Test-Path $b) -and ($p -eq '22' -or $p -eq '23')) { $diff = 'RESULT: DIVERGE (no image)' }
            if ($c.m.ContainsKey($p)) {
                if ($diff -match 'RESULT: MATCH') { Write-Host "  $name, DXR_TIER11_SPLITPOISON=${p}: matches, $($c.m[$p])" }
                else { Write-Host "  $name, DXR_TIER11_SPLITPOISON=${p}: diverges (expected to match: $($c.m[$p]))"; $failed++ }
            }
            elseif ($diff -match 'RESULT: DIVERGE') { Write-Host "  $name, DXR_TIER11_SPLITPOISON=${p}: diverges" }
            else { Write-Host "  POISON NOT SEEN: $name, DXR_TIER11_SPLITPOISON=$p"; $failed++ }
        }
        Remove-Item $a, "$a.so", "$a.q", "$a.u", $b, "$b.so", "$b.q", "$b.u" -ErrorAction SilentlyContinue
    }
    } # section ps
    if (Use-Section 'ms') {
    # 0.104.0: RayQuery MESH shaders (pstest --ms, DispatchMesh). No Tier 1.0
    # card here has mesh shaders (the 1070's MeshShaderTier is 0), so the shim
    # treats WARP as Tier 1.0 (DXR_TIER11_ASTIER10, environment only) and is
    # held against WARP's native run. A shim that forwarded the pipeline would
    # match too, so the base run must also log the split. =2 runs no part A,
    # =28 no query part, =23 leaves the application's query open across it.
    $msCases = @(
        @{ f = 'ms_base';      x = @(); p = @('2', '28'); d = 'a RayQuery mesh shader, DispatchMesh(16, 16, 1)' },
        @{ f = 'ms_gs';        x = @(); p = @('28'); d = 'groupshared memory and barriers on both sides of the query' },
        @{ f = 'ms_alpha';     x = @(); p = @('28'); d = 'an alpha-tested Proceed loop, SetMeshOutputCounts first' },
        @{ f = 'ms_base_sm66'; x = @(); p = @('28'); d = 'at Shader Model 6.6' },
        @{ f = 'ms_gs';        x = @('--query', 'stats'); p = @('23', '28'); d = 'pipeline statistics around DispatchMesh' },
        @{ f = 'ms_base';      x = @('--query', 'occ'); p = @('28'); d = 'an occlusion query around DispatchMesh' },
        # 0.105.0: outputs before the query, moved to its exit; =29 swaps the
        # flag of one moved from an if-then arm.
        @{ f = 'ms_outfirst';  x = @(); p = @('28', '29'); d = 'vertex positions and indices written before the query' },
        @{ f = 'ms_outprim';   x = @(); p = @('28', '29'); d = 'a per-primitive SV_CullPrimitive before the query, in a branching arm' },
        # 0.106.0: the query in a loop, rounds of compute parts at submit, then
        # part F writing the logged mesh ops; =6 runs no round after the
        # first, =30 has part F run every logged op whether it ran or not, =25
        # leaves part F out of the application's query.
        @{ f = 'ms_loop';      x = @(); p = @('2', '6', '30'); d = 'the query in a loop, threads of a group leaving it in different rounds' },
        @{ f = 'ms_loop_sm66'; x = @(); p = @('6'); d = 'the same at Shader Model 6.6' },
        @{ f = 'ms_loopprim';  x = @(); p = @('6', '30'); d = 'indices before the loop in an if-then, SV_CullPrimitive after it' },
        @{ f = 'ms_loop';      x = @('--query', 'stats'); p = @('25'); d = 'pipeline statistics around it' },
        @{ f = 'ms_loopprim';  x = @('--query', 'occ'); p = @('25'); d = 'an occlusion query around it' },
        # 0.107.0: an indirect DispatchMesh (pstest --indirect: commands of 8x8,
        # 0x1x1 and 16x16 groups, stride 16; --count: a count buffer of 2),
        # every command's groups captured, each split at submit; =31 reads
        # every command's groups as command 0's, =11 ignores the count buffer.
        # (=2 is no poison here: part B then reads a scratch buffer nothing
        # wrote, and WARP removes its device.)
        @{ f = 'ms_base';      x = @('--indirect'); p = @('31'); d = 'an indirect DispatchMesh, three commands' },
        @{ f = 'ms_base';      x = @('--count'); p = @('11'); d = 'the same with a count buffer' },
        @{ f = 'ms_gs';        x = @('--indirect'); p = @('31'); d = 'groupshared memory, indirect' },
        @{ f = 'ms_base_sm66'; x = @('--indirect'); p = @('31'); d = 'Shader Model 6.6, indirect' },
        @{ f = 'ms_outprim';   x = @('--indirect'); p = @('31'); d = 'outputs before the query, indirect' },
        @{ f = 'ms_loop';      x = @('--indirect'); p = @('31', '6', '30'); d = 'the query in a loop, indirect' },
        @{ f = 'ms_loop';      x = @('--count'); p = @('11'); d = 'the query in a loop, a count buffer' },
        @{ f = 'ms_loopprim';  x = @('--indirect'); p = @('31', '30'); d = 'indices before the loop, indirect' },
        @{ f = 'ms_gs';        x = @('--indirect', '--query', 'stats'); p = @('25'); d = 'pipeline statistics around an indirect one' },
        @{ f = 'ms_base';      x = @('--count', '--query', 'occ'); p = @('25'); d = 'an occlusion query around one with a count buffer' },
        # 0.108.0: a RayQuery pixel shader behind a mesh shader with no query
        # (--ps), the pixel split's passes DispatchMesh calls, the key written
        # per primitive by the mesh shader the shim rewrites; =32 writes the
        # key's group part as 0 (groups collide), =33 its primitive index as 0,
        # =7 runs no pass 1, =27 lets every pass write the mesh shader's UAV.
        @{ f = 'ms_plain';      x = @('--ps', 'phase6\cases\ms\ps_ms.hlsl'); p = @('7', '32', '33'); d = 'a RayQuery pixel shader behind a mesh shader' },
        @{ f = 'ms_plain_sm66'; x = @('--ps', 'phase6\cases\ms\ps_ms_sm66.hlsl'); p = @('32', '33'); d = 'the same at Shader Model 6.6' },
        @{ f = 'ms_plain';      x = @('--ps', 'phase6\cases\ms\ps_ms_loop.hlsl'); p = @('6', '32', '33'); d = 'its query in a loop' },
        @{ f = 'ms_count';      x = @('--ps', 'phase6\cases\ms\ps_ms.hlsl', '--uavout'); p = @('27', '32'); d = 'the mesh shader counting its groups in a UAV' },
        @{ f = 'ms_plain';      x = @('--ps', 'phase6\cases\ms\ps_ms.hlsl', '--indirect'); p = @('32', '33'); d = 'an indirect DispatchMesh' },
        @{ f = 'ms_plain';      x = @('--ps', 'phase6\cases\ms\ps_ms.hlsl', '--count'); p = @('11', '32'); d = 'with a count buffer' },
        @{ f = 'ms_plain';      x = @('--ps', 'phase6\cases\ms\ps_ms.hlsl', '--query', 'stats'); p = @('25'); d = 'pipeline statistics around it' },
        @{ f = 'ms_plain';      x = @('--ps', 'phase6\cases\ms\ps_ms.hlsl', '--query', 'occ'); p = @('25'); d = 'an occlusion query around it' },
        # 0.109.0: a RayQuery mesh shader beside a RayQuery pixel shader, the
        # mesh stage's split at submit, its last list drawing the pixel stage's
        # pass 0 over its scratch buffer (u1); =28 runs no query part of the
        # mesh stage, =32 and =33 collide the pixel stage's keys, =6 and =30
        # break the mesh stage's rounds.
        @{ f = 'ms_rq';         x = @('--ps', 'phase6\cases\ms\ps_msq.hlsl'); p = @('28', '7', '32', '33'); d = 'a RayQuery mesh shader beside a RayQuery pixel shader' },
        @{ f = 'ms_rq_sm66';    x = @('--ps', 'phase6\cases\ms\ps_msq_sm66.hlsl'); p = @('28', '33'); d = 'the same at Shader Model 6.6' },
        @{ f = 'ms_rq_loop';    x = @('--ps', 'phase6\cases\ms\ps_msq.hlsl'); p = @('6', '30', '28', '33'); d = 'the mesh shader''s query in a loop' },
        @{ f = 'ms_rq';         x = @('--ps', 'phase6\cases\ms\ps_ms_loop.hlsl'); p = @('28', '6'); d = 'the pixel shader''s query in a loop' },
        @{ f = 'ms_rq';         x = @('--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect'); p = @('31', '33'); d = 'an indirect DispatchMesh of both' },
        @{ f = 'ms_rq';         x = @('--ps', 'phase6\cases\ms\ps_msq.hlsl', '--count'); p = @('11'); d = 'with a count buffer' },
        @{ f = 'ms_rq_loop';    x = @('--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect'); p = @('31'); d = 'indirect, the mesh shader''s query in a loop' },
        @{ f = 'ms_rq';         x = @('--ps', 'phase6\cases\ms\ps_msq.hlsl', '--query', 'stats'); p = @('25'); d = 'pipeline statistics around both' },
        @{ f = 'ms_rq_loop';    x = @('--ps', 'phase6\cases\ms\ps_msq.hlsl', '--query', 'occ'); p = @('25'); d = 'an occlusion query around both' },
        # 0.110.0: a RayQuery amplification shader before a mesh shader with
        # none (--as, its own DispatchMesh of 4 x 4 cells from each of 4 x 4
        # groups), split as a mesh shader is; its payload a groupshared struct,
        # saved a field at a time when written before the query (as_rqpre).
        # =34 drops part B's copy-in of saved groupshared memory; =23 and =28
        # are the direct path's query poisons, as in 0.104.0.
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rq.hlsl'); p = @('28'); d = 'a RayQuery amplification shader, its result in the payload' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rq_sm66.hlsl'); p = @('28'); d = 'the same at Shader Model 6.6' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rqpre.hlsl'); p = @('28', '34'); d = 'its payload written before the query too, saved across it' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rqpre.hlsl', '--indirect'); p = @('31', '34'); d = 'an indirect DispatchMesh of it' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rq.hlsl', '--count'); p = @('11'); d = 'with a count buffer' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rq.hlsl', '--query', 'stats'); p = @('23', '28'); d = 'pipeline statistics around it' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rqpre.hlsl', '--query', 'occ'); p = @('28'); d = 'an occlusion query around it' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rq.hlsl', '--indirect', '--query', 'stats'); p = @('25'); d = 'pipeline statistics around an indirect one' },
        # 0.111.0: its query in a loop: A, Q and B in compute in rounds at
        # submit, DispatchMesh logged, part F the amplification shader copying
        # the payload back in and calling it; =6 runs no round after the first,
        # =34 drops the payload's copy-in in B and F.
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rqloop.hlsl'); p = @('6', '28', '34'); d = 'an amplification shader with its query in a loop' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rqloop_sm66.hlsl'); p = @('6'); d = 'the same at Shader Model 6.6' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rqlooppre.hlsl'); p = @('6', '34'); d = 'its payload written before the loop too' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rqloop.hlsl', '--indirect'); p = @('31', '6'); d = 'an indirect DispatchMesh of it' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rqlooppre.hlsl', '--count'); p = @('11'); d = 'with a count buffer' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rqloop.hlsl', '--query', 'stats'); p = @('25'); d = 'pipeline statistics around it' },
        @{ f = 'ms_aspay';      x = @('--as', 'phase6\cases\ms\as_rqlooppre.hlsl', '--query', 'occ'); p = @('25'); d = 'an occlusion query around it' },
        # 0.113.0: a RayQuery mesh shader behind a plain amplification shader,
        # its payload read before the query and after it: the amplification
        # shader captured in compute, A and the query part over the draw's
        # mesh groups from the shim's tables, B behind the shim's own
        # amplification shader replaying the capture. =35 gives every group's
        # records the first mesh group 0, =36 every mesh group the id 0, =37
        # zeroes the captured payload.
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_pay.hlsl'); p = @('2', '28', '35', '36', '37'); d = 'a RayQuery mesh shader behind an amplification shader' },
        @{ f = 'ms_asq_sm66';   x = @('--as', 'phase6\cases\ms\as_pay_sm66.hlsl'); p = @('35', '37'); d = 'the same at Shader Model 6.6' },
        @{ f = 'ms_asqgs';      x = @('--as', 'phase6\cases\ms\as_pay.hlsl'); p = @('35', '36'); d = 'groupshared memory saved across its query too' },
        @{ f = 'ms_asq64';      x = @('--as', 'phase6\cases\ms\as_pay64.hlsl'); p = @('35', '37'); d = '64-bit fields in its payload' },
        @{ f = 'ms_asqbig';     x = @('--as', 'phase6\cases\ms\as_paybig.hlsl'); p = @('36'); d = '81920 mesh groups, past one dimension of a dispatch' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--query', 'stats'); p = @('28'); d = 'pipeline statistics around it' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--query', 'occ'); p = @('35'); d = 'an occlusion query around it' },
        # 0.114.0: an indirect DispatchMesh of it: each command's amplification
        # grid captured as 0.107.0's are, the amplification shader's capture
        # run at submit over it. =31 reads command 0's grid for every command,
        # =11 ignores the count buffer.
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--indirect'); p = @('31', '35', '36', '37'); d = 'an indirect DispatchMesh of it' },
        @{ f = 'ms_asq_sm66';   x = @('--as', 'phase6\cases\ms\as_pay_sm66.hlsl', '--indirect'); p = @('35'); d = 'the same at Shader Model 6.6' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--count'); p = @('11'); d = 'with a count buffer' },
        @{ f = 'ms_asqgs';      x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--indirect', '--query', 'stats'); p = @('28'); d = 'pipeline statistics around an indirect one, groupshared saved' },
        # 0.115.0: its query in a loop: A, Q and B in compute in rounds over
        # the mesh groups (A's rounded-up grid, each part leaving past N), then
        # part F behind the shim's amplification shader. =6 runs no round
        # after the first.
        @{ f = 'ms_asqloop';    x = @('--as', 'phase6\cases\ms\as_pay.hlsl'); p = @('6', '28', '35', '36', '37'); d = 'its query in a loop' },
        @{ f = 'ms_asqloop_sm66'; x = @('--as', 'phase6\cases\ms\as_pay_sm66.hlsl'); p = @('6', '35'); d = 'the same at Shader Model 6.6' },
        @{ f = 'ms_asqloop';    x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--indirect'); p = @('31', '6'); d = 'an indirect DispatchMesh of it' },
        @{ f = 'ms_asqloop';    x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--count', '--query', 'occ'); p = @('11'); d = 'a count buffer and an occlusion query' },
        @{ f = 'ms_asqloopbig'; x = @('--as', 'phase6\cases\ms\as_paybig.hlsl'); p = @('6', '36'); d = '81920 mesh groups in rounds' },
        # 0.116.0: a mesh shader declaring the payload and never reading it,
        # its stand-in that many dwords.
        @{ f = 'ms_asnopay';    x = @('--as', 'phase6\cases\ms\as_pay.hlsl'); p = @('2', '28', '35', '36'); d = 'a payload declared and never read' },
        @{ f = 'ms_asnopay';    x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--indirect'); p = @('31', '35'); d = 'an indirect DispatchMesh of it' },
        @{ f = 'ms_asnopayloop'; x = @('--as', 'phase6\cases\ms\as_pay.hlsl'); p = @('6', '35', '36'); d = 'its query in a loop' },
        # 0.117.0: beside a RayQuery pixel shader, the pixel split's passes
        # behind the shim's amplification shader, the key's group the mesh
        # group's place in the whole draw. Cells overlap across amplification
        # groups, so =38, the key's group the mesh group's id as without an
        # amplification shader, collides.
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl'); p = @('2', '28', '32', '33', '35', '36', '37', '38'); d = 'a RayQuery mesh shader behind an amplification shader beside a RayQuery pixel shader' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_ms_loop.hlsl'); p = @('6', '38'); d = 'the pixel shader''s query in a loop' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect'); p = @('31', '35', '38'); d = 'an indirect DispatchMesh of both' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--count'); p = @('11'); d = 'with a count buffer' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--query', 'stats'); p = @('25'); d = 'pipeline statistics around both' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--query', 'occ'); p = @('25'); d = 'an occlusion query around both' },
        @{ f = 'ms_asqpsloop';  x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl'); p = @('6', '30', '35', '38'); d = 'the mesh shader''s query in a loop' },
        @{ f = 'ms_asqpsloop';  x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect'); p = @('31', '6'); d = 'indirect, the mesh shader''s query in a loop' },
        # 0.118.0: a RayQuery amplification shader in front of a RayQuery mesh
        # shader: its A and query compute over its groups, its part B the
        # capture. =39 runs no A of it, =40 no query part of it; =34 its B
        # (the capture) never copies the base saved across its query back in.
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl'); p = @('39', '40', '34', '2', '28', '35', '36', '37'); d = 'a RayQuery amplification shader in front of a RayQuery mesh shader' },
        @{ f = 'ms_asq_sm66';   x = @('--as', 'phase6\cases\ms\as_rqpay_sm66.hlsl'); p = @('40', '35'); d = 'the same at Shader Model 6.6' },
        @{ f = 'ms_asqloop';    x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl'); p = @('6', '39', '40'); d = 'the mesh shader''s query in a loop' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--query', 'stats'); p = @('25', '40'); d = 'pipeline statistics around both' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--query', 'occ'); p = @('25'); d = 'an occlusion query around both' },
        # 0.119.0: its query in a loop: its A, Q and B compute in rounds at
        # submit, part F the capture, waited for. =6 no round after the first
        # (of it alone in front of ms_asq).
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl'); p = @('39', '40', '34', '6', '2', '28', '35', '36', '37'); d = 'a looping RayQuery amplification shader in front of a RayQuery mesh shader' },
        @{ f = 'ms_asq_sm66';   x = @('--as', 'phase6\cases\ms\as_rqpayloop_sm66.hlsl'); p = @('6', '40'); d = 'the same at Shader Model 6.6' },
        @{ f = 'ms_asqloop';    x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl'); p = @('6', '39', '28'); d = 'both queries in loops' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--query', 'stats'); p = @('25', '40'); d = 'pipeline statistics around both' },
        @{ f = 'ms_asqloop';    x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--query', 'occ'); p = @('25'); d = 'an occlusion query around both' },
        # 0.120.0: an indirect DispatchMesh of the pair: per command the
        # amplification stage's pending over the command's grid, its capture
        # made and waited for at submit, then the mesh stage's. =31 every
        # command reads command 0's grid, =11 the count buffer ignored.
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--indirect'); p = @('31', '39', '40', '34', '35', '36', '37', '2', '28'); d = 'an indirect DispatchMesh of a RayQuery amplification shader in front of a RayQuery mesh shader' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--count'); p = @('11'); d = 'the same with a count buffer' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--indirect'); p = @('31', '39', '40', '6', '34', '35', '2', '28'); d = 'its query in a loop' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--count'); p = @('11'); d = 'the same with a count buffer' },
        @{ f = 'ms_asq_sm66';   x = @('--as', 'phase6\cases\ms\as_rqpay_sm66.hlsl', '--indirect'); p = @('31'); d = 'at Shader Model 6.6' },
        @{ f = 'ms_asqloop';    x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--indirect'); p = @('31', '6'); d = 'both queries in loops' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--indirect', '--query', 'stats'); p = @('25'); d = 'pipeline statistics around it' },
        # 0.120.0: pstest --twice executes every list again: what the shim
        # reads at submit has to be read again from the same place. 0.114.0
        # read the second execution's grid from the capture's readback
        # (5316 pixels wrong); 0.118.0's record-time pair drew wrong 1 to 3
        # runs in 40.
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--indirect', '--twice'); p = @('31'); d = 'an amplification-fed indirect DispatchMesh, the list executed twice' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--twice'); p = @('40'); d = 'the RayQuery pair, the list executed twice' },
        @{ f = 'ms_asq';        x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--count', '--twice'); p = @('11'); d = 'the looping pair indirect, the list executed twice' },
        # 0.121.0: all three stages RayQuery ones: the amplification stage's
        # pending (its scratch u1, its capture u0), then the mesh stage (u1)
        # and the pixel stage (u0) as behind a plain amplification shader.
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl'); p = @('39', '40', '34', '2', '28', '32', '33', '35', '36', '37', '38'); d = 'a RayQuery amplification shader in front of a RayQuery mesh shader beside a RayQuery pixel shader' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl'); p = @('39', '40', '6', '34'); d = 'the amplification shader''s query in a loop' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_ms_loop.hlsl'); p = @('6', '40'); d = 'the pixel shader''s query in a loop' },
        @{ f = 'ms_asqpsloop';  x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--ps', 'phase6\cases\ms\ps_ms_loop.hlsl'); p = @('6', '39'); d = 'all three queries in loops' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_rqpay_sm66.hlsl', '--ps', 'phase6\cases\ms\ps_msq_sm66.hlsl'); p = @('40'); d = 'at Shader Model 6.6' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect'); p = @('31', '39', '40', '38'); d = 'an indirect DispatchMesh of all three' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--count'); p = @('11'); d = 'with a count buffer' },
        @{ f = 'ms_asqpsloop';  x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect'); p = @('31', '6'); d = 'indirect, both compute stages in loops' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--query', 'stats'); p = @('25'); d = 'pipeline statistics around all three' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--query', 'occ'); p = @('25'); d = 'an occlusion query around all three' },
        @{ f = 'ms_asqps';      x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect', '--twice'); p = @('40'); d = 'indirect, the list executed twice' },
        # 0.122.0: a RayQuery pixel shader behind an amplification shader, the
        # mesh shader not split (ms_asps: ms_asqps without its query). The
        # amplification shader, the application's or a RayQuery one's part B
        # (or F), puts its group and the mesh grid after the payload; the mesh
        # shader makes the key from them. =41 leaves the amplification group
        # out of the key, =42 the mesh group's place in its grid.
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl'); p = @('41', '42', '32', '33'); d = 'a RayQuery pixel shader behind an amplification shader' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_ms_loop.hlsl'); p = @('6', '41'); d = 'its query in a loop' },
        @{ f = 'ms_asps_sm66';  x = @('--as', 'phase6\cases\ms\as_pay_sm66.hlsl', '--ps', 'phase6\cases\ms\ps_msq_sm66.hlsl'); p = @('41'); d = 'at Shader Model 6.6' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect'); p = @('41'); d = 'an indirect DispatchMesh' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--count'); p = @('11'); d = 'with a count buffer' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--query', 'stats'); p = @('25'); d = 'pipeline statistics around it' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--query', 'occ'); p = @('25'); d = 'an occlusion query around it' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect', '--twice'); p = @('42'); d = 'indirect, the list executed twice' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_paycount.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--uavout'); p = @('27'); d = 'the amplification shader''s UAV write in the last pass alone' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl'); p = @('2', '28', '34', '41', '42'); d = 'a RayQuery amplification shader in front of a plain mesh shader beside a RayQuery pixel shader' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl'); p = @('6', '2', '28', '41'); d = 'the amplification shader''s query in a loop' },
        @{ f = 'ms_asps_sm66';  x = @('--as', 'phase6\cases\ms\as_rqpay_sm66.hlsl', '--ps', 'phase6\cases\ms\ps_msq_sm66.hlsl'); p = @('42'); d = 'at Shader Model 6.6' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect'); p = @('31', '41', '2'); d = 'indirect' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--count'); p = @('11'); d = 'with a count buffer' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_rqpayloop.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect'); p = @('31', '6'); d = 'indirect, the amplification shader''s query in a loop' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--query', 'stats'); p = @('25'); d = 'pipeline statistics around both' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_rqpay.hlsl', '--ps', 'phase6\cases\ms\ps_msq.hlsl', '--indirect', '--twice'); p = @('41'); d = 'indirect, the list executed twice' },
        # 0.123.0: an indirect DispatchMesh whose signature sets root
        # arguments, a RayQuery pixel shader behind the mesh shader.
        @{ f = 'ms_plain';      x = @('--ps', 'phase6\cases\ms\ps_msq_rootargs.hlsl', '--rootargs'); p = @('43', '44'); d = 'an indirect DispatchMesh whose signature sets root arguments' },
        @{ f = 'ms_plain';      x = @('--ps', 'phase6\cases\ms\ps_msq_rootargs.hlsl', '--rootargs', '--count'); p = @('11'); d = 'root arguments, a count buffer' },
        @{ f = 'ms_plain';      x = @('--ps', 'phase6\cases\ms\ps_msq_rootargs.hlsl', '--rootargs', '--twice'); p = @('44'); d = 'root arguments, the list executed twice' },
        @{ f = 'ms_asps';       x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--ps', 'phase6\cases\ms\ps_msq_rootargs.hlsl', '--rootargs'); p = @('44'); d = 'root arguments, behind an amplification shader' },
        # 0.124.0: root arguments for a RayQuery mesh or amplification
        # shader's split, captured with each command's group counts and set at
        # submit on its compute parts' bindings and its draws' graphics state.
        @{ f = 'ms_rq_rootargs';      x = @('--rootargs'); p = @('43', '44'); d = 'root arguments, a RayQuery mesh shader' },
        @{ f = 'ms_rq_rootargs';      x = @('--rootargs', '--count'); p = @('11'); d = 'root arguments, a RayQuery mesh shader, a count buffer' },
        @{ f = 'ms_rq_rootargs';      x = @('--rootargs', '--twice'); p = @('44'); d = 'root arguments, a RayQuery mesh shader, the list executed twice' },
        @{ f = 'ms_rq_rootargs_loop'; x = @('--rootargs'); p = @('43', '44'); d = 'root arguments, the mesh shader''s query in a loop' },
        @{ f = 'ms_rq_rootargs';      x = @('--ps', 'phase6\cases\ms\ps_msq_rootargs.hlsl', '--rootargs'); p = @('43', '44'); d = 'root arguments, beside a RayQuery pixel shader' },
        @{ f = 'ms_aspay';            x = @('--as', 'phase6\cases\ms\as_rq_rootargs.hlsl', '--rootargs'); p = @('43', '44'); d = 'root arguments, a RayQuery amplification shader' },
        @{ f = 'ms_aspay';            x = @('--as', 'phase6\cases\ms\as_rq_rootargs.hlsl', '--rootargs', '--count'); p = @('11'); d = 'root arguments, a RayQuery amplification shader, a count buffer' },
        @{ f = 'ms_asq_rootargs';     x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--rootargs'); p = @('43', '44'); d = 'root arguments, a RayQuery mesh shader behind an amplification shader, a part A of one block' },
        @{ f = 'ms_asq_rootargs';     x = @('--as', 'phase6\cases\ms\as_pay.hlsl', '--rootargs', '--twice'); p = @('44'); d = 'the same, the list executed twice' },
        @{ f = 'ms_asq_rootargs';     x = @('--as', 'phase6\cases\ms\as_rqpay_rootargs.hlsl', '--rootargs'); p = @('43', '44'); d = 'root arguments, both RayQuery ones' },
        @{ f = 'ms_asq_rootargs';     x = @('--as', 'phase6\cases\ms\as_rqpay_rootargs.hlsl', '--rootargs', '--count'); p = @('11'); d = 'root arguments, both RayQuery ones, a count buffer' })
    $k = 0
    $msCases = Select-Cases $msCases { param($c) (@($c.f) + $c.x) -join ' ' }
    foreach ($c in $msCases) {
        $k++
        $a = "ms_${k}_a.bin"; $b = "ms_${k}_b.bin"; $mlog = "ms_${k}.log"
        Remove-Item $a, "$a.q", "$a.u", $b, "$b.q", "$b.u", $mlog -ErrorAction SilentlyContinue
        $args6 = @('--ms', "phase6\cases\ms\$($c.f).hlsl") + $c.x
        & .\pstest.exe warp $a @args6 | Out-Null
        $env:DXR_TIER11_ASTIER10 = '1'
        $env:DXR_TIER11_LOG = $mlog
        & .\pstest.exe warp $b @args6 | Out-Null
        Remove-Item env:DXR_TIER11_LOG
        $diff = & .\pstest.exe diff $a $b 2>&1
        $split = (Test-Path $mlog) -and (Select-String -Path $mlog -Pattern 'RayQuery (mesh|pixel|amplification) shader SPLIT' -Quiet)
        $line = ($diff | Select-String 'pixels drawn').Line
        if ($diff -match 'query ') { $line += '; ' + ($diff | Select-String 'query ').Line }
        $name = (@($c.f) + $c.x) -join ' '
        if ($diff -match 'RESULT: MATCH' -and $split) { Write-Host "  $name (WARP through the shim) : PASS ($($c.d)): $line" }
        elseif (-not $split) { Write-Host "  $name (WARP through the shim) : FAIL, the shim did not split it"; $failed++ }
        else { Write-Host "  $name (WARP through the shim) : FAIL ($($c.d)): $line"; $failed++ }
        foreach ($p in $c.p) {
            $env:DXR_TIER11_SPLITPOISON = $p
            # A poison writes outputs no thread computed, and WARP's mesh
            # rasterizer sometimes faults on them (0.107.0: poison 29, 1 run
            # in 12 on 0.106.0 too): that run left no image, so it is run
            # again, up to 3 times.
            for ($t = 0; $t -lt 3; $t++) {
                Remove-Item $b, "$b.q", "$b.u" -ErrorAction SilentlyContinue
                & .\pstest.exe warp $b @args6 | Out-Null
                if (Test-Path $b) { break }
            }
            Remove-Item env:DXR_TIER11_SPLITPOISON
            $diff = & .\pstest.exe diff $a $b 2>&1
            if ($diff -match 'RESULT: DIVERGE') { Write-Host "  $name, DXR_TIER11_SPLITPOISON=${p}: diverges" }
            else { Write-Host "  POISON NOT SEEN: $name, DXR_TIER11_SPLITPOISON=$p"; $failed++ }
        }
        Remove-Item env:DXR_TIER11_ASTIER10
        Remove-Item $a, "$a.q", "$a.u", $b, "$b.q", "$b.u", $mlog -ErrorAction SilentlyContinue
    }
    if (-not $Match) {
    # Refused by name, shown reached: a mesh shader declaring no payload
    # behind an amplification shader, which D3D12 refuses too (0.116.0). The
    # next part of plan step 6 (a command whose root arguments change the
    # scene its query traces) is not reachable from pstest: its scene is a
    # root SRV no signature of it sets.
    foreach ($r in @(@{ x = @('--ms', 'phase6\cases\ms\ms_rq.hlsl', '--as', 'phase6\cases\ms\as_pay.hlsl');
                        w = 'declaring no payload behind an amplification shader' })) {
        $mlog = 'ms_refuse.log'
        Remove-Item $mlog -ErrorAction SilentlyContinue
        $env:DXR_TIER11_ASTIER10 = '1'
        $env:DXR_TIER11_LOG = $mlog
        & .\pstest.exe warp ms_refuse.bin @($r.x) 2>&1 | Out-Null
        Remove-Item env:DXR_TIER11_LOG
        Remove-Item env:DXR_TIER11_ASTIER10
        if ((Test-Path $mlog) -and (Select-String -Path $mlog -SimpleMatch $r.w -Quiet)) { Write-Host "  refused by name: $($r.w)" }
        else { Write-Host "  REFUSAL NOT LOGGED: $($r.w)"; $failed++ }
        Remove-Item $mlog, ms_refuse.bin, ms_refuse.bin.q, ms_refuse.bin.u -ErrorAction SilentlyContinue
    }
    } # -Match
    } # section ms
    $env:DXR_TIER11 = ''
}
} # sections ps and ms

Write-Host ''
if ($Only.Count -or $Match) {
    Write-Host "PARTIAL RUN, NOT THE SUITE: sections $(if ($Only.Count) { $Only -join ', ' } else { 'all' })$(if ($Match) { ", cases matching '$Match'" })."
}
if ($failed -eq 0) {
    Write-Host 'DISPATCH PATH: RayQuery compute shaders run on the 1070 and match WARP.'
} else {
    Write-Host "DISPATCH PATH: $failed check(s) failed."
}
Pop-Location
exit $failed
