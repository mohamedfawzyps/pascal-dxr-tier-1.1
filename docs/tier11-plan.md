# Finishing Tier 1.1: the plan

Written 2026-09-26, after 0.63.0. Replaces the order in CLAUDE.md for Tier 1.1.

## Why this exists

Tier 1.1 was worked from the project brief and from refusals the test
harness hit, not from the spec's definition. That drifted: item a of the
brief (`GeometryIndex()`) took 20 versions of edge cases Escher never hits,
while one spec item was never tracked at all. From here, work follows the
spec's list only.

## Definition of done

The spec (`DirectX-Specs/d3d/Raytracing.md`, `D3D12_RAYTRACING_TIER_1_1`)
defines Tier 1.1 as seven additions. Tier 1.1 is finished when each one
works on the GTX 1070 and matches WARP in a test that has been shown able
to fail. Anything that cannot be done has to be shown impossible in DXR 1.0
terms, not assumed.

| # | Spec item | Status after 0.63.0 |
|---|---|---|
| 1 | `DispatchRays` through `ExecuteIndirect` | Done |
| 2 | `AddToStateObject` | Done |
| 3 | RayQuery in any shader stage | Compute only; steps 3 to 7 |
| 4 | `GeometryIndex()` | Done |
| 5 | `RAY_FLAG_SKIP_TRIANGLES`, `SKIP_PROCEDURAL_PRIMITIVES` | Native on the 1070 (Phase 4) |
| 6 | `D3D12_RAYTRACING_PIPELINE_CONFIG1` flags | Done, 0.64.0 (the 1070 rejects it; `proxy/pipe_flags`) |
| 7 | Extra vertex formats for builds | Done, 0.64.0 (measured native) |

## Rules against drift

- Work only on the next step below. Do not go back into a finished item.
- A new edge case found in a finished item goes on the limits list at the
  end, and waits.
- Each step opens with a probe: one cheap measurement that decides the
  design. Never a design first.
- Tests per step: the targeted case, and a poison showing it can fail. The
  full gitest matrix only when a step touches the variant; the three-form
  matrix only at close-out.
- Each report says which spec item moved, and what is left of it.

## Steps

### 1. Spec item 7: vertex formats (1 version) - DONE 0.64.0, native

Tier 1.1 adds `R16G16B16A16_UNORM`, `R16G16_UNORM`, `R10G10B10A2_UNORM`,
`R8G8B8A8_UNORM`, `R8G8_UNORM`, `R8G8B8A8_SNORM` and `R8G8_SNORM` as vertex
position formats for bottom-level builds.

- Probe: build one BLAS per format on the 1070 and on WARP, trace, compare.
- If the 1070 accepts them and matches: nothing to build; add the test.
- If not: at `BuildRaytracingAccelerationStructure` and the prebuild query,
  convert the positions on the GPU to `R32G32B32_FLOAT` (a compute pass, by
  address, honouring stride and index buffers), into a shim buffer kept
  alive for updates, and build from that. D3D's UNORM/SNORM conversion rules
  are exact in float32; WARP is the oracle.

### 2. Spec item 6: `PIPELINE_CONFIG1` skip flags (1 version) - DONE 0.64.0

Note for step 4: RayQuery lowered inside a DXR shader becomes a TraceRay,
which must NOT get the pipeline flags (they apply to TraceRay, not to
RayQuery): lower after `pipe_flags`, or leave the generated calls alone.

The spec: the pipeline flags behave like OR'ing the ray flags into every
`TraceRay`, except they do not show up in `RayFlags()`.

- Probe: does the 1070 carry an undefined ray flag bit through to
  `RayFlags()` in a hit shader? That decides how `RayFlags()` is corrected.
- Build: rewrite every `TraceRay` in the pipeline's libraries to OR the
  flag; where a library reads `RayFlags()`, correct what it sees (by the
  probe's answer). Strip `CONFIG1` to `CONFIG` for the driver.
- Test: a mixed scene with the pipeline flag set, and a shader reading
  `RayFlags()`, against WARP.

### 3. Spec item 3, compute gaps (3 to 4 versions)

Every refusal left in the rewriter for a compute shader, listed from the
code (`rq_analyze.cpp`, `rq_lower.cpp`) on 2026-09-26, not from memory:

- a. The CFG model follows `switch` edges (55 of 125 Unreal shaders have
  one). Refused as "Proceed calls but no loop" when the loop runs through
  one. DONE 0.65.0 (`rayquery_switch.hlsl`).
- b. A 6.6 resource array at a dynamic index, and FOUND WHILE DOING IT, a
  6.6 array at a CONSTANT index bound element 0, silently. DONE 0.65.0.
- c. Committed state read inside the Proceed loop (comparing a candidate's
  t with the committed one is a common alpha idiom). Track the committed
  hit in the payload from the any-hit; opaque commits need care. DONE
  0.66.0: traced forced non-opaque, the any-hit applying opacity from a
  third record word (`rayquery_committed*.hlsl`).
- d. A value defined in the loop and used after it: carry it OUT through
  the payload, as values already travel in. DONE 0.65.0, with loop-carried
  state (header phis) too (`rayquery_carryout.hlsl`).
- e. A `break` or `return` out of the loop body, and a loop with several
  exits. DONE 0.72.0: an exit ends the search as `Abort()` does and stores
  its id; the raygen branches on it after `TraceRay`. Top-tested loops (the
  `Proceed()` in the header) are recognised; a procedural body reports an
  exit as a hit of kind 127 - k. Found doing it, fixed: traversal began at
  `TraceRayInline`, before code between it and the first `Proceed()`. Left of
  it on the limits list: a candidate read after the loop where both ways out
  meet (refused by name), and loop state or carried values in a body that is
  also an intersection shader (refused, as before).
- f. One query traced twice (`TraceRayInline` again on the same object).
  DONE 0.73.0: a search per trace (reaching definitions), lowered as
  several queries are; traces a branch chooses between are one search,
  their ray merged by phis where it starts. Left of it on the limits list: a
  different acceleration structure on each arm, and such a search into a
  top-tested loop.
- g. `Proceed()` called without a loop, more than once. DONE 0.74.0: the
  calls are a virtual loop, the any-hit counting candidates and ending the
  search after the last call's body. Found doing it, fixed: a query never
  asked to `Proceed()` was traced as if it had searched (14450 rays). Left
  of it on the limits list: a call nested in the body of the one before, a
  write between two calls that a later body may read, a body with more than
  one way out, and a chain in a query serving procedural primitives.
- h. General writes in the loop body (only counter appends lower today),
  and appends together with `Abort()` or an intersection shader. RayQuery's
  candidate order is itself implementation-defined, so the question is the
  count, which `NO_DUPLICATE_ANYHIT_INVOCATION` already fixes. DONE 0.67.0
  for any-hit bodies, with `Abort()` made exact (it ends the search, or with
  committed state read, rejects every later candidate, opaque ones too).
  Found doing it: 124 and 128 byte payloads break the 1070's driver; the
  lowering pads both to 132. A write in a body that becomes an intersection
  shader: DONE 0.68.0 (the spec, read again: with the no-duplicate flag the
  proxy sets, no redundant intersection invocations). LEFT: `Abort()` in a
  procedural body, where traversal continues (legal where a commit uses the
  committed t only as "nearer than it", not in general:
  `rayquery_proc_abort.hlsl`), and a write beside it, refused by name.
  Found starting it, fixed in 0.69.0: a query was lowered as if the scene
  held only the kind of geometry it commits (procedural queries lost
  triangle candidates and opaque triangle commits, triangle queries lost box
  candidates). LEFT also: `Abort()` reached by a candidate of the kind a
  query does not commit (refused by name in a procedural query). Found next,
  fixed in 0.70.0: `CandidateProceduralPrimitiveNonOpaque()` was folded to
  true. Exact `Abort()` here: DONE 0.71.0 (tracked procedural: forced
  non-opaque trace, a procedural any-hit recording commits, the abort
  reported as a hit of kind 127 that ends the search). STEP 3 h DONE; left
  of it on the limits list: a procedural query with `Abort()` and ray flags
  computed at run time (refused by name).
- i. `Abort()` outside the loop. DONE 0.75.0: before the search it makes
  the search empty (instance mask 0 when the raygen's flag is set), after it
  changes nothing. Left of it on the limits list: an `Abort()` between two
  `Proceed()` calls without a loop.
- j. More than 16 carried values, and carried values of other types. DONE
  0.76.0: the cap is 2024 values (a payload of at most 8192 bytes, the
  largest the 1070 was measured right at); `half`, `i16`, `i64` and `double`
  travel in 32-bit fields. Found doing it, fixed: a top-tested loop whose
  state leaves it was not lowered (a GEP defined twice).
- k. Several queries where one needs an intersection shader: give each
  query its own hit group offset, so no query id has to travel in a payload.
  DONE 0.77.0: each query its own hit shaders, its TraceRay passing its
  query id as the ray contribution, drawn in the shim's own record layout.
  Found doing it, fixed: the own layout of a tracked procedural query never
  built, and own-layout records assumed one contribution per instance. Left
  of it on the limits list: more than 15 such queries, and such a shader
  whose scene is not resolved.
- l. A query used inside another query's loop (nested), and a dynamically
  indexed resource inside the loop. The resource: DONE 0.78.0 (the index
  rebuilt or carried like any value, the handle rebuilt from it; a handle
  made in the loop body turned into its library form, which at 6.6 had
  failed at the assembler). The nested query: DONE 0.79.0, the outer query
  STEPPED by a pre-pass: its loop kept in the raygen, each `Proceed()` a
  search by a fresh query for the nearest non-opaque candidate past the last
  (front to back, a legal RayQuery order), a closer opaque hit committed
  without the body. Covers a query retraced inside its own loop too. Found
  doing it, fixed: a loop was taken for a query's Proceed loop because its
  latch held a `Proceed()`, without its branch testing it. STEP 3 DONE; left
  of it on the limits list: a stepped body that acts for a procedural
  candidate.

### 4. Spec item 3, RayQuery in raygen, closest-hit and miss (2 to 3 versions)

- a. The rewriter half for a raygen: DONE 0.80.0. Probe: a run-time
  TraceRay miss index works on WARP and the 1070. The raygen is presented to
  the compute lowering as a compute shader, and the application's library
  stripped of it.
- b. The proxy half: DONE 0.81.0 (`proxy/rg_query`). The state object (the
  two libraries, the shim's hit groups and miss, the raygen's local root
  signature extended with the scene copy and the miss index), and at
  DispatchRays the shim's tables, copied on the GPU: the application's
  records unchanged, then the shim's miss and block, reached through a scene
  copy whose contributions point at it. `gitest --rgquery`, two poisons.
  Found doing it, fixed: a resource record type holding a comma.
- c. Closest-hit and miss: DONE 0.82.0. Hosted like a raygen and given
  their own signature back; recursion depth grows by 1; hosted shaders share
  one shim block, their arguments written into every record of their units
  by a GPU pass (`proxy/rg_table.hlsl`). `gitest --chquery`.
- d. Collections and export lists: DONE 0.83.0. A shader's query slot and
  the pipeline's slot count are read at run time, so a collection is lowered
  before its pipeline exists; a linked collection built with other configs
  is built again with the pipeline's (D3D12 refuses a mismatch). `gitest
  --collections`, `--grow`, `--rgsplit`. STEP 4 DONE.

These can call `TraceRay`, so the lowering is the compute one, in place.
The generated hit groups are added to the application's state object; the
shader tables are the shim's copies (the variant machinery already builds
them); the query traces a scene copy whose contributions point at the
shim's block of records; recursion depth grows by 1 where a closest-hit or
miss queries.

### 5. Spec item 3, compute beside groupshared, barriers, wave ops (3 to 4 versions)

Split the shader at the query: compute pass A up to the query (writes the
ray and live values, and groupshared per group), `DispatchRays` for the
query, compute pass B from the query on (reloads them). Groups and waves
keep their layout in A and B. Probe first: split one real Unreal-shaped
shader by hand, check against WARP.

- Probe DONE (2026-11-24): `phase5/cases/split/gs_orig.hlsl` (a groupshared
  jitter exchanged across a barrier before the query, the hit distance
  shared through groupshared across a barrier after it, a wave op) against
  its hand split `gs_a` / `gs_q` / `gs_b`, run in turn by `raytest --split`
  with a scratch buffer at u1: 14500 of 65536 rays hit on both, 0
  mismatches; the chain without A diverges. The query part is an ordinary
  RayQuery compute shader, which the shim lowers as it is, so the split
  needs no new lowering. (Found writing it: `frac(sin(x) * 43758)` is not a
  usable test input, the WARP and NVIDIA `sin` differ enough to move rays.)
- Design it decides: the rewriter splits the compute shader into A, Q and
  B, three compute shaders. A runs the original up to the query and stores
  every value live past it, an alive flag per thread, and any groupshared
  array a later read can see (copied out per group after a barrier); Q is
  the query region alone, reading its inputs and writing its results; B
  restores groupshared (copy in, barrier), skips threads not alive, and
  runs from the query's exit. The proxy turns the application's Dispatch
  into A, Q (lowered, through `DispatchRays`) and B with UAV barriers
  between, the scratch bound through the application's root signature
  extended by one root UAV (the bindings replayed onto it). First version:
  a query outside any loop, its region single-entry and single-exit.
- a. First version DONE 0.84.0. `split.py` / `split.cpp`, byte-identical:
  the region runs from the first query op to the nearest block that
  post-dominates every query op. Handles, cbuffer reads, thread and group
  ids and groupshared addresses are rebuilt in a later part; every other
  scalar is stored (one dword, two for i64 and double). A groupshared array
  of i32 or float that A writes and B reads is saved per group. An early
  return before the query joins A's barrier and leaves the alive flag 0.
  Each part drops the resource records it makes no handle for (lowered
  into a library, an unused one is an unused global the validator
  refuses). The proxy (`rq_pipeline`, `DispatchSplit`) writes the group
  counts into the scratch buffer's header (`WriteBufferImmediate`), then
  runs A, the lowered Q and B, with UAV barriers between; a Q deferred to
  submit (its scene not read yet) puts B in the segment after it. Seven
  dispatch cases (6.5 and 6.6; opaque and alpha-tested; groupshared saved;
  deferred; mixed; four geometries) match WARP; two poisons diverge.
- b. An indirect dispatch of a split pipeline: DONE 0.85.0, A, Q and B all
  issued at submit once the group counts are read back. A path around the
  query that joins it at P (`if (c) { query }`): DONE 0.85.0, through a
  block of A storing alive 2 and P's phi values for that edge.
- c. Other shapes crossing: DONE 0.86.0. DXC leaves groupshared and local
  arrays one-dimensional arrays of scalars (measured,
  `split_shapes_ref.hlsl`); every scalar element type is saved, local
  arrays carried per thread (made again, filled, copied out by A and by Q).
- d. A path around the query joining past P: DONE 0.87.0, through a block
  of A storing alive 3 + k; B switches on the flag and resumes at that
  block, through a stand-in for the A block in its phis.
- e. A query inside a loop: DONE 0.88.0. Rounds of A, Q, B at submit until
  no thread goes round (a flag read back per round); A resumes threads at
  the loop header from B's back edges, values from before the loop through
  phis at the header.
- f. A barrier or wave op inside the query region. First half DONE 0.89.0:
  between the query's ops, outside its Proceed body, the trace moved down
  and the committed reads up (`_tighten`). Second half DONE 0.90.0: inside
  the Proceed body, the query stepped with its loop de-rotated first (one
  search at a header of its own), the body in compute one candidate a
  round through 0.88.0's loop split. STEP 5 DONE.

### 6. Spec item 3, pixel, vertex, mesh, amplification (4 or more versions)

Same split, across a draw: a first pass of the draw writes each
invocation's ray and live values (colour and depth writes and UAVs off), a
`DispatchRays` runs the queries, the real draw reads the results. The hard
parts: a key per invocation that is the same in both passes, overdraw,
helper lanes. Probe first on one pixel shader; decide per stage.

- Probe DONE (2026-11-28): `phase6/pstest.cpp` (`build_phase6.bat`). One
  draw of three triangles (overdraw passing the depth test, and a triangle
  behind drawn last), a pixel shader whose ray depends on the pixel and
  `SV_PrimitiveID`. WARP runs it natively; on the 1070 the hand split runs
  pass 1 (the part before the query, colour and depth writes off, each
  invocation a node {x, y, primitive, ray} in a per-pixel linked list:
  an atomic counter, list heads, a node pool), Q (an ordinary RayQuery
  compute shader over the nodes, lowered by the shim), pass 2 (the real
  draw, its node found by key). 10478 pixels drawn, 0 differ; a key that
  ignores the primitive differs at 2060. The same split on WARP matches
  too. Measured on the way: the 1070 reports `MeshShaderTier` 0 (WARP 1).
  And a gap: `CreateGraphicsPipelineState` forwards without looking, so a
  RayQuery pixel shader on the 1070 fails with E_INVALIDARG and the log
  says nothing (the stream form `CreatePipelineState` does detect).
- Design it decides, per stage:
  - **Pixel.** Split as in step 5: A, Q (a compute shader over the nodes),
    B. Pass 1 is the application's draw with the A part, colour and depth
    writes off and the depth test OFF (a pixel shader writing UAVs runs
    late-z, every fragment, so pass 1 runs exactly those; one without runs
    a superset, harmless). Pass 2 is the draw as recorded, with B. The
    key is (x, y, sample index when the shader runs per sample, primitive,
    instance): `SV_PrimitiveID` restarts every instance, so the shim adds a
    `nointerpolation` instance id output to the stage before the pixel
    shader. Helper lanes write nothing to a UAV, yet B's derivatives need
    their values: in pass 1 each live lane also writes the node of each
    helper in its quad (`QuadReadAcross*` of the helper's A values,
    `IsHelperLane()`, A compiled at 6.6). Pool size: the counter is read
    back at submit, and a draw that overflowed runs again with a larger
    pool (the step 5 rounds). The draw's whole state (targets, viewports,
    blend, stencil, the vertex stage) is replayed for pass 2 as the
    indirect split already replays graphics state.
  - **Vertex.** Same split, key (`SV_VertexID`, `SV_InstanceID`), nodes
    in a table hashed by key, sized from the draw's index and instance
    counts. Pass 1 is the draw with the A vertex shader, no pixel shader,
    point topology over the same vertices (every index once or more; a
    vertex shader may already run more than once per vertex, so a repeat
    is legal). The later stages (hull, domain, geometry) run in pass 2
    only.
  - **Mesh and amplification.** Their inputs are group and thread ids,
    the amplification payload and resources, so A runs as a COMPUTE
    shader over the same groups (numthreads kept, so groupshared and wave
    ops stay as step 5 has them), then Q, then the application's
    `DispatchMesh` with B; an amplification shader's payload crosses as
    a value. Not reachable on the 1070 (tier 0: no application can create
    a mesh pipeline there); reachable on a Turing GTX 16 card (mesh tier 1,
    ray tracing tier 1.0). Tested on WARP, which has both, through a knob
    making the shim split there (to be added): no Tier 1.0 card here has
    mesh shaders.
  - Order: pixel (with detection on `CreateGraphicsPipelineState` first),
    then vertex, then mesh and amplification.
- a. Pixel, first version DONE 0.91.0: detection on
  `CreateGraphicsPipelineState`; the split's pixel mode (A and B pixel
  shaders, Q a compute shader over the nodes, `SV_PrimitiveID` added when
  not read, inputs and pure arithmetic on them made again in B); pass 0
  counting the invocations (A in a count mode), pass 1, Q and pass 2 at
  submit. Helper lanes: what B makes again they compute; a derivative of a
  carried value is refused by name (the quad route above is its fix). Five
  cases match WARP on the 1070, two poisons diverge. Left for step 6 b, in
  order: instanced draws (the instance id from the stage before), indirect
  draws, a derivative of a carried value (helper nodes), a query in a loop
  of a pixel shader (the rounds of 0.88.0 over passes), an output before the
  query, the stream form `CreatePipelineState`, geometry and tessellation
  stages, a pixel shader without `SV_Position`.
- b. Instanced draws DONE 0.92.0: the vertex shader of the shim's passes
  rewritten to write its `SV_InstanceID` to a nointerpolation
  `DXR_TIER11_INSTANCE` past its outputs, the key six dwords with the
  instance. `ps_inst` instanced matches WARP, poison 9 (no instance in the
  key) diverges. Next: indirect draws.
- b. Indirect draws DONE 0.93.0: pass 0 the application's
  `ExecuteIndirect` whole, passes 1 and 2 one command at a time with its
  index at pool header dword 24 (read by an atomic: a plain load in part B
  read it stale on the 1070), the key seven dwords with the draw; a count
  buffer read by an `ExecuteIndirect` of the shim's own. Refused by name: a
  signature setting root arguments (the query part would need them per
  command). Next: a derivative of a carried value (helper nodes).
- b. A derivative of a carried value DONE 0.94.0: helper nodes, every lane
  writing its quad neighbours' nodes at A's join from `QuadReadAcross*` of
  their words (no `IsHelperLane` needed: a live neighbour's node is written
  twice, the same). The draw's index became a root constant (an atomic
  returns nothing defined in a helper lane). Next: a query in a loop of a
  pixel shader.
- b. A query in a loop of a pixel shader DONE 0.95.0: rounds of A, Q and B
  over the draw at submit (A finding its node by key after round 0), the
  outputs deferred to the node and written by a last pass, part F, on the
  application's state, so the output merger sees them in primitive order.
  Next: an output before the query.
- b. An output before the query DONE 0.96.0: A's outputs to node words, B
  writing them first thing (F in a loop). DXC never emits the shape (it
  merges returns into one exit after the query), so the cases are DXIL made
  by hand. Next: the stream form `CreatePipelineState`.
- b. The stream form DONE 0.97.0: every pass from a copy of the
  application's stream, shaders and root signature replaced, blend and
  depth state off for the passes that test nothing (appended where the
  stream leaves them at their defaults). Next: geometry and tessellation
  stages.
- b. A geometry shader DONE 0.98.0: rewritten to write the key (instance,
  input primitive, GS instance and emit) before every emit; the leading
  vertex of strip triangle i is vertex i (measured), so the key is exact.
  The 1070 has no barycentrics. Next: tessellation, whose triangles share
  their patch's id: the domain shader's domain location, through a
  geometry shader the shim adds, is the measured route to weigh first.
- b. Tessellation DONE 0.99.0: the key adds the primitive's domain points,
  the domain shader writing its own, the application's geometry shader or a
  pass-through the shim adds writing the key; triangles, isolines and
  points. WARP draws isolines wrongly, so those are checked by replay (the
  1070's own query-free image, the query run on WARP per pixel). Next, by
  the order above: vertex (written "mesh and amplification" in 0.99.0, which
  skipped it).
- c. Vertex DONE 0.100.0: the pixel split's nodes keyed by vertex, instance
  and draw; passes before the query draw part A alone as points; pass 0's
  count is the draw's `IAVertices` (the 1070 ran 1216 invocations for 578
  vertices, so a count of invocations bounds nothing). Refused by name: a
  RayQuery vertex shader beside a RayQuery pixel shader, and one with stream
  output (designed, untested). Next: those two, then mesh and amplification
  (the 1070's `MeshShaderTier` is 0; tested on WARP through a knob).
- c. Vertex beside a RayQuery pixel shader DONE 0.101.0: the vertex stage's
  split, its pool at u1, then the pixel split of the draw with part B as its
  vertex shader; the pixel stage's pass 0 drawn by the vertex stage's last
  list at submit, an indirect draw's commands one by one. Next: a vertex
  shader with stream output, then mesh and amplification.
- c. Stream output DONE 0.102.0, a RayQuery vertex shader's and a RayQuery
  pixel shader's draw: written by the last pass, the others with the
  targets unbound; a draw with no pixel invocation runs. Behind tessellation
  the pass-through geometry shader emits in the order the device hands it
  (the 1070 rotates triangles by one, measured per device), which also fixes
  flat attributes there (wrong since 0.99.0). Refused by name: an
  application geometry shader rasterizing a stream other than 0, with stream
  output. Next, found doing it and not yet measured: a query begun before a
  split draw and ended after it, and an application geometry shader writing
  UAVs behind a RayQuery pixel shader (run once a pass); then mesh and
  amplification.
- c. Queries and stage side effects DONE 0.103.0: an application query open
  across a split ended and begun again around the shim's work (the
  segment's Close had failed; Unreal opens one around every list in a build
  with stats), the last pass counted in a part, the parts added when it is
  resolved; a geometry or hull shader's UAV writes left out of the passes
  before the last. Named, not measured: a lowered compute dispatch's CS
  invocations in a pipeline statistics query. Next: mesh and amplification.
- d. Mesh, first version DONE 0.104.0: split as a compute shader (A and Q
  compute over the same groups, B the mesh shader again), run at
  DispatchMesh before the application's own with B; SetMeshOutputCounts in
  the query region moved to its exit. Tested on WARP through
  DXR_TIER11_ASTIER10 (environment only). Next, in order: a mesh output
  before the query, the query in a loop, an indirect DispatchMesh, a
  RayQuery pixel shader behind a mesh shader, an amplification shader.
- d. Mesh outputs before the query DONE 0.105.0: moved to the query's exit,
  as they are or under a flag from an if-then arm. Refused by name: an
  if-else's or any other path's. Next: the query in a loop, an indirect
  DispatchMesh, a RayQuery pixel shader behind a mesh shader, an
  amplification shader.
- d. Mesh query in a loop DONE 0.106.0: A, Q and B in compute, in rounds at
  submit; every mesh op logged in the thread's record; part F, the mesh
  shader, runs them (SetMeshOutputCounts first by every thread, its counts
  through groupshared memory). Refused by name: an output inside a loop. The
  log also serves 0.105.0's if-else refusal. Next: an indirect DispatchMesh,
  a RayQuery pixel shader behind a mesh shader, an amplification shader.
- d. Indirect DispatchMesh DONE 0.107.0: each command's groups captured by
  replaying it alone with a capture mesh shader, a count buffer by the shim's
  own ExecuteIndirect; each command split at submit (rounds and F in a loop;
  A, the query, B without). Refused by name: a signature setting root
  arguments. Next: a RayQuery pixel shader behind a mesh shader, an
  amplification shader.
- d. RayQuery pixel shader behind a mesh shader DONE 0.108.0: the mesh shader
  rewritten to write a per-primitive key (group, primitive index) beside each
  EmitIndices, read as behind a geometry shader; the passes DispatchMesh
  calls, direct or indirect. Refused by name: a mesh shader emitting no
  indices, a RayQuery mesh shader with a RayQuery pixel shader. Next: those
  two together, then an amplification shader.
- d. RayQuery mesh shader beside a RayQuery pixel shader DONE 0.109.0: the
  mesh stage's split (scratch at u1) and the pixel split over its part B (or
  F), both at submit, the mesh stage's last list drawing the pixel stage's
  pass 0. Next: an amplification shader.
- d. RayQuery amplification shader DONE 0.110.0: split as a mesh shader is,
  B the amplification shader again; a groupshared struct (its payload) saved
  a field at a time. Next, in order: its query in a loop (DispatchMesh logged
  for a part F), a RayQuery mesh shader behind an amplification shader (the
  payload crossing), a RayQuery amplification shader with a RayQuery mesh or
  pixel shader, a RayQuery pixel shader behind an amplification shader.
- d. Amplification shader's query in a loop DONE 0.111.0: rounds of A, Q and B
  in compute, DispatchMesh logged, part F copying the payload back in and
  calling it. Next: a RayQuery mesh shader behind an amplification shader
  (the payload crossing), then the two-stage combinations with it.
- d. RayQuery mesh shader behind an amplification shader DONE 0.113.0: the
  amplification shader captured in compute, tables of mesh groups and
  payloads at submit, B behind the shim's replaying amplification shader.
  Next: its indirect DispatchMesh, its query in a loop, beside a RayQuery
  pixel shader, then the other two-stage combinations.
- d. Its indirect DispatchMesh DONE 0.114.0: each command's amplification
  grid captured, the amplification shader's capture run at submit over it.
  Next: its query in a loop, no payload read, beside a RayQuery pixel
  shader, then the other two-stage combinations.
- d. Its query in a loop DONE 0.115.0: the rounds of A, Q and B over the
  mesh groups, F behind the replay. Next: no payload read, beside a
  RayQuery pixel shader, then the other two-stage combinations.
- d. A payload declared and never read DONE 0.116.0: a stand-in type of its
  declared size (none declared, D3D12 refuses the pipeline). Next: beside a
  RayQuery pixel shader, then the other two-stage combinations.
- d. Beside a RayQuery pixel shader DONE 0.117.0: the pixel split's passes
  behind the shim's amplification shader, the key's group the mesh group's
  place in the draw. Next: a RayQuery amplification shader with a RayQuery
  mesh or pixel shader, then a RayQuery pixel shader behind an
  amplification shader.
- d. RayQuery amplification shader in front of a RayQuery mesh shader DONE
  0.118.0: the amplification shader's split (scratch at u1) with its part B
  as the capture, then the mesh split as behind a plain one. Next, refused
  by name: its query in a loop, the pair indirect, a RayQuery amplification
  shader beside a RayQuery pixel shader; then a RayQuery pixel shader behind
  an amplification shader.
- d. Its query in a loop DONE 0.119.0: the amplification stage a looping
  split of its own, rounds at submit, part F the capture. Next, refused by
  name: the pair indirect, a RayQuery amplification shader beside a
  RayQuery pixel shader; then a RayQuery pixel shader behind an
  amplification shader.
- d. The pair indirect DONE 0.120.0: the amplification stage a pending of
  its own per command (and for a direct pair too), its capture made at
  submit. Fixed on the way: two wrong results on a list executed twice
  (`pstest --twice`). Next, refused by name: a RayQuery amplification shader
  beside a RayQuery pixel shader; then a RayQuery pixel shader behind an
  amplification shader.
- d. A RayQuery amplification shader beside a RayQuery pixel shader DONE
  0.121.0, with a RayQuery mesh shader between them: the amplification
  stage's pending, then the mesh and pixel stages as behind a plain
  amplification shader. Next, refused by name: a RayQuery pixel shader
  behind an amplification shader, the mesh shader unsplit (the amplification
  shader a RayQuery one or not).
- d. A RayQuery pixel shader behind an amplification shader, the mesh
  shader not split, DONE 0.122.0 (the amplification shader a RayQuery one
  or not): the amplification shader puts its group and grid after the
  payload, the mesh shader makes the key from them. Next, refused by name,
  the rest of step 6: an indirect signature that sets root arguments (draws and DispatchMesh), a mesh output before its query on an if-else path, a mesh output inside a loop of a mesh shader whose query is in a loop, an amplification shader with more than one DispatchMesh site, and RayQuery in a geometry, hull or domain shader.
- An indirect draw whose signature sets root arguments, DONE 0.123.0
  (draws and DispatchMesh, a RayQuery pixel shader, beside a RayQuery
  vertex shader too): each command a draw of its own, its root arguments
  captured and set on the query part's bindings at submit. Next, refused by
  name, the rest of step 6: a root-argument signature for a RayQuery mesh or amplification shader's split, a command whose root arguments change the scene its query traces, a mesh output before its query on an if-else path, a mesh output inside a loop of a mesh shader whose query is in a loop, an amplification shader with more than one DispatchMesh site, and RayQuery in a geometry, hull or domain shader.
- Root arguments for a RayQuery mesh or amplification shader's split, DONE
  0.124.0: the capture counts each command's groups too; its arguments set
  on its compute parts' bindings and its split's own draws at submit. Next,
  refused by name, the rest of step 6: a command whose root arguments change the scene its query traces, a mesh output before its query on an if-else path, a mesh output inside a loop of a mesh shader whose query is in a loop, an amplification shader with more than one DispatchMesh site, and RayQuery in a geometry, hull or domain shader.
- 0.112.0, not a plan step: a RayQuery DXR shader's dispatch (step 4) on a
  GPU-written scene not read yet is deferred to submit instead of refused
  (the intermittent gitest --gpuinst failure).

### 7. Spec item 3, RayQuery in any-hit, intersection, callable

These cannot call `TraceRay` in DXR 1.0, and no lowering is known. A
research step with a gate: find a route that is exact, or write down why
none exists.

### 8. Close-out

Three-form matrix, dispatch suite, an Escher run. Then the limits list:

- an application local root signature already at 192 dwords (global root
  signature route);
- a descriptor table needed while a 1,000,000-descriptor heap is bound;
- a scene not resolved through the root signature;
- a build older than the last 8 kept;
- a procedural query with `Abort()` and ray flags computed at run time
  (0.71.0);
- a candidate read after the Proceed loop where both ways out meet (0.72.0);
- loop state, or values carried out, in a body that is also an
  intersection shader, which has no payload (0.69.0; a per-ray scratch UAV
  would be the route);
- a query traced on either arm of a branch against a different acceleration
  structure on each (a phi of resource handles), or into a top-tested loop
  (0.73.0);
- `Proceed()` without a loop: a call nested in the body of the one before, a
  write between two calls that a later body may read, a body with more than
  one way out, a chain in a query serving procedural primitives (0.74.0);
- an `Abort()` between two `Proceed()` calls without a loop (0.75.0);
- several queries where one needs an intersection shader: more than 15 of
  them (one scene copy holds 15 ray contributions), or a scene not resolved
  through the root signature (the application's record layout has no room
  for records per query) (0.77.0);
- a query with another query inside its loop (or retraced inside it) whose
  body does something for a procedural candidate: the stepped search records
  triangles only, recording a box needing loop state in an intersection
  shader (0.79.0);
- a query in an application's raygen, closest-hit or miss (0.81.0,
  0.82.0): whose scene is picked per ray among several (a key table's
  capacity would have to be fixed when the application creates its state
  object), or is in a local root signature, or is not read from its latest
  build at the dispatch (not deferred to submit); a miss or hit table of
  stride 0; a library with its own subobjects, or a shader associated by
  name with a library's subobject; a shader config not at state object
  scope; GeometryIndex() in the same pipeline; more than 15 query slots in
  one pipeline; a closest-hit or miss query in a pipeline already at
  recursion depth 31; (0.83.0) a collection with RayQuery shaders linked
  through an export list, a closest-hit with RayQuery in a collection
  holding no hit group that imports it, GeometryIndex() in a DXR shader that
  uses RayQuery;
- a split pipeline (0.84.0) whose scratch buffer would pass 4 GB, or whose
  root signature is at 63 or 64 dwords (no room for the scratch buffer's
  root UAV).

## Size

About 13 to 16 versions, most of it in steps 5 and 6. Steps 1 and 2 are
small and close two of the seven spec items.
