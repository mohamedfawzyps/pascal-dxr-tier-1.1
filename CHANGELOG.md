# Changelog

## Versioning

[Semantic Versioning](https://semver.org/). The major version is the honest
part:

- **0.x** until real software runs through it end to end. A real Unreal
  shader first lowered in 0.25.0, but no real game has
  yet run with its RayQuery shaders lowered and dispatching, so the boundary
  between "runs" and "refused" is measured and not yet trusted.
- **1.0.0** when real software has run through it and that boundary holds.
  That is a statement about exposure, not about features.

MINOR adds lowering coverage or a feature. PATCH is fixes only. The version is
compiled into the DLL and logged on attach, so a log file identifies its own
build.

**Tags.** A release is tagged `vX.Y.Z` on the commit that completes it,
documentation included. Not every version has one: 0.15.0 through 0.24.0 and
the patch series 0.36.1 through 0.36.7 were never tagged and exist only as
commits on `main`. This file is the complete list of versions; `git tag` is
not.

---

## 0.124.0

**Plan step 6: an indirect DispatchMesh whose signature sets root
arguments, of a RayQuery mesh or amplification shader, is drawn.** Refused
by name in 0.123.0. Every shape of the mesh pipeline 0.123.0 left out: a
RayQuery mesh shader (its query in a loop or not, beside a RayQuery pixel
shader or not), a RayQuery amplification shader, and either behind or in
front of the other, RayQuery or not.

- **The group counts come from the root argument capture.** The split reads
  each command's grid at submit, and its own capture replays the
  application's signature on a root signature of the shim's, which a
  signature that sets root arguments cannot run on. The capture mesh shader
  now counts its groups as `group_count_ms.hlsl` does, into its record,
  copied out in that capture's layout, with a count buffer's commands.
- **The capture's records are a fixed 66 dwords a command**, addressed by
  the root UAV: 1 if it ran, the group counts, then 62 values. Its root
  signature is 62 constants and one root UAV, so any signature the
  extended root signature allows fits. **0.123.0's capture root signature
  was 64 dwords; a second UAV took it past the limit, and every capture
  failed to create, refused by name**, found on the first run.
- **At submit**, before anything of a command runs, its root arguments go
  into its compute parts' bindings and into the graphics state of the draws
  the split issues itself (a mesh split's part B or F, the pixel stage's
  passes beside it, the amplification stage's capture), which set none of
  their own; then its scene is resolved again (`PatchRootArgs`).
- **Fixed on the way, both rewriters:** a mesh shader behind an
  amplification shader whose part A is one block (its query's Proceed loop
  starting in the entry block) was not lowered, "a part A with no entry
  label": the normaliser labels the entry only when something branches to
  it. The guard's code now takes a label of its own. **WARP drew it
  natively, so the first run read as a match**; the suite checks the log for
  the split, which is what showed it.
- **Tests** (WARP through `DXR_TIER11_ASTIER10`), all match WARP's native
  run: `ms_rq_rootargs` and `ms_rq_rootargs_loop` (their Proceed loops
  commit by thresholds from b1, A1 written after the query), beside
  `ps_msq_rootargs`; `as_rq_rootargs` in front of `ms_aspay`;
  `ms_asq_rootargs` behind `as_pay` and behind `as_rqpay_rootargs`; with a
  count buffer and with the list executed twice.
- **Poisons, all diverge:** 43 and 44 on every shape, 11 with a count buffer.
- **Refused by name, NEXT**, the rest of plan step 6: a command whose root arguments change the scene its query traces, a mesh output before its query on an if-else path, a mesh output inside a loop of a mesh shader whose query is in a loop, an amplification shader with more than one DispatchMesh site, and RayQuery in a geometry, hull or domain shader. The
  first is not reachable from pstest, whose scene no signature sets.
- Checks: rewriter checks 248 of 248; the rewriter changed, so the Escher comparison: 845 of 845 byte-identical; dispatch suite sections ps and ms (the capture's record changed under the ps path too): 253 cases matching, 528 poison runs diverging, the refusal logged; the full suite next due at 0.126.0.

## 0.123.0

**Plan step 6: an indirect draw whose signature sets root arguments, of a
RayQuery pixel shader, is drawn.** Refused by name until now, for draws and
for DispatchMesh alike. The query part is one compute dispatch over every
node of the draw, so it needs the values each command sets: every command
is now a draw of its own.

- **The capture.** Each command's root arguments are read without touching
  the application's argument buffer: the shim replays every command alone,
  from the application's buffer and offset, with a signature of its own that
  reads the same bytes, every root argument turned into root constants of
  the capture's root signature (a root view's address as two), every other
  argument as it is. The capture pipeline, a vertex shader drawing points or
  a mesh shader (`proxy/root_args_vs.hlsl`, `root_args_ms.hlsl`), writes a
  record per command: 1 if it ran, then its values. Cleared every execution
  (a closed list can run again), outside the application's queries, render
  targets unbound, the application's state replayed after.
- **One split a command.** Each command's passes run it alone through a pass
  signature: the application's arguments on the stage's extended root
  signature, whose parameters keep their indices (`PassSignature`, made once
  per signature). A count buffer is read against the whole ExecuteIndirect:
  a command past it runs nothing.
- **At submit** the query part's bindings take the command's root arguments
  (`PatchRootArgs`), and its scene is resolved again through them. A command
  whose own arguments change the scene from the one resolved when it was
  recorded is refused by name, since that scene's build was taken then.
- More than 60 dwords of root arguments, past the capture's root constants,
  is refused by name.
- **Tests:** `pstest --rootargs` (b0's two constants and a root CBV at b1,
  each command its own, a decoy CBV bound before the ExecuteIndirect; the
  pixel shader's Proceed body commits by thresholds read from b1, so the
  query part sees them). `ps_rootargs` on the 1070 against WARP: plain, a
  count buffer, indexed, instanced, 6.6, the list executed twice, pipeline
  statistics and occlusion queries, behind a RayQuery vertex shader; and on
  WARP through `DXR_TIER11_ASTIER10`, `ps_msq_rootargs` behind a mesh shader
  and behind an amplification shader. All match.
- **Poisons, all diverge:** 43 (no command's arguments set: the decoy) and 44
  (command 0's for every command), with 7, 11, 18 and 25 on these cases.
- **Refused by name, NEXT**, the rest of plan step 6: a root-argument signature for a RayQuery mesh or amplification shader's split, a command whose root arguments change the scene its query traces, a mesh output before its query on an if-else path, a mesh output inside a loop of a mesh shader whose query is in a loop, an amplification shader with more than one DispatchMesh site, and RayQuery in a geometry, hull or domain shader. The
  first is shown reached in the suite.
- Checks: the full suite (due at this step): nothing failed: the compute section matching, 431 pixel, vertex, mesh and amplification cases matching, 567 poison runs diverging, both refusals logged; rewriter checks 248 of 248. The rewriter
  did not change: rewriter checks run, no Escher comparison.

## 0.122.0

**Plan step 6 d: a RayQuery pixel shader behind an amplification shader,
the mesh shader not split, is drawn, the amplification shader a RayQuery
one or not.** Refused by name until now. With it every pairing of the
three mesh-pipeline stages is drawn, each a RayQuery one or not.

- Measured first: the shape runs natively on WARP, and mesh groups under
  different amplification groups share their group ids, so the key needs
  the amplification group and the mesh group's place in its grid (each
  left out diverges, see the poisons).
- **No capture and no work at submit.** 0.117.0 took the key's group from
  the shim's capture of the amplification shader, which it had because the
  mesh shader was split. Here the mesh shader runs as it is, so the key
  travels with the payload instead: the amplification shader is rewritten
  to copy its payload into a struct of the shim's with four words after it,
  its group (x and y packed, then z) and its DispatchMesh grid's width and
  height (`as_key` / `AsKey`); the mesh shader reads them, works out its
  place in that grid, and writes the key (amplification group, place,
  primitive) beside each EmitIndices (`ms_askey` / `MsAsKey`, then the
  0.108.0 key). The payload grows by 16 bytes; past D3D12's 16384 it is
  refused by name. Group ids are under 65536 a dimension and a place under
  2^22, so the packing is exact.
- **A RayQuery amplification shader in front of it:** its split as 0.110.0
  (A and the query in compute at submit, scratch at u1), and its part B
  (or F, in a loop) keyed the same way is the amplification shader of
  every pixel pass.
- The passes before the last draw the amplification shader without its UAV
  writes, as a mesh shader's (`QuietStage`); poison 27 shows a write
  repeated.
- Both rewriters, byte-identical; `dxrw askey`, `dxrw msaskey`. The payload
  copy at the end of 0.113.0's `asfed_mesh` is now shared with `as_key`
  (`_fed_payload` / `AfFedPayload`), its output unchanged.
- **Tests** (WARP through `DXR_TIER11_ASTIER10`), all match WARP's native
  run: `ms_asps` (`ms_asqps` without its query) behind `as_pay`,
  `as_rqpay` and `as_rqpayloop`, with `ps_msq` and `ps_ms_loop`; 6.6;
  indirect and with a count buffer; pipeline statistics and occlusion
  queries; the list executed twice; `as_paycount`, an amplification
  shader writing a UAV (`--uavout`).
- **Poisons, all diverge:** 41 (the key without the amplification group)
  and 42 (without the place), 32 and 33 for the pixel stage, 27 for the
  UAV, 2, 28, 34 and 6 for the RayQuery amplification stage, 31 and 11
  indirect, 25 the queries. (31 does nothing for a plain amplification
  shader drawn indirect, which has no split of its own, so it is not used
  there.)
- **Refused by name, NEXT**, the rest of plan step 6: an indirect signature that sets root arguments (draws and DispatchMesh), a mesh output before its query on an if-else path, a mesh output inside a loop of a mesh shader whose query is in a loop, an amplification shader with more than one DispatchMesh site, and RayQuery in a geometry, hull or domain shader. pstest
  cannot set root arguments yet, so the first one's test comes with it.
- Checks, per the per-step routine: rewriter checks 248 of 248; the
  rewriter changed, so the Escher comparison: 845 of 845 byte-identical;
  dispatch suite section ms only (121 cases, 273 poisons, 1 refusal),
  the full suite due at 0.123.0.

## 0.121.0

**Plan step 6 d: a RayQuery amplification shader in front of a RayQuery
mesh shader beside a RayQuery pixel shader, all three split, is drawn.**
Refused by name since 0.118.0.

- Measured first: the shape runs natively on WARP, and the amplification
  shader's query changes the image (4366 pixels against `as_pay` in its
  place), so a skipped query is visible.
- **No new machinery.** The amplification stage's pending of 0.120.0 (its
  scratch at u1, its capture at u0, bound by root parameter), then the mesh
  and pixel stages as behind a plain amplification shader (0.117.0): the
  mesh stage at u1, the pixel stage at u0. The amplification stage's
  pending is over before either runs, so the registers are free for it.
  The capture keeps its own registers (only the mesh stage's replay moves
  to u1). Proxy only; the rewriters did not change.
- **Found by the first indirect run: a null dereference.** 0.120.0 named
  the mesh stage's pending as the last one queued, which beside a RayQuery
  pixel shader is the pixel stage's (it has no mesh part): a crash at
  record time. Now by index. Only reachable in this shape, refused until
  now.
- **Tests** (WARP through `DXR_TIER11_ASTIER10`), all match WARP's native
  run: `as_rqpay` and `as_rqpayloop` in front of `ms_asqps` and
  `ms_asqpsloop` with `ps_msq` and `ps_ms_loop` (every stage's query in a
  loop or not), 6.6, indirect and with a count buffer, pipeline statistics
  and occlusion queries, and the list executed twice.
- **Poisons, all diverge:** 39, 40, 34 and 6 for the amplification stage, 2
  and 28 for the mesh stage, 32, 33 and 38 for the pixel stage, 35, 36 and
  37 for the tables, 31 and 11 indirect.
- **Refused by name, NEXT:** a RayQuery amplification shader in front of a
  plain mesh shader beside a RayQuery pixel shader, which is a RayQuery
  pixel shader behind an amplification shader (the mesh shader unsplit),
  the next part of plan step 6.
- Checks, per the per-step routine: rewriter checks 236 of 236; the
  rewriter did not change, so no Escher comparison; dispatch suite section
  ms only (103 cases, 242 poisons, 2 refusals), the full suite due at
  0.123.0.

## 0.120.0

**Plan step 6 d: an indirect DispatchMesh of a RayQuery amplification
shader in front of a RayQuery mesh shader is drawn, its query in a loop or
not.** Refused by name in 0.118.0 and 0.119.0. **And two wrong results when
an application executes a closed list a second time, both fixed.**

- **The amplification stage a pending of its own, for every pair.** Per
  command, the amplification shader's pending reads the command's grid at
  submit (as an indirect command of 0.107.0 does), runs its part A and
  query part (in rounds if in a loop, as 0.119.0's), then the capture over
  that grid into a buffer made there, read back and waited for. The mesh
  stage's pending after it (`capFrom`) takes that capture and runs as in
  0.114.0. Proxy only; the rewriters did not change.
- **A direct pair without a loop goes the same way now.** 0.118.0 ran its
  part A, query part and capture at record time, in the application's list.
  **That drew wrong in 1 to 3 runs of 40 when the list was executed a
  second time** (56 to 196 pixels; 0 of 40 executed once; the WARP oracle
  rerun on each divergence agreed with itself). Cause NOT established: the
  record-time path is gone, and the submit-time one is 0 of 120 executed
  twice. Not measured: whether a RayQuery compute split recorded at record
  time (0.84.0) does the same; no compute harness executes a list twice.
- **0.114.0 read the second execution's grid from the capture.** An
  indirect DispatchMesh behind an amplification shader replaced the
  pending's readback (the command grids) with its capture's at submit, so a
  second execution of the list read its grids from the capture: 5316 pixels
  wrong, counted as a refusal. The capture's readback is now a local.
- **`pstest --twice`** executes every list a second time once the first has
  run, as an application may: whatever the shim reads at submit has to be
  read again from the same place.
- **Tests** (WARP through `DXR_TIER11_ASTIER10`), all match WARP's native
  run: `as_rqpay` and `as_rqpayloop` in front of `ms_asq`, indirect and
  with a count buffer; `ms_asq_sm66` (6.6); `ms_asqloop` (both loops);
  pipeline statistics; and three `--twice` cases.
- **Poisons, all diverge:** 31 (every command reads command 0's grid), 11
  (the count buffer ignored), 39, 40, 6, 34 for the amplification stage,
  35, 36, 37, 2, 28 for the mesh stage; 31, 40 and 11 under `--twice`.
- **Refused by name, NEXT in order:** a RayQuery amplification shader beside
  a RayQuery pixel shader; then a RayQuery pixel shader behind an
  amplification shader.
- Checks: rewriter checks 236 of 236; the rewriter did not change, so no
  Escher comparison; the FULL dispatch suite (due at 0.120.0) passes, no failures:
  591 passing results, 534 poisons diverge, every refusal reached.

## 0.119.0

**Plan step 6 d: a RayQuery amplification shader with its query in a loop,
in front of a RayQuery mesh shader, is drawn.** Refused by name in 0.118.0.

- Measured first: the shape runs natively on WARP (`as_rqpayloop` in front
  of `ms_asq`).
- **The amplification stage a looping split of its own.** Its parts A, Q
  and B run in compute in rounds at submit, as a looping amplification
  shader's alone does (0.111.0), its scratch buffer at u1. Its part F, which
  would copy the payload back and dispatch the mesh groups, is the capture
  (`as_capture_part` on part F, unchanged in both rewriters). The capture
  is read back and waited for at submit, then the mesh stage's pending
  writes its tables from it and runs as in 0.118.0.
- **Tests** (WARP through `DXR_TIER11_ASTIER10`), all match WARP's native
  run: `as_rqpayloop` in front of `ms_asq`, `ms_asq_sm66` (at 6.6) and
  `ms_asqloop` (both queries in loops); pipeline statistics and occlusion
  queries around both.
- **Poisons, all diverge:** 39 and 40 now also skip the looping
  amplification stage's part A and query part at submit, 6 its rounds after
  the first, 34 its capture's copy-in, and the mesh stage's 2, 28, 35, 36,
  37.
- **Refused by name, each shown reached, NEXT in order:** an indirect
  DispatchMesh of the pair (with the query in a loop or not), and a
  RayQuery amplification shader beside a RayQuery pixel shader.
- Checks, per the per-step routine: rewriter checks all pass (4 new); the
  rewriter itself did not change, so no Escher comparison; dispatch suite
  section ms only (89 cases, 186 poisons, 4 refusals), not the full suite,
  which is due at 0.120.0.

## 0.118.0

**Plan step 6 d: a RayQuery amplification shader in front of a RayQuery
mesh shader is drawn.** Refused by name since 0.110.0.

- Measured first: the shape runs natively on WARP (`as_rqpay` in front of
  `ms_asq`).
- **Two stages, the amplification shader's split feeding the mesh
  shader's.** The amplification shader is split as 0.110.0 splits one
  alone, its scratch buffer at u1: its part A and query part run as compute
  over its groups. Its part B, which would dispatch the mesh groups, is
  turned into the capture instead (`as_capture_part` / `AsCapturePart`: its
  scratch handle moved to u1 and renamed, then 0.113.0's capture at u0).
  From the capture on, the mesh shader's split runs as behind a plain
  amplification shader (0.113.0, 0.115.0). Both rewriters, byte-identical.
- **Tests** (WARP through `DXR_TIER11_ASTIER10`), all match WARP's native
  run: `ms_asq` and `ms_asq_sm66` in front of `as_rqpay` (each thread's
  payload and the grid's height from the queries, the base saved across
  the query); the mesh shader's query in a loop; pipeline statistics and
  occlusion queries around both.
- **Poisons, all diverge:** the new **39** (no part A of the amplification
  shader) and **40** (no query part of it), 34 (its capture never copies the
  saved base back in), and the mesh stage's 2, 28, 35, 36, 37, 6, 25.
- **Refused by name, each shown reached, NEXT in order:** the amplification
  shader's query in a loop, an indirect DispatchMesh of the pair, and a
  RayQuery amplification shader beside a RayQuery pixel shader.
- Checks, per the per-step routine: rewriter checks all pass (4 new);
  dispatch suite section ms only (84 cases, 162 poisons, 4 refusals), not
  the full suite; Escher 845 of 845 byte-identical against the kept
  reference.

## 0.117.0

**Plan step 6 d: a RayQuery mesh shader behind an amplification shader,
beside a RayQuery pixel shader, is drawn.** Refused by name since 0.113.0.

- Measured first: the shape runs natively on WARP.
- **Two stages, as 0.109.0's:** the mesh stage's split (0.113.0 to 0.115.0:
  the capture, the tables, A and the query part over the mesh groups), its
  scratch buffer at u1, the capture and the shim's amplification shader
  moved there too. Its part B (or F) is the pixel split's mesh shader, and
  every pass of the pixel split runs behind the shim's amplification shader
  in place of the application's, the carrier too.
- **The key's group is the mesh group's place in the whole draw**
  (`%sp.gl`, from the key the replay passes), not its group id: mesh
  groups under different amplification groups share their group ids.
  Both rewriters, byte-identical.
- An indirect DispatchMesh captures the amplification grid, as 0.114.0's.
- **Tests** (WARP through `DXR_TIER11_ASTIER10`), all match WARP's native
  run: `ms_asqps` (cells overlapping across amplification groups) with
  `ps_msq`; the pixel shader's query in a loop; indirect; a count buffer;
  pipeline statistics and occlusion queries around both; `ms_asqpsloop`
  (the mesh shader's query in a loop), direct and indirect.
- **Poisons, all diverge:** 2, 28, 32, 33, 35, 36, 37, 6, 30, 31, 11, 25,
  and the new **38**: the key's group the mesh group's id, as without an
  amplification shader. It diverges in every case, so the overlap the key
  has to separate is really there.
- Rewriter checks 228 of 228. Dispatch suite all pass (0 failures). Escher 845 of 845 byte-identical.

## 0.116.0

**Plan step 6 d: a RayQuery mesh shader behind an amplification shader that
declares the payload and never reads it is drawn.** Refused by name in
0.113.0 as "reads no payload".

- **Measured first, on WARP natively:** a mesh shader declaring NO payload
  behind an amplification shader with one is refused by D3D12 itself
  (`CreatePipelineState` E_INVALIDARG: the payload sizes differ). So the
  real case is a payload declared and unread.
- **In that case DXC leaves no getMeshPayload and no type for it**, only
  the size in the mesh state, which D3D12 holds to the amplification
  shader's. The split stands in a type of that many dwords
  (`%struct.sp_mpay`, `with_unread` / `AsFedWithUnread`). Everything else
  is the 0.113.0 to 0.115.0 path: the capture, the tables, part B (or F)
  behind the shim's amplification shader, finding its group from the key.
  Both rewriters, byte-identical.
- The undeclared case stays refused by name, worded as the pipeline D3D12
  refuses too.
- **Tests** (WARP through `DXR_TIER11_ASTIER10`), all match WARP's native run:
  - `ms_asnopay` behind `as_pay`, its ray from its group id alone;
  - the same, indirect;
  - `ms_asnopayloop`, its query in a loop.
- **Poisons, all diverge:** 2, 28, 31, 35, 36 and 6.
- **Still refused by name:** a RayQuery mesh shader behind an amplification
  shader beside a RayQuery pixel shader.
- Rewriter checks 224 of 224. Dispatch suite all pass, 0 failures. Escher 845 of 845 byte-identical.

## 0.115.0

**Plan step 6 d: a RayQuery mesh shader behind an amplification shader,
with its query in a loop, is drawn.** Refused by name in 0.113.0.

- **The 0.106.0 rounds, over the draw's mesh groups.** A, the query part
  and B all run in compute, in rounds at submit. Each reads its group id
  and payload from the 0.113.0 tables.
- **All three run over A's grid**, rounded up past 65535 groups, and each
  leaves past N, so one grid serves every round with no header changed
  between parts.
- **Part F, the mesh shader**, writes the logged mesh ops behind the shim's
  amplification shader. It finds its group from the key, as 0.113.0's part
  B does.
- **Both rewriters, byte-identical.** The proxy change is the grid the
  rounds run over.
- **Tests** (WARP through `DXR_TIER11_ASTIER10`), all match WARP's native run:
  - `ms_asqloop` (1 or 2 rounds a thread) behind `as_pay`, and the same at
    6.6;
  - indirect;
  - a count buffer with an occlusion query open around it;
  - `ms_asqloopbig`, 81920 mesh groups in rounds.
- **Poisons, all diverge:** 6 (no round after the first), 28, 31, 11, 35, 36
  and 37.
- **Still refused by name:** a mesh shader behind an amplification shader
  that reads no payload, and one beside a RayQuery pixel shader.
- Rewriter checks 222 of 222. Dispatch suite all pass, 0 failures. Escher 845 of 845 byte-identical.

## 0.114.0

**Plan step 6 d: an indirect DispatchMesh of a RayQuery mesh shader behind
an amplification shader is drawn.** Refused by name in 0.113.0.

- **Each command's grid is the amplification shader's.** It is captured at
  the `ExecuteIndirect` as 0.107.0 captures a mesh grid, through the same
  pair of shim shaders a RayQuery amplification shader's indirect form uses
  (0.110.0), and a count buffer is read the same way.
- **At submit, per command:** its grid is read back, then the amplification
  shader's capture (0.113.0) runs over that grid on a list of the shim's,
  submitted and waited for. From there it is the direct path: the mesh
  groups numbered, the tables written, A and the query part, then the draw
  behind the shim's own amplification shader.
- **The proxy alone changed**; no rewriter change.
- **Tests** (WARP through `DXR_TIER11_ASTIER10`), all match WARP's native run:
  - `ms_asq` behind `as_pay`, indirect, and the same at 6.6;
  - with a count buffer;
  - `ms_asqgs` indirect, with pipeline statistics open around it.
- **Poisons, all diverge:** 31 (every command reads command 0's grid), 11
  (the count buffer ignored), 35, 36, 37 and 28.
- **Still refused by name**, each reached in the suite:
  - such a mesh shader's query in a loop;
  - one that reads no payload;
  - one beside a RayQuery pixel shader.
- Dispatch suite all pass, 0 failures. No rewriter change, so the rewriter checks and the
  Escher comparison were not rerun.

## 0.113.0

**Plan step 6 d: a RayQuery mesh shader behind an amplification shader is
drawn, its payload crossing into the split.** Refused by name since 0.104.0.

- **Why it needs more than the mesh split (0.104.0).** That split runs part
  A and the query part as compute shaders over the mesh groups, and part B
  is the mesh shader again. Behind an amplification shader, which mesh
  groups exist, and what payload each reads, is known only once the
  amplification shader has run.
- **So the shim runs it once, as the compute shader it is to the split**
  (`as_capture`, proxy/rewriter/asfed.inc, phase5/rewriter/asfed.py). The
  rest of the application's amplification shader runs as written. Its one
  DispatchMesh writes that group's mesh grid and payload to a capture buffer
  instead, read back. It runs only there, so its own effects happen exactly
  once.
- **At submit the shim numbers every mesh group of the draw**, group by
  group, x fastest. After the split's region of the scratch buffer it writes
  two tables with `WriteBufferImmediate`:
  - per mesh group: its amplification group and its group id;
  - per amplification group: its mesh grid, its first mesh group, and its
    payload.
- **Part A and the query part** run as compute over the mesh groups. Their
  group ids and every read of the payload (a GEP chain into it, then its
  loads) come from those tables. Part A's grid is rounded up past 65535
  groups, and its groups past the last leave.
- **Part B runs in the application's DispatchMesh** behind an amplification
  shader of the shim's (`as_replay`). That shader dispatches each captured
  grid again, with the captured payload and a key after it (the first mesh
  group, the grid's x and y), from which B finds its records.
- **Both rewriters, byte-identical**, on four mesh shaders and three
  amplification shaders. The payload may hold 32- and 64-bit scalars, in
  structs and arrays.
- **Found doing it:** `FixFlags` could not fix a module whose declared flags
  were 0, since then there is no flags entry to correct. It now adds one, in
  both implementations.
- **Refused by name**, each shown reached in the suite:
  - an indirect DispatchMesh of such a pipeline;
  - its query in a loop;
  - a mesh shader behind an amplification shader that reads no payload;
  - beside a RayQuery pixel shader.
  The rest of step 6: these, a RayQuery amplification shader with a RayQuery
  mesh or pixel shader, and a RayQuery pixel shader behind an amplification
  shader.
- **Tests** (pstest on WARP through `DXR_TIER11_ASTIER10`, WARP's native run
  the oracle): all match.
  - `ms_asq` behind `as_pay`, its payload read before the query and after
    it, each amplification group dispatching a grid of its own (1 to 4 by 1
    to 4);
  - the same at 6.6;
  - `ms_asqgs`, groupshared memory saved across the query;
  - `ms_asq64`, 64-bit payload fields;
  - `ms_asqbig`, 81920 mesh groups;
  - pipeline statistics and an occlusion query around it.
- **Poisons, all diverge:** 2, 28, 35 (every group's first mesh group 0), 36
  (every mesh group's id 0) and 37 (the captured payload zeroed).
- Rewriter checks 221 of 221. Dispatch suite all pass, 0 failures. Escher 845 of 845 byte-identical.

## 0.112.0

**The open `gitest --gpuinst` failure is found and fixed: a RayQuery DXR
shader's dispatch whose scene was not read yet drew NOTHING, and said so in
one log line counted nowhere.** Open since 0.108.0's suite runs.

- **What it was.** A pipeline with RayQuery in its raygen, closest-hit or
  miss (proxy/rg_query, 0.81.0) needs its scene's instances read from the
  scene's latest build. Instances written on the GPU are read by a save pass
  and a readback, parsed a submission late. When that read had not landed by
  the time the dispatch was recorded, the dispatch was refused ("RayQuery DXR
  shader dispatch NOT DRAWN: a scene a query traces is not read from its
  latest build yet") and the output kept whatever it held. Whether it had
  landed was timing, so whole layouts came out wrong in some full suite runs
  (4 of 6 on 0.108.0 to 0.111.0) and never alone. The layouts that failed in
  0.111.0's run are exactly the ones whose dispatch logged that line.
- **The GeometryIndex() path already deferred this case to submit (0.54.0);
  the RayQuery DXR shader path never did.** Now it does
  (`QueueStaleRaygenQuery`): the dispatch is queued with the build of each
  scene it traces, and at submit, once the segment has run, each build is
  read (`astrack::BringToBuild`) and the dispatch issued on the shim's list
  through the same `DispatchRaygenQuery` an indirect one uses. A build that
  cannot be read there is named, not drawn.
- **Reproduced on demand, not by luck.** `gitest --samelist` builds the
  scene in the list that traces it, so with `--gpuinst` the read cannot have
  landed when the dispatch is recorded. With `DXR_TIER11_RGQ_NODEFER=1` (the
  old refusal) every layout of `--rgquery` and of `--chquery` diverges, with
  the suite failure's own signature (11, 7, 17, 12 distinct geometry
  indices on 4 geometries: an unwritten buffer); without it all match.
- **The stats line now counts this path**: "RayQuery in DXR shaders: drawn
  N, NOT DRAWN N". Until now its dispatches, drawn or refused, were counted
  nowhere, so the failing runs' stats said REFUSED 0.
- **Tests:** `--gpuinst --samelist` at 6.5 and 6.6 for `--rgquery`, and for
  `--chquery` alone and with `--rgquery`, in the dispatch suite; the
  no-defer poison diverges for both. The GeometryIndex() path with
  `--samelist` matches too. Dispatch suite all pass, 0 failures. No rewriter change, so the
  rewriter checks and the Escher comparison were not rerun.

## 0.111.0

**Plan step 6 d: an amplification shader with its query in a loop is
drawn.** Refused by name in 0.110.0.

- **As a mesh shader's query in a loop is (0.106.0).** Threads of one group
  leave the loop in different rounds, so A, the query part and B all run in
  compute, in rounds at submit.
  - `DispatchMesh` is logged in each thread's record (a word for its block,
    a field for each operand computed at run time), as a mesh shader's
    outputs are.
  - The payload is saved with the groupshared memory every round uses
    (0.110.0's struct save).
  - Part F, the amplification shader, copies the payload back in from the
    last round's save, waits on a barrier, then calls `DispatchMesh` with
    the thread's own logged operands. Both rewriters, byte-identical.
- **`DispatchMesh` runs in every thread, unconditionally**, as 0.106.0's
  part F runs `SetMeshOutputCounts`: the validator wants it to dominate
  every exit, so it cannot sit under a "this ran" word.
- The proxy needed nothing new beyond poison 34 reaching part F: the 0.106.0
  machinery (rounds, then part F, direct or one command of an indirect
  `DispatchMesh` at a time) takes the amplification shader's parts as they
  are.
- **Refused by name:**
  - an amplification shader whose query is in a loop and that calls
    `DispatchMesh` from more than one place;
  - the rest of step 6: a RayQuery mesh shader behind an amplification
    shader (the payload crossing into the mesh split), a RayQuery
    amplification shader with a RayQuery mesh or pixel shader, and a
    RayQuery pixel shader behind an amplification shader.
- **Tests:**
  - `as_rqloop` (1 to 3 rounds a thread), at 6.5 and 6.6, and
    `as_rqlooppre` (the payload written before the loop too, behind a
    barrier). Also indirect, with a count buffer, and with pipeline
    statistics and an occlusion query around it: all match WARP's native
    run through the shim.
  - Poisons diverge: 6 (no round after the first), 28 (no query part), 34
    (the payload's copy-in dropped, in B and F), 31, 11, 25.
  - The debug layer is silent. Rewriter checks 210 of 210. Dispatch suite
    green but for the gitest --gpuinst pair (the open failure, see below; 356 cases pass, 404 poisons diverge), Escher 845 of 845 byte-identical.
- **THE OPEN gitest FAILURE (0.108.0) IS A REAL WRONG RESULT, now that the
  suite prints it.** In this version's suite run, `gitest --rgquery
  --gpuinst` and `--chquery --gpuinst` failed again together. WARP's
  rerun was identical to its first run, and the 1070 was wrong on EVERY
  pixel of whole layouts: `slots`, `zero1` and `mixrs` (all of 32768,
  16384 and 32768 pixels, geometry and record data both), and for the
  closest-hit form `mult`, `zero1`, `shared` and `mixrs`. The other
  layouts of the same run matched. All-or-nothing per layout points at a
  whole table or scene read taken from the wrong moment (the GPU-written
  instance path: a save pass and a readback), not a shader fault. INFERRED,
  not shown. It has only ever appeared in a full suite run (now 4 of 6
  runs on 0.108.0 to 0.111.0, 0 of 3 on 0.107.0), never alone, so it
  depends on timing or on what ran before. Not caused by this version's
  change, whose path it does not touch; not fixed.

## 0.110.0

**Plan step 6 d: a RayQuery amplification shader is drawn.** Refused by
name since 0.104.0.

- **Split as a mesh shader is (0.104.0).** Its inputs are its group and
  thread ids, so it is presented to the split as the compute shader it is
  (`_as_as_cs` / `AsAsCs`): property tag 10, numthreads and payload size,
  becomes tag 4. A and the query part are compute shaders over its groups,
  run at the `DispatchMesh` before the application's own, which then runs
  with part B, the amplification shader again, calling `DispatchMesh`.
  Both rewriters, byte-identical.
- **Its payload is a groupshared struct** (DXC keeps it whole, because
  `DispatchMesh` takes a pointer to it), and the split refused any
  groupshared variable that was not a scalar or a one-dimensional array of
  scalars. So every RayQuery amplification shader would have been refused.
  A struct is now saved a field at a time, each field a scalar or a
  one-dimensional array of scalars, through a constant `getelementptr` to
  it (the form DXC itself emits). Used when A writes it before the query;
  a deeper field is refused by name.
- **The validator wants `DispatchMesh` to dominate every exit.** Part B's
  path for a thread that left before the query was such an exit. An
  amplification shader cannot leave before `DispatchMesh`, so that path is
  dropped for it.
- **An indirect `DispatchMesh` counts amplification groups**, so the
  capture (0.107.0) is an amplification shader dispatching no mesh groups,
  beside a mesh shader of the same payload (`proxy/group_count_as.hlsl`).
- **Refused by name, the rest of step 6:**
  - an amplification shader with its query in a loop (its `DispatchMesh`
    would have to be logged for a part F, as 0.106.0 does for a mesh
    shader's outputs);
  - a RayQuery mesh shader behind an amplification shader (the payload
    crossing into the mesh split);
  - a RayQuery amplification shader before a RayQuery mesh shader, or
    beside a RayQuery pixel shader;
  - a RayQuery pixel shader behind an amplification shader.
- **Tests:**
  - `as_rq` (each thread one cell, its query's result in the payload, read
    by `ms_aspay`), at 6.5 and 6.6, and `as_rqpre` (the payload written
    before the query too, behind a barrier, saved across it: 17 dwords a
    group). Also indirect, with a count buffer, and with pipeline statistics
    and an occlusion query around it: all match WARP's native run through
    the shim.
  - Poisons diverge:
    - 28 (no query part);
    - 34, new (part B drops its copy-in of saved groupshared memory: 13224
      pixels on `as_rqpre`, and no difference on `as_rq`, which saves
      nothing);
    - 31, 11, 23, 25.
  - `as_rqloop` is refused by both rewriters with the same message. The
    debug layer is silent.
  - Rewriter checks 208 of 208. Dispatch suite green (349 cases, 393 poisons diverge; the gitest --gpuinst pair passed), Escher 845 of 845 byte-identical.

## 0.109.0

**Plan step 6 d: a RayQuery mesh shader beside a RayQuery pixel shader is
drawn.** Refused by name since 0.104.0.

- **Two stages, as a vertex shader beside a pixel shader is (0.101.0).** The
  mesh stage is split at its query as before, its scratch buffer moved to
  u1. The pixel shader is split over the mesh pipeline, with the mesh
  stage's part B (or, with its query in a loop, part F) as its mesh shader,
  writing the key per primitive (0.108.0). Both share one root signature.
- **Both stages run at submit:**
  - the mesh stage's A and query (or its rounds);
  - then, on the mesh stage's last list, the pixel stage's pass 0, over the
    mesh stage's scratch buffer;
  - then the pixel stage's passes.
  - An indirect `DispatchMesh` runs both per command, each command's groups
    captured as in 0.107.0. The application's queries count the pixel
    stage's last pass.
- **A name collision, found by reading before building:** the key's own
  values took `%sp.mz`, which part F of a mesh shader with its query in a
  loop already defines. They are `%sp.kg*` now, in both rewriters. A new
  check keys part F and part B in both rewriters, and with the old name
  part F fails to assemble ("multiple definition of local value named
  'sp.mz'").
- **The normaliser labelled an entry block that already had a label**, in
  both implementations. A split part names its entry (`sp.bentry`) and can
  carry a stale `; preds` comment naming `%bb0`, which the normaliser
  counts as a reference to the entry. It then added `bb0:` in front of the
  existing label, leaving an empty block. A named label as a function's
  first line now counts as the entry's. The proxy never normalises a part
  twice, so no draw was affected.
- **Refused by name, still:** an amplification shader (the next part of
  step 6), and a mesh shader that emits no indices.
- **Tests:**
  - `ms_rq` (a query per thread, its result in a vertex output, the cells
    overlapping, `PRIMDATA` per primitive) beside `ps_msq` (its own query,
    plus the mesh stage's result), at 6.5 and 6.6, with the mesh shader's
    query in a loop (`ms_rq_loop`), the pixel shader's in a loop
    (`ps_ms_loop`), indirect, with a count buffer, and with pipeline
    statistics and an occlusion query around them: all match WARP's native
    run through the shim.
  - Poisons diverge:
    - 28 (no query part of the mesh stage, at submit now too);
    - 6 and 30 (the mesh stage's rounds);
    - 7, 32 and 33 (the pixel stage);
    - 31 and 11 (indirect);
    - 25 (the query).
  - The debug layer is silent. Rewriter checks 204 of 204. Dispatch suite
    green (341 cases, 382 poisons diverge; the gitest --gpuinst pair passed), Escher 845 of 845 byte-identical.

## 0.108.0

**Plan step 6 d: a RayQuery pixel shader behind a mesh shader is drawn.**
Refused by name since 0.91.0 ("in a mesh pipeline").

- **The key.** The pixel split finds a fragment's node by its pixel and
  primitive, and behind a mesh shader the rasterizer makes no primitive id
  (`SV_PrimitiveID` only if the mesh shader writes it). So the shim rewrites
  the mesh shader (`ms_key` / `MsKey`, both rewriters, byte-identical) to
  write a per-primitive nointerpolation `DXR_TIER11_KEY`: its group (x, and
  y | z << 16, since a group id is below 65536 on each axis) and the
  primitive's index, beside each `EmitIndices`, which every drawn primitive
  has. The validator's rule that `SetMeshOutputCounts` dominates every output
  therefore holds for the key as it does for the indices. The pixel shader
  reads it as it does behind a geometry shader (0.98.0).
- **Measured with DXC:** a mesh shader's per-primitive outputs are a
  signature of their own, rows from 0, and the pixel shader sees them after
  the vertex rows. So the key goes in the first row after both.
- **The passes are `DispatchMesh` calls**, direct or by `ExecuteIndirect`
  (per command, with a count buffer read as 0.93.0 reads one), on copies of
  the application's mesh pipeline stream. The passes before the last run
  the mesh shader without its UAV writes, as 0.103.0 does for a geometry
  shader. The application's queries count the last pass alone.
- **Refused by name:**
  - a mesh shader that emits no indices (it draws nothing, and the key
    would be written nowhere);
  - a RayQuery mesh shader with a RayQuery pixel shader;
  - an amplification shader.
- **Tests:**
  - `ms_plain` (cells grown to overlap their neighbours, three triangles a
    group, two covering the same half at one depth, a per-primitive
    `PRIMDATA`) behind `ps_ms` (its ray from the pixel, the coordinate and
    `PRIMDATA`), at 6.5 and 6.6, with the query in a loop, the mesh shader
    counting its groups in a UAV, indirect, with a count buffer, and with
    pipeline statistics and an occlusion query around it: all match WARP's
    native run through the shim.
  - Poisons diverge: 32 (the key's group part 0, so groups collide), 33 (its
    primitive index 0), 7 (no pass 1), 6, 27 (every pass writes the mesh
    shader's UAV), 11, 25.
  - **The first version of the test could not see poison 32**: the
    shader scaled the whole grid rather than growing each cell, so no two
    groups overlapped. Then the ray did not depend on the group, so two
    colliding fragments computed the same ray anyway.
  - The debug layer is silent. Rewriter checks 197 of 197. Dispatch suite
    green on the last of 5 full runs (332 cases, 364 poisons diverge), Escher 845 of 845 byte-identical.
- **The suite's poison checks, on the 1070's draws:**
  - a poisoned run that crashed left no image and read as "not seen"
    (`vsq_base --inst 2`, =9, once), so it is run again, up to 3 times;
  - a poison that makes keys collide is seen only where a lookup finds the
    other node, which depends on the order pass 1 wrote them in
    (`vsq_base --inst 2 --stream`, =9: 1 run in 10 matched), so one that
    matched is run again, up to twice, and the log says on which run it
    diverged.
- **NOT EXPLAINED, NOT FIXED:** `gitest --rgquery --gpuinst` and
  `--chquery --gpuinst` (the RayQuery raygen and closest-hit, instances
  written on the GPU, the 1070) failed together in 3 of 5 full suite runs on
  0.108.0, against 0 of 3 on 0.107.0. They never failed outside a full run:
  0 of 40 alone, and 0 of 8 in the suite cut off after that block, the two
  DLLs alternated. This change touches nothing on that path that can be
  seen. The failing output was not captured, because the suite printed
  only "NOT ALL MATCH"; it now prints the failing layouts.

## 0.107.0

**Plan step 6 d: an indirect DispatchMesh of a RayQuery mesh shader is
drawn.** Refused by name since 0.104.0.

- **The group counts exist only on the GPU, and so does a count buffer's
  count.** Both are captured as an indirect compute dispatch's are (0.39.0),
  never touching the application's buffers:
  - every command of the application's `ExecuteIndirect` is replayed alone,
    with the application's signature, buffer and offset, on a copy of its
    mesh pipeline whose mesh shader is the shim's capture
    (`proxy/group_count_ms.hlsl`: no output, the groups on each axis record
    `SV_GroupID + 1` with an atomic max) and whose pixel shader is dropped;
  - a count buffer is read by the shim's own `ExecuteIndirect` with it as
    its count, as an indirect draw's is (0.93.0).
  - All of it runs outside the application's queries.
- **Each command is then queued to submit**, as a direct one with its query
  in a loop is (0.106.0), with its groups read back there; a command a
  count buffer held back, or one of no groups, runs nothing. Without a loop
  the submit runs A, the query and then the mesh pipeline with B; with one,
  the rounds and part F. Each command's last part is counted in the
  application's queries open at the call.
- **Found by the debug layer:** the first build freed the capture's buffer
  at record time, while the list still wrote it. WARP removed its device on
  about 1 run in 3; the pending dispatch now holds it.
- **Refused by name:** a green (324 cases, 348 poisons diverge)ATCH_MESH signature that also sets root
  arguments, which A and the query would need per command. Still refused
  from 0.105.0: outputs before the query on both arms of an if-else, with
  the query not in a loop. Then the rest of step 6:
  - a RayQuery pixel shader behind a mesh shader;
  - an amplification shader.
- **Tests:**
  - `pstest --ms --indirect`: commands of 8x8, 0x1x1 and 16x16 groups,
    stride 16, in a default-heap buffer, so every command's groups start at
    0 again and the third draws what the first did not. `--count` adds a
    count buffer of 2.
  - `ms_base`, `ms_gs`, `ms_alpha`, `ms_base_sm66`, `ms_outprim`, `ms_loop`,
    `ms_loop_sm66` and `ms_loopprim` match WARP's native run through the
    shim, with pipeline statistics and an occlusion query around them too.
  - Poisons diverge: 31 (every command reads command 0's groups), 11 (the
    count buffer ignored), 6 and 30 for the loop, 25 (not counted in the
    query). 2 is no poison here: part B then reads a scratch buffer nothing
    wrote, and WARP removes its device.
  - **The suite runs a poisoned mesh run again when it crashed** (up to 3
    times): a poison writes outputs no thread computed, and WARP's mesh
    rasterizer sometimes faults on them, which left no image and read as a
    poison not seen (poison 29: 1 run in 12, on 0.106.0 as well).
  - The debug layer is silent. Rewriter checks 191 of 191 (no rewriter
    change). Dispatch suite green (324 cases, 348 poisons diverge), Escher 845 of 845 byte-identical.

## 0.106.0

**Plan step 6 d: a RayQuery mesh shader with its query in a loop is drawn.**
Refused by name in 0.104.0 and 0.105.0.

- **Threads of one group can leave the loop in different rounds**, and a mesh
  shader's outputs belong to its group, written in one invocation of it. So
  A, Q and B all run in compute, in rounds at submit, exactly as a compute
  shader's split in a loop does (0.88.0), and a part F, the mesh shader,
  writes the outputs once every thread has left the loop.
- **Each mesh op is logged in the thread's record** instead of run
  (`SetMeshOutputCounts`, `EmitIndices`, vertex and primitive stores; both
  rewriters, byte-identical): a word per block saying its ops ran, cleared on
  entering the shader, and a field per operand computed at run time. Part F
  runs them in the shader's order, each block's where its word is set. An
  op on any path is served this way, an if-else's too.
- **The validator wants `SetMeshOutputCounts` to dominate every output**, so
  part F cannot run it under a word. Every thread runs it, once, first, with
  the counts a thread that logged it leaves in groupshared memory (they are
  the group's), and 0 and 0 when none did, as in a group that returned
  before it.
- The application's queries open at the `DispatchMesh` count part F alone,
  in parts of the shim's own (0.103.0); the rounds run outside them.
- **Refused by name:** a mesh output inside a loop of such a shader
  (`ms_loopin`), which each pass would write again. Still refused from
  0.105.0: outputs before the query on both arms of an if-else, with the
  query NOT in a loop. The log is the route for those too. Then the rest of
  step 6:
  - an indirect `DispatchMesh`;
  - a RayQuery pixel shader behind a mesh shader;
  - an amplification shader.
- **Tests:**
  - `ms_loop` (1 to 3 rounds a thread, so a group's threads leave in
    different rounds), `ms_loop_sm66`, and `ms_loopprim` (indices in an
    if-then before the loop, `SV_CullPrimitive` after it from what the loop
    found) match WARP's native run through the shim, with pipeline
    statistics and an occlusion query around them too.
  - Poisons diverge: 2 (no part A), 6 (no round after the first), 30 (part F
    runs every logged op, set or not: 6538 and 4074 pixels), 25 (part F not
    counted in the query).
  - The debug layer is silent.
  - Rewriter checks 191 of 191. Dispatch suite green (125 draw cases, 13 of them mesh on WARP through the shim, every poison diverging), Escher 845 of 845 byte-identical.

## 0.105.0

**Plan step 6 d: a RayQuery mesh shader writing outputs before its query is
drawn.** Refused by name in 0.104.0.

- **What runs before the query's exit P runs in compute**, which has no mesh
  outputs. So each vertex store, primitive store and `EmitIndices` there
  moves to P (`_sink_mesh_ops` / `SinkMeshOps`, which takes over 0.104.0's
  move of `SetMeshOutputCounts`; both rewriters, byte-identical). None reads
  the query, and a mesh shader cannot read its outputs back, so only the
  paths matter.
  - **An op whose block dominates P and is post-dominated by it** moves as it
    is: P is on exactly its paths.
  - **An op in the arm of an if-then** moves under a flag. The join must
    dominate P and be post-dominated by it. The arm is entered at E, its
    every block dominated by E, and every path from E to the join passes the
    op. The flag is a phi at the join (true from the arm's exit, false from
    the branch around it), and the op's operands from the arm come in phis
    there too.
  - The split carries the flag and the operands across the query, and B runs
    the op at P where the flag is set. Order is kept.
  - DXC turned `ms_outprim`'s short-circuit `&&` into an inner if, so the arm
    is several blocks.
  - Entered from an entry block with no label, which a phi has to name, the
    entry gets `bb0:`, the name the normaliser gives it.
- **Still refused by name:** outputs before the query in both arms of an
  if-else, or on any other path (`ms_outelse`). Then the rest of step 6:
  - the query in a loop;
  - an indirect `DispatchMesh`;
  - a RayQuery pixel shader behind a mesh shader;
  - an amplification shader.
- **Tests:**
  - `ms_outfirst` (positions and indices before the query, the indices in an
    if-then) and `ms_outprim` (a per-primitive `SV_CullPrimitive` before the
    query in a branching arm) match WARP's native run through the shim.
  - Poisons: 28 diverges, and 29 (the flag swapped) diverges on every pixel.
  - The debug layer is silent.
  - Rewriter checks 187 of 187. Dispatch suite dispatch suite green (120 draw cases, 8 of them mesh on WARP through the shim, 312 poison checks), Escher 845 of 845 byte-identical.

## 0.104.0

**Plan step 6 d: a RayQuery MESH shader is drawn.** It was refused by name,
and before 0.91.0 it was forwarded unexamined.

- **Split as the compute shader it is.** A mesh shader's inputs are its
  group and thread ids, which a compute shader has too. So the step 5 split
  (0.84.0) runs over its compute view (`_ms_as_cs` / `MsAsCs`: shader model
  `cs`, no signature, the mesh state's numthreads as tag 4, no view id
  state).
  - A and the query part are compute shaders over the same groups.
  - B is the mesh shader again (`_cs_as_ms` / `CsAsMs`), resuming from its
    thread's place in the scratch buffer.
  - Groupshared memory and barriers carry across the query as in a compute
    split.
  - Both rewriters, byte-identical.
- **`SetMeshOutputCounts` inside the query region is moved to its exit**
  (`_sink_mesh_counts` / `SinkMeshCounts`). DXC put `ms_base`'s between
  `Proceed()` and the committed reads, where the compute part would have run
  it. The call reads nothing from the query, and its block dominates the
  exit, which post-dominates it, so the move keeps it on exactly the same
  paths.
- **In the proxy** (`Dxr11DrawPso::TryCreateMesh`, `DispatchMeshSplit`):
  - The stream form makes A a compute pipeline, lowers the query part as
    any, and makes B the application's mesh pipeline with its mesh shader
    and root signature replaced.
  - At `DispatchMesh`, A and the query part run on the application's
    graphics bindings as compute ones, outside its open queries (0.103.0),
    then the application's `DispatchMesh` with B, inside them.
- **Tested on WARP:** no Tier 1.0 card here has mesh shaders (the 1070's
  `MeshShaderTier` is 0).
  - `DXR_TIER11_ASTIER10=1` (environment only, never the ini) makes the shim
    treat a Tier 1.1 device as Tier 1.0. WARP's native run is the oracle.
  - A compute case through the shim on WARP matches too.
  - `pstest --ms` builds a mesh pipeline through the stream form.
- **Still refused by name**, the next parts of step 6:
  - an amplification shader (its payload);
  - a RayQuery pixel shader behind a mesh shader;
  - a mesh output written before the query (`ms_outfirst`);
  - the query in a loop;
  - an indirect `DispatchMesh`.
- **Tests:**
  - `ms_base`, `ms_gs` (groupshared saved across the query), `ms_alpha` (a
    generated any-hit, `SetMeshOutputCounts` first), `ms_base_sm66`, and
    pipeline statistics and occlusion around `DispatchMesh`.
  - All match WARP's native run and the base runs log the split. Poisons:
    - 2: no part A.
    - 28: no query part.
    - 23: part A's 1024 compute invocations counted.
  - The debug layer is silent.
  - Rewriter checks 185 of 185. Dispatch suite dispatch suite green (118 draw cases, 6 of them mesh on WARP through the shim, 308 poison checks), Escher 845 of 845 byte-identical.

## 0.103.0

**Plan step 6: an application query open across a split, and an
application geometry or hull shader's UAV writes behind a split pixel
shader.** Both were suspected in 0.102.0. Measured now, both were real.

- **A query open across a split made the shim's segment `Close` fail.**
  Measured (`pstest --query`): "Close fails because the command list has
  queries outstanding". Everything after that went to a closed list, and the
  application's own `Close` returned E_FAIL.
  - **Unreal opens a pipeline statistics query around every direct command
    list in a build with stats.** `D3D12RHI_ENABLE_PIPELINE_STATISTICS` is
    `(1 && STATS)`, and `BeginLocalQueries` /
    `FD3D12ContextCommon::OpenCommandList` do the rest (read in the 5.7
    clone).
  - So in a Development build, which the ray tracing debug view needs, the
    first split would have broken the frame. Escher's Shipping build has no
    stats, which is why no game run showed it.
- **The fix, `proxy/query_split`:**
  - The shim tracks the application's open queries (all but timestamps).
  - Around its own work in the application's list (a draw's pass 0) and at
    every segment cut, it ends each open query, resolves it into a part, and
    begins it again after.
  - It counts the split draw's last pass, the draw as the application made
    it, in a part of its own at submit.
  - When the application resolves the query, the parts are added into the
    value it gets (`query_add.hlsl`): sums, or an OR for binary occlusion.
    A part is always written in an earlier submission than the one that
    reads it, so it is read through implicit promotion.
  - A draw with no pixel invocation now also runs at submit when a query is
    open at it, since its other stages count.
- **Behind tessellation the pass-through geometry shader the shim adds
  counted as the application's** (72 geometry shader invocations where the
  pipeline has none). That part's two geometry shader fields are cleared.
- **An application geometry or hull shader ran in every pass of a split
  pixel shader**, so its UAV writes repeated. Measured with `gs_count`: 9
  invocations and 53 emits where WARP, and the 1070 with a query-free pixel
  shader, give 3 and 17.
  - Both stages run a fixed number of times. So the passes before the last
    now get the stage with its UAV writes removed (`quiet_stage` /
    `QuietStage`, byte-identical), and only the last pass keeps them.
  - A write whose result the stage uses is refused by name (`gs_slot`).
  - A vertex or domain shader keeps its writes in every pass, because its
    run count is the implementation's anyway (the 1070 ran a vertex shader
    1216 times for 578 vertices, 0.100.0).
  - Found on the way: a hull shader's two functions number their values
    apart, so a result's uses are looked for within its own function.
- **Not built, named:** a lowered compute dispatch inside a pipeline
  statistics query. It runs as `DispatchRays`, and whether that counts the
  original's CS invocations on the 1070 is not measured.
- **Tests:**
  - `pstest --query occ|stats|so`, `--queryctl` (draws outside the query
    must not count) and `--uavout`.
  - Compared: occlusion and stream output statistics exactly, and the
    pipeline statistics a draw fixes. Vertex and pixel shader invocations
    are the implementation's: WARP 16896, the 1070 11608.
  - 19 new dispatch cases, through every draw shape. Poisons:
    - 23: left open, no image.
    - 24: parts not added.
    - 25: last pass not counted.
    - 26: pass-through invocations kept.
    - 27: every pass writes.
  - The debug layer is silent on the shim's queries.
  - Rewriter checks 180 of 180. Dispatch suite dispatch suite green (112 draw cases, 19 new, 300 poison checks), Escher 845 of 845 byte-identical.

## 0.102.0

**Plan step 6 c: a RayQuery vertex shader with STREAM OUTPUT is drawn, and
so is a RayQuery pixel shader's draw with it.** Both were refused by name
until now. On the way, a flat attribute behind tessellation was found drawn
wrongly on every pixel since 0.99.0, silently. That is fixed too.

- **Only the last pass writes stream output**: the draw as the application
  made it (pass 2, or part F in a loop). Every earlier pass runs with the
  targets unbound.
  - Measured first (`pstest --soprobe`): a draw with its targets unbound
    writes nothing. This holds on WARP and the 1070, for both ways of
    unbinding (views of address 0, or a null array), and the debug layer is
    silent.
  - A vertex stage's passes before the query declare no stream output.
  - A pixel split's passes declare it as the application did.
- **The application's targets are now tracked** (`SOSetTargets` in
  `Dxr11GfxState`) and replayed. That also closes the gap the brief named
  for every split, compute ones included.
- **A split draw with no pixel invocation was skipped whole, silently**
  (`if (!drawCount) continue;`). With stream output declared, its vertex
  stages still write. Found by the first `--sonoraster` case: 216 bytes on
  WARP, 0 here. Such a draw now runs its passes over a one-node pool.
- **The 1070 rotates tessellated triangles for a geometry shader.**
  - Measured: behind triangle tessellation (tri and quad domains, either
    winding), a geometry shader receives every triangle's vertices rotated
    by one against the order the same pipeline without it rasterizes and
    streams out (72 of 72).
  - That order sets the leading vertex, so the pass-through the shim adds
    there (0.99.0) moved every flat attribute (`tess\ps_flat`: 5315 of 5315
    pixels against the 1070's own query-free control). It also moved the
    stream output order.
  - WARP does not rotate. Neither does the 1070 for isolines or without
    tessellation.
  - `tess_order.cpp` now measures it on the device once per domain and
    output primitive: a patch streamed out with and without a pass-through,
    shaders in `tess_order.hlsl` (`tools\build_tess_order.ps1`).
  - The pass-through emits in that order (`tess_gs` / `TessGs`, `rot`,
    byte-identical). The log says what was measured: tri cw and ccw and quad
    by 1, isolines by 0.
- **With stream output, the pass-through carries every domain shader
  output**, in rows past the key (`all_outputs` / `allOutputs`), since a
  declaration may name one the pixel shader does not read. Without it, the
  pipeline is refused (`ds_extra`, `--soextra`).
- **Still refused by name:** stream output behind an application's geometry
  shader whose rasterized stream is not stream 0 (`GsKey` writes the key on
  stream 0).
- **Found, not yet checked** (suspected, not measured), the next part of
  step 6:
  - A query begun before a split draw and ended after it (occlusion,
    pipeline statistics, stream output statistics) sees the shim's pass 0
    in the application's list, not the draw.
  - An application's geometry shader writing UAVs behind a RayQuery pixel
    shader runs once a pass. A geometry shader runs once a primitive, so the
    writes repeat. A vertex, hull or domain shader's invocation count is the
    implementation's anyway.
- **Tests:**
  - `pstest --so`, `--sonoraster` and `--soextra` write `<out>.so`, which
    `diff` compares.
  - Behind tessellation the oracle is the 1070's own query-free run, stream
    output included (the suite moves the control's `.so` beside the replay),
    because WARP orders tessellated triangles otherwise.
  - 24 new dispatch cases. Poisons:
    - 19: every pass writes stream output.
    - 20: no pass does.
    - 21: the 0.99.0 emit order.
    - 22: the domain shader's other outputs left out (refused, no image).
    - The existing poisons diverge where they apply.
  - New cases `tess\ps_flat`, `ps_flat_ctl`, `hs_tri_ccw`, `hs_quad`,
    `ds_quad`, `ds_extra`.
  - Rewriter checks 177 of 177 (each rotation emits its own order; NORMAL0
    carried only with all outputs).
  - Dispatch suite dispatch suite green (93 draw cases, 24 new, 268 poison checks), Escher 845 of 845 byte-identical.

## 0.101.0

**Plan step 6 c: a RayQuery vertex shader BESIDE a RayQuery pixel shader is
drawn.** Refused by name in 0.100.0.

- **Two stages, one root signature.** The vertex stage is 0.100.0's split
  (passes 0 and 1 as points, its query, its rounds), with no pass 2 of its
  own; the pixel stage is the pixel split (0.91.0 to 0.99.0) of the draw as
  made with the vertex shader's part B (or F) as its vertex shader. The pixel
  stage's passes run part B, which finds its vertex node, so both node pools
  are bound at once: the application's root signature gains a third shim
  parameter, a root UAV at u1 in the shim's space, and the vertex stage's
  parts are moved there (`scratch_reg` / `ScratchRegister`, byte-identical:
  the handle and its resource record, at 6.5 and 6.6).
- **At submit**, two pending draws: the vertex stage's (its pass 0 recorded
  with the draw, IAVertices), whose last list draws the pixel stage's pass 0
  in place of a pass 2; then the pixel stage's, which waits for that list and
  reads its count. **An indirect draw's pixel pass 0 runs the commands one by
  one**, each with its index: as one `ExecuteIndirect` every command after
  the first gave part B draw index 0, it found no node, wrote no position,
  and the count came out short (6105 pixels wrong, found by the first test).
  Its commands are the ones the vertex stage counted.
- **A pixel shader's inputs loaded inside the query region, moved out**
  (`_hoist_inputs` / `HoistInputs`, both rewriters): DXC at 6.6 put a
  `loadInput` of `ps_vsq_sm66` between the trace and the committed reads,
  and the split refused it as a pixel op in compute. A load at constant
  places is pure, so it moves to the start of the function and the split
  runs again. Any draw stage; not specific to a vertex query.
- **The suite deleted no image before a poison run**, so a poison that
  removed the device left the previous image and compared as a MATCH. Found
  by the first poison 18 (which bound the pixel stage's own pool at u1 and
  removed the device); a case expected to match could have passed that way.
  Each poison run now starts without the image. Poison 18 is now: the vertex
  stage's lists emptied after its query (14152 of 14152 pixels diverge).
- **Tests.** New `ps_vsq` (and at 6.6), `ps_vsq_loop`, `ps_vsq_uv`, beside
  `vsq_base`, `vsq_back` (new), `vsq_base_sm66`, `vsq_loop` and `vsq_plain`: instanced,
  indirect, a count buffer, the stream form, both at 6.6, either query or
  both in a loop, tessellation or a geometry shader between. All match WARP;
  poisons 6, 7, 9, 11, 15, 17 and 18 diverge where they apply (8 and 10
  cannot show on the grid, named). **Poison 9 was order-dependent behind
  `vsq_base`** (its instance in front drawn last, so a pixel mostly finds
  its own node anyway: 2 runs of 20 matched, one in the suite); `vsq_back`
  draws the instance in front first, 20 of 20 diverge. Rewriter checks 170 of 170 (the four
  pixel shaders split, the register move on four vertex shaders), dispatch
  suite 258 of 258, Escher 845 of 845 byte-identical.
- **Still refused by name:** a RayQuery vertex shader with stream output,
  the next part of step 6.

## 0.100.0

**Plan step 6 c: a RayQuery VERTEX shader is drawn.** Until now one was
forwarded to the Tier 1.0 driver unchanged and failed, logged as the next
part of step 6.

- **Probed by hand first** (`pstest --vsprobe`): pass 1 draws the draw's
  vertices as a point list with part A writing a node each, keyed by
  (`SV_VertexID`, `SV_InstanceID`), Q runs the queries, pass 2 is the real
  draw with part B finding its node. An indexed grid with shared vertices, a
  base vertex of 3 and two instances: 14152 pixels, 0 differ; leaving the
  instance out of the key, 1555. **Measured: the 1070 ran the vertex shader
  1216 times for 578 vertices** (WARP 646), so how often pass 1 runs it is
  the hardware's, and repeats are legal: every repeat writes the same node.
  A vertex shader with no outputs runs in such a pass, with no pixel shader,
  on both.
- **The split's vertex mode** (`split.py`, `split.cpp`, byte-identical) is
  the pixel mode's nodes and parts, keyed by the vertex in the key's x, the
  instance and the draw (`_vs_prepare` / `VsPrepare` add `SV_VertexID` and
  `SV_InstanceID` to its inputs when it does not read them). The query in a
  loop (rounds, part F) and outputs written before the query come with it.
- **Passes** (`Dxr11DrawMaker::TryCreateVertexDraw`): passes 0 and 1, and B's
  rounds, draw part A (or B) alone as points, no other stage, no stream
  output, no strip cut, writes and tests off (kind 4, both forms); pass 2 is
  the application's pipeline with B (or F) as its vertex shader. **Pass 0's
  count is the draw's `IAVertices`**, from a pipeline statistics query
  resolved into its readback: the vertices a point-list draw reads, at most
  one invocation each, where a count of invocations would not bound pass 1's.
- **Refused by name:** a RayQuery vertex shader beside a RayQuery pixel
  shader, and one with stream output (designed: only pass 2 has it; refused
  until a test shows it), the next parts of step 6.
- **Tests.** `pstest --vs` (its pixel shader `--ps`, or one writing its
  `TEXCOORD0`) draws over the probe's grid; new `vsq_base` (and at 6.6),
  `vsq_plain` (reads neither id, an alpha-tested Proceed loop), `vsq_loop`,
  `hand\vsq_out` and `hand\vsq_out_tex` (outputs before the query, which DXC
  never emits), `gs_grid` and `ds_pass`. Instanced, indirect, with a count
  buffer, the stream form, at 6.6, the query in a loop, before tessellation
  and before a geometry shader: all match WARP. `DXR_TIER11_SPLITPOISON=17`
  (the vertex out of the key) diverges in every case. Measured on the way,
  each against a query-free control: `gs_dup` on the grid ties in depth
  (103 pixels apart with no query), so `gs_grid` gives each primitive its
  own depth; `ds_fold` drops the vertex shader's coordinate, so `ds_pass`
  carries it. Poison 14 cannot run here (a pass before the query keeping a
  depth test with no position is not created), and poison 13 on
  `hand\vsq_out` leaves B without `SV_Position`, which is invalid, hence
  `vsq_out_tex`. Rewriter checks 162 of 162, dispatch suite 248 of 248, Escher
  845 of 845 byte-identical.

## 0.99.0

**Plan step 6 b, eighth part: a RayQuery pixel shader behind tessellation
is drawn.** Refused by name since 0.91.0; mesh pipelines still are.

- **The key has the triangle's domain points.** Every triangle of a patch
  has the patch's `SV_PrimitiveID`, so behind tessellation the key adds the
  primitive's domain points, u and v of each as bits (a line's two and a
  zero, a point's one and zeros): two primitives of one patch never share
  them. The hull shader passes the instance on (`hs_inst` / `HsInst`), the
  domain shader writes a nointerpolation `uint3 DXR_TIER11_TESS` (instance,
  u, v; `ds_tess` / `DsTess`), and the geometry shader writes the key and
  the points (`DXR_TIER11_KEY`, `KEYA`, `KEYB`) from its input vertices:
  the application's (`gs_key` / `GsKey` in a tessellation mode), or, when
  there is none, a pass-through the shim adds (`tess_gs` / `TessGs`): one
  invocation a triangle, line or point (the hull shader's output
  primitive), its vertices emitted in order as one strip, so the primitive,
  its winding and its leading vertex stay as they were; it writes what the
  pixel shader reads from the domain shader's output of the same semantic,
  and `SV_PrimitiveID` from its own input. All byte-identical. The node key
  is 14 dwords behind tessellation (8 otherwise). Rows: the instance past
  the vertex shader's outputs and the hull shader's inputs, again past the
  hull shader's outputs and the domain shader's inputs, `DXR_TIER11_TESS`
  past the domain shader's outputs and the geometry shader's inputs, the key
  past the pixel shader's inputs and the geometry shader's outputs.
- **A bug found building it, before it shipped:** helper nodes xored a
  neighbour's hash with the lane's whole hash, its own pixel included, in
  place of the domain points' part alone, so a helper lane's node went into
  another list: `ps_deriv` behind tessellation was 789 pixels off. Both
  rewriters had it identically. The points' part is a chain of its own now.
- **Measured: WARP is not the oracle for every tessellated draw.** A
  query-free control told each apart from the shim: a `sin()` fold placed
  vertices apart (36 pixels); a smooth crease made slivers, interpolated
  apart; a triangle the clipper cut was interpolated apart; layers of a fold
  tying in depth came out in different orders (the tessellator's order
  within a patch is the implementation's). `ds_fold` is built so none of
  that happens: exact products, the crease on a line of the tessellation,
  inside the viewport, the depth from both domain coordinates and parallel
  to no triangle's y. Isolines WARP draws wrongly, only each patch's
  horizontal line; the 1070 draws the crossing fan as written. For those,
  and for `gs_dup`'s strips behind tessellation, `pstest --replay`: the
  1070's own image of a query-free control (`ps_gs_ctl`) gives each pixel's
  winning fragment, and WARP runs the query for exactly that fragment in a
  compute shader (`ps_gs_replay`).
- **Refused by name:** a hull shader without a domain shader or the reverse;
  a hull shader with no output primitive; an application geometry shader
  behind tessellation whose input is not a point, line or triangle; mesh and
  amplification pipelines, the next part of step 6.
- **Tests.** `pstest --hs` / `--ds` (each triangle of the draw a patch of
  three control points); new `hs_tri`, `hs_point` (16 ways, into points),
  `hs_line` (four isolines of eight segments), `ds_fold`, `ds_line` (lines
  of a patch crossing at its centre). Against WARP: `ps_gs` drawn directly,
  as an indirect draw of instanced commands and in the stream form,
  `ps_inst` instanced, `ps_base` (the patch's `SV_PrimitiveID` through the
  pass-through), `ps_deriv` (helper nodes), `ps_loop` (rounds), points. By
  replay: isolines directly and indirect instanced, and behind tessellation
  and `gs_dup` directly, in the stream form and indirect instanced.
  `DXR_TIER11_SPLITPOISON=16` (the domain points out of the key) diverges in
  every case where it can show. Rewriter checks 156 of 156, dispatch suite
  236 of 236, Escher 845 of 845 byte-identical.

## 0.98.0

**Plan step 6 b, seventh part: a RayQuery pixel shader behind a geometry
shader is drawn.** Refused by name since 0.91.0; tessellation still is.

- **The geometry shader writes the key.** Its primitives overlap at a pixel
  with one `SV_PrimitiveID`, and a pixel shader behind it may read
  `SV_PrimitiveID` only if it writes it (measured: the debug layer refuses
  the linkage otherwise), so the shim rewrites it for its own passes
  (`gs_key` / `GsKey`, byte-identical): before every emit it writes a
  nointerpolation `uint3 DXR_TIER11_KEY`, the instance of the draw (the
  vertex shader's `DXR_TIER11_INSTANCE`, read through the geometry shader's
  inputs), its input `SV_PrimitiveID` (added to its inputs when it does not
  read it) and its GS instance and emit count (`instance << 16 | emits so
  far`). The pixel shader's parts read it in place of `SV_PrimitiveID`, and
  the node key grows a word for the emit (eight dwords now; 0 without a
  geometry shader). Rows: the instance past the vertex shader's outputs and
  the geometry shader's inputs, the key past the geometry shader's outputs
  and the pixel shader's inputs.
- **Measured first:** a triangle's nointerpolation values are its leading
  vertex's, and triangle i of a strip leads with vertex i, on WARP and the
  1070 alike, so no two triangles of one invocation share a key. The 1070
  has no barycentrics (`BarycentricsSupported` 0, WARP 1), so a pixel shader
  cannot read all three vertices of its triangle; the key has to come from
  the stage before it.
- **Refused by name:** a geometry shader writing a stream other than the
  first; tessellation (`SV_PrimitiveID` is the patch's, shared by all its
  triangles), the next part of step 6.
- **Tests.** `pstest --gs` puts a geometry shader between the stages; new
  `gs_dup` (instanced, a triangle and a strip of two emitted from each,
  overlapping) and `ps_gs` (its ray from the coordinate the geometry shader
  moves). Matches WARP drawn directly, as an indirect draw of instanced
  commands, and in the stream form; `DXR_TIER11_SPLITPOISON=15` (the emit
  left out of the key) diverges at 2390 pixels. Rewriter checks 146 of 146.

## 0.97.0

**Plan step 6 b, sixth part: a RayQuery pixel shader in a pipeline made by
the stream form, `CreatePipelineState`, is drawn.** Until now the stream
form split only compute pipelines; a graphics stream with a RayQuery pixel
shader went to the Tier 1.0 driver unchanged and failed. Unreal makes all
its pipelines this way.

- **Every pass is made from a copy of the application's own stream**
  (`psostream::Copy`, with `Find` and `Append`): its root signature,
  vertex and pixel shaders replaced and its cached blob dropped, and for
  the passes that test nothing its blend state (write masks off, no alpha
  to coverage) and depth-stencil state (`DEPTH_STENCIL`, `DEPTH_STENCIL1`
  or `DEPTH_STENCIL2`: no depth or stencil test, no depth bounds),
  appended where the stream leaves either at its default, which writes and
  tests. Everything else the stream carries goes through as it was, which
  converting to the struct form would have lost (view instancing, a newer
  rasterizer or depth subobject). The split itself is shared with the
  struct form (`Dxr11DrawMaker::TryCreateDraw`, a pass maker per form).
- **Tests.** `pstest --stream` makes the application's pipeline through
  `CreatePipelineState`, with `DEPTH_STENCIL1` and no `BLEND` (so the split
  appends one). `ps_base`, `ps_loop` (rounds and part F), `ps_deriv_sm66`
  (helper nodes, an indirect draw of instanced commands) and `hand/ps_out`
  (outputs before the query) match WARP that way.
  `DXR_TIER11_SPLITPOISON=14` (the stream's own blend and depth state left
  on the passes that should test nothing) diverges at every pixel, and
  cannot reach the struct form.

## 0.96.0

**Plan step 6 b, fifth part: a RayQuery pixel shader writing an output
before its query is drawn.** Refused by name since 0.91.0.

- **Part A's outputs wait in the node.** Each `storeOutput` A makes goes to
  a word of its node, as B's do in a loop (0.95.0). Without a loop, part B
  writes them first thing, its own writes after them, so a component both
  write ends as B left it, as in the shader; with the query in a loop, part
  F writes them with B's. Both rewriters, byte-identical.
- **DXC never emits it:** it merges every return into one exit block after
  the query (`ps_early`, a return before the query: the 0.87.0 path-around
  shape, every output in part B; also at `-Od`, and behind `[branch]` with
  writes). DXIL allows it, so the cases are made by hand from DXC's output,
  in `phase6/cases/hand` (assembled and signed by the suite; `pstest --ps`
  now takes a `.dxil` container on both WARP and the shim):
  `hand/ps_out.ll` (`ps_base` with the target's fourth component written
  before the query and not after it, the third before it and again after)
  and `hand/ps_loop_out.ll` (`ps_loop` with an output before the loop).
- **Tests.** Both hand cases match WARP, the first also as an indirect draw
  of instanced commands; the third component matching proves the order.
  `DXR_TIER11_SPLITPOISON=13` (B does not write A's outputs) diverges;
  `ps_early` matches with its poisons. Rewriter checks 144 of 144: the
  0.91.0 check that refused an output before the query is gone, the hand
  cases split instead.

## 0.95.0

**Plan step 6 b, fourth part: a RayQuery pixel shader with its query in a
loop is drawn.** Refused by name since 0.91.0.

- **Rounds over the draw, as 0.88.0 runs them over a dispatch.** Round 0:
  part A allocates its node, Q, then part B; a later round (its number at
  pool header byte 24, 12 being the count mode) has part A find its node by
  key, as B does, and resume at the loop's header; B's edges back to it
  store the resume state and raise the "again" flag (byte 16), read back
  after every round, a fence wait between rounds. A and B run with nothing
  written but the nodes and nothing tested.
- **Part F, new: the outputs written in one last pass, the draw as the
  application made it.** An invocation leaving the loop in a later round
  than another would reach the output merger out of its primitive's order,
  so B no longer writes its outputs: each `storeOutput` goes to the node
  (a word per component written), a `discard` to a word by atomic OR, and
  finishing sets a "done" word. F finds its node and writes the outputs, or
  discards (no node, not done, or discarded). Both rewriters, byte-identical,
  all four parts compared.
- **The query region now ends where the query's ops end when they are all
  in one block** (`_end_region` / `EndRegion`). DXC put the loop's query in
  its header, which branches out of the loop, so the nearest block after
  the ops was past the whole loop and the split refused. Tried only where
  the split would refuse, so nothing that split before changes; compute
  shaders of that shape split now too.
- **Refused by name:** with the query in a loop, a derivative after it of a
  carried value (helper nodes and rounds together), and an output written
  at a row computed at run time. Still refused, as in compute (0.88.0):
  committed reads inside a branch that leaves the loop, which put the
  region's exit past the loop.
- **Tests.** `ps_loop` (a trip count from the primitive and from what the
  queries find, a `break`, a `discard` after the loop) and `ps_loop_sm66`
  match WARP, 9550 pixels drawn; so does `ps_loop` as an indirect draw of
  instanced commands with a count buffer. `DXR_TIER11_SPLITPOISON=6` (no
  round after the first) diverges, and 7, 10 and 11 as before. Rewriter
  checks 142 of 142.

## 0.94.0

**Plan step 6 b, third part: a derivative after the query of a value
carried across it is drawn (helper nodes).** Refused by name from 0.91.0:
a helper lane has no node, so `ddx(t)` of what the query found saw its
neighbour's zeros.

- **Every lane of a quad writes its neighbours' nodes.** A helper lane runs
  part A like the others, only its writes are dropped, so its words are
  exact in its registers. In helper mode (a derivative or quad op in part B
  of a carried value) part A no longer stores its node along its paths:
  each path's words become phis at `sp.ajoin`, where every path of A meets
  and the quad has come together again. There a lane writes its own node,
  then one for each of its three neighbours, its key and words read by
  `QuadReadAcrossX`, `Y` and `Diagonal` (Shader Model 6.0). A live
  neighbour's node comes out twice, the same both times, and either is
  found, so no `IsHelperLane` (6.6) is needed. Pass 0 counts 4 an
  invocation; the pool and the query part's groups follow.
- **The draw's index is a root constant now** (b0 in the split's space,
  appended with the scratch buffer to the application's root signature,
  set per command by `SetGraphicsRoot32BitConstant`). 0.93.0 put it in the
  pool's header and read it by an atomic, because part B read it stale by
  a plain load; but an atomic in a helper lane returns nothing defined, so
  a helper would have found no node. A constant is defined for every lane
  of the draw and needs no barrier between commands. Both rewriters add its
  CBV record (`_draw_record`, the shape read off DXC at 6.5 and 6.6).
- **Refused by name:** helper nodes with a local array carried across the
  query (the nodes are built from words, not arrays).
- **Tests.** `ps_deriv` (`ddx` of the query's result, refused until now)
  and the new `ps_deriv_sm66` (`ddx` and `ddy` of the result and of a
  product with a carried cbuffer value, the ray from the primitive) match
  WARP, drawn directly, instanced, and as an indirect draw of instanced
  commands. `DXR_TIER11_SPLITPOISON=12` (no helper nodes written) diverges
  at 182 to 287 pixels, the quads on the triangles' edges; every earlier
  pixel case still matches with its poisons. Rewriter checks 140 of 140.

## 0.93.0

**Plan step 6 b, second part: an INDIRECT draw of a RayQuery pixel shader
is drawn.** 0.91.0 refused every `ExecuteIndirect` with a split pixel
shader bound.

- **Each command is a draw of its own, so the key gains the draw.**
  `SV_PrimitiveID` and `SV_InstanceID` start again every command, so two
  commands covering one pixel shared a key. Pass 0 is the application's
  `ExecuteIndirect` whole (counting needs no key); passes 1 and 2 run its
  commands one by one, `ExecuteIndirect` of one command at its offset, with
  the command's index written to pool header dword 24 before each. The node
  key is now seven dwords: x, y, primitive, sample, instance, draw, next.
  A direct draw is command 0.
- **A count buffer is read without touching its state**, the way 0.39.0
  reads indirect group counts: an `ExecuteIndirect` of the shim's own
  (`proxy/draw_count.hlsl`, a root constant and one group a command,
  `{k + 1, 1, 1, 1}` for command k) with the application's count buffer as
  its count, each command an atomic max of k + 1. The application left that
  buffer in the state an `ExecuteIndirect` reads, because it was about to
  do exactly that. Read back with pass 0's count.
- **DRIVER FACT, measured: part B read the index stale.** By a plain load,
  222 to 658 pixels of the last command's triangle came out undrawn (B found
  no node), in tile-shaped blocks, varying run to run, with transition
  barriers and then UAV barriers between the commands too, and the index
  written by `WriteBufferImmediate` or by `CopyBufferRegion` alike. By an
  atomic add of 0: 0 pixels, 3 of 3. Part B writes no UAV, part A does, and
  A labelled its nodes right. Both parts now read the index by the atomic.
  A helper lane's atomic returns nothing defined; it finds no node, which it
  has none of anyway.
- **FIXED, a bug of 0.92.0: the node pool was sized with a 5-dword key**
  (`Dxr11DrawPso::kKey`, a constant left at 0.91.0's value) while the
  rewriter wrote 6: every node past the first ran 4 bytes further, the last
  ones past the pool's end, inside the 64 KB rounding of the buffer, which
  is why no test saw it. The proxy now takes the key size from the split
  (`SplitResult::nodeKey`).
- **Refused by name**, the next part of step 6 b: a draw signature that sets
  root arguments (constants or root views per command), since the query
  part, one compute dispatch over every command's nodes, would need the
  values each command sets; and more than 1048576 commands.
- **Tests.** `pstest --indirect` (three commands, one triangle each, so every
  triangle is primitive 0), `--count` (a fourth command, the front triangle,
  that a count buffer of 3 holds back), `--indexed` (`DRAW_INDEXED`). New
  case `ps_draw`, its ray from the pixel, its depth and its primitive, so
  overlapping commands at one pixel trace different rays. Matching WARP:
  `ps_draw` direct, indirect, counted, indexed, counted and indexed;
  `ps_inst` indirect and instanced; `ps_around` counted.
  `DXR_TIER11_SPLITPOISON=10` (the key without the draw) diverges at 2145
  pixels; `=11` (the count buffer ignored, pass 0 included) diverges.
  Rewriter checks 139 of 139; Escher 845 of 845 byte-identical to 0.92.0.

## 0.92.0

**Plan step 6 b, first part: an INSTANCED draw of a RayQuery pixel shader
is drawn.** 0.91.0 refused it by name: `SV_PrimitiveID` starts again every
instance, so two instances covering one pixel with one primitive id shared
a key, and nothing in a pixel shader says which instance it belongs to.

- **The vertex shader passes the instance on.** At
  `CreateGraphicsPipelineState` the shim rewrites the pipeline's vertex
  shader (`instance_vs` in `split.py`, `InstanceVs` in `split.cpp`,
  byte-identical) for all three of its own passes: its `SV_InstanceID`
  (added to its inputs when it does not read it) written to a
  nointerpolation output `DXR_TIER11_INSTANCE`, in the first row past its
  own outputs and the pixel shader's inputs. The pixel shader's parts read
  it there; `SV_PrimitiveID`, when added, shares that row, as DXC packs
  the two (`vs_ref` / `ps_ref`, measured). The vertex shader's stale
  view-id state is dropped (optional, measured to validate). A key node is
  now six dwords: x, y, primitive, sample, instance, next. A non-instanced
  draw is the same path with instance 0.
- **Tests.** `pstest --inst N` draws N instances, each moved by its
  `SV_InstanceID` and at its own depth, the texture coordinate from the
  vertex before it moved so that instances at one pixel differ. New case
  `ps_inst` (its ray from that coordinate): 13020 pixels, matches WARP;
  `DXR_TIER11_SPLITPOISON=9` (the key without the instance, C++ rewriter)
  diverges at 2926, `=7` at all. `ps_base`, `ps_around` and
  `ps_around_sm66` instanced match too; =9 cannot show there, their rays
  are the pixel's and primitive's, the same for every instance. Not
  `ps_noprim` instanced: its `frac(uv.x * 7)` amplifies how WARP and
  NVIDIA interpolate a moved coordinate, 162 pixels apart with no query
  and no shim involved (measured with a query-free control). Rewriter
  checks: the split placed past a vertex shader's rows, and the vertex
  shader rewrite with and without `SV_InstanceID`, 138 of 138.
- Still refused by name, the rest of step 6 b: indirect draws, a derivative
  of a carried value, a query in a loop of a pixel shader, an output before
  the query, the stream form `CreatePipelineState`, geometry and
  tessellation stages, a pixel shader without `SV_Position`; and now a
  vertex stage that is not DXIL or has no signature.

## 0.91.0

**Plan step 6 a: a RayQuery PIXEL shader, unmodified, draws on the 1070.**
A pixel shader cannot run in a raygen, so until now its pipeline reached the
Tier 1.0 driver unexamined and failed with E_INVALIDARG, with nothing in the
log. Now `CreateGraphicsPipelineState` splits it across its draw, the design
the 2026-11-28 probe (`phase6/pstest.cpp`) checked by hand:

- **Four passes for one draw.** Pass 0: the draw with part A in a count mode
  (a header word says so), every invocation counting itself, the count read
  back, so the draw goes to submit like a deferred dispatch. At submit the
  node pool is sized from it and set up (list heads 0xFFFFFFFF, node 0
  zeros), then pass 1: the draw with part A, colour, depth and stencil
  writes off and the depth and stencil tests off (a superset of what the
  real draw shades; a pixel shader writing memory runs late-z, all of them),
  each invocation a node `{x, y, primitive, sample, next, its live values}`
  linked into a hashed list. Then Q, the query of every node, an ordinary
  RayQuery compute shader the shim lowers as any (64 nodes a group). Then
  pass 2, the draw as recorded with part B, each invocation walking its
  list for its own node by key and going on from the query. All on the
  application's root signature with the pool appended (the split's root UAV,
  visible to every stage); the draw's whole graphics state is replayed for
  the passes at submit and given back after pass 0.
- **The split's pixel mode** (`split.py` / `split.cpp`, byte-identical): the
  key's inputs are read from the signature, `SV_PrimitiveID` added when the
  shader does not read it (the rasterizer makes it), the sample index in the
  key when the shader runs per sample. In B the inputs, and pure arithmetic
  on what is made again, are made again rather than loaded, so a helper lane,
  which has no node, still computes them and a derivative of them is right.
  An invocation with no node (it discarded in A, or did not reach the query)
  is discarded in B too, going on with zeros for its neighbours. Q becomes a
  compute shader (no signature, numthreads(64, 1, 1)), its entry and
  properties rewritten in place (a node left behind named the function the
  lowering renames, and the flag correction found the old one first). A
  6.6 pixel shader's parts take their handles in the 6.6 form.
- **Refused by name, and drawing nothing**, each the next part of step 6:
  an instanced draw (`SV_PrimitiveID` starts again each instance, so the key
  needs the instance, which the stage before the pixel shader would have to
  pass on); an indirect draw; a pipeline with a geometry or tessellation
  stage; stream output; a query inside a loop of a pixel shader; an output
  written before the query; a pixel shader op inside the query region; a
  derivative after the query of a value carried across it (a helper lane
  carries none); a pixel shader that reads no `SV_Position`. A RayQuery
  vertex, hull, domain or geometry shader is now logged by name.
- **Tests.** `phase6/cases`: `ps_base` (the probe's), `ps_noprim` (no
  `SV_PrimitiveID`, a coordinate and its `ddx` after the query), `ps_around`
  (a discard, the query on one side of a branch, an alpha-tested Proceed
  loop), and the first and third at 6.6; `ps_deriv` and an output before the
  query are refused by both rewriters. `pstest --ps <file>` draws a case
  natively on WARP and through the shim on the 1070: all five match, 10478
  and 9527 pixels; `DXR_TIER11_SPLITPOISON=7` (no pass 1) diverges on all
  five, `=8` (the key without the primitive, in the hash and the compare)
  on the four whose ray depends on it. Rewriter checks 134 of 134; dispatch
  suite 194 of 194 plus every gate.
- Escher: all 845 dumped Unreal shader inputs lower byte-identically to
  0.90.0 (Unreal's RayQuery shaders are compute shaders).

## 0.90.0

**Plan step 5 f done: a barrier, wave op or groupshared access INSIDE the
Proceed body.** An any-hit's lanes are the driver's packing, not the compute
wave's (0.89.0), so the body cannot become one; until now such a query was
refused and drew nothing.

- **Stepped, its loop de-rotated, its body in compute.** The analysis now
  flags such a query the way it flags a query nested in another's loop, and
  the stepping pre-pass (0.79.0) takes it, de-rotating its loop first
  (`_derotate` / `Derotate`): the guard and the latch both branch to a new
  header holding the one `Proceed()`, two blocks after it go where each
  went (chosen by a first-time flag), and every phi of those blocks takes its
  value through a phi at the header. Stepped, each `Proceed()` is one search
  for the next candidate, front to back (a legal order), at that header. The
  split then has a query in a loop (0.88.0): the search in Q, the body in B,
  one candidate a round, so in a round the lanes in the body are exactly the
  threads with that many candidates, as in the original.
- **What the split needed for it.** An allocation with nothing of its query
  after it in its block (a search, allocated in the entry) moves down to its
  trace. A loop wholly inside a query's region (the search searching again
  behind an opaque hit) starts the region at its header, the whole loop in
  Q. The tightening is tried before every region refusal, not only the
  barrier one. **In a loop every part that uses a local array copies it in
  and out every round:** the stepped search's last candidate is written by
  one round's Q and read by the next round's, and the first build went round
  forever (65536 rounds, cut off by name) because only arrays a later part
  of the same round read were copied out.
- **Found doing it:** the stepping pass called `rayQuery_StateScalar.float`
  where the module declares `.f32`. Unseen since 0.79.0 because the lowering
  always rewrote those calls before anything assembled the stepped text; the
  split's Q is the first place it is assembled as it is. The groupshared
  refusal of the analysis is now raised after the queries are built, so a
  Proceed body touching groupshared memory is stepped first. Both rewriters,
  byte-identical; the CLIs' `split` folds first, as the proxy does.
- **Tests.** `gs_body` (a wave op and a groupshared read in the Proceed body,
  the body testing the candidate's type; groupshared and barriers around the
  query), at 6.5 and 6.6. Dispatch suite: `splitbody`, `splitbodystack` (two
  layers a ray: several rounds), `splitbodymixed`, `splitbodyind`,
  `splitbodystale`, all match WARP; poisons 6 and 1 diverge on it.
  Rewriter checks 127 of 127 (the 0.79.0 nested cases included, after the
  overload rename); dispatch suite 189 of 189 plus every gate.
- Escher: all 845 dumped Unreal shader inputs lower byte-identically to
  0.89.0.

## 0.89.0

**Plan step 5 f, first half: a barrier, wave op or groupshared access
between a query's ops, outside its Proceed body.** The query's region runs
from its first op to where its control flow rejoins, so a barrier between
`TraceRayInline` and the first `Proceed()`, or a wave op between the loop
and a committed read, fell inside it and was refused by name.

- **Tightened** (`_tighten` / `Tighten`, run only when the region would
  hold one, so every other output keeps its bytes): the query's allocation
  and trace move down to just before its next op in their block; the
  committed reads after its search move up to E, the nearest block after
  every op that changes the query (the state is final there: no trace,
  Proceed, commit or abort can follow), which is split after them, its
  successors' phis following the new block. What sat between lands in part
  A or B. Both rewriters, byte-identical.
- **Measured for the second half:** DXC validates wave ops in an any-hit and
  a closest-hit (`phase5/cases/reference/split_wave_ref.hlsl`), but the
  lanes an any-hit runs beside are the rays the driver packs together, not
  the compute wave's, so a wave op in the Proceed body cannot simply move
  into the any-hit. The exact route is the 0.79.0 stepping (each
  `Proceed()` a search for the next candidate, front to back) with the body
  in compute, one step per round as in 0.88.0; a rotated loop steps into
  two searches (guard and latch), which needs the split to take several
  regions. Next.
- **Tests.** `gs_mid` (a groupshared exchange across a barrier between the
  trace and the first `Proceed()`, its value read in the loop body; a wave op
  between the loop and the committed reads), at 6.5 and 6.6. Dispatch
  suite: `splitmid`, `splitmidsm66` (mixed scene), `splitmidind`, all match
  WARP; the split poisons 1 and 2 diverge on it. Rewriter checks 125 of
  125; dispatch suite 184 of 184 plus every gate.
- Escher: all 845 dumped Unreal shader inputs lower byte-identically to
  0.88.0.

## 0.88.0

**Plan step 5 e, first item: the query inside a loop, beside groupshared
memory and barriers.** Refused by name until now ("the query region is
reached again after its exit").

- **Rounds.** H is the header of the innermost loop holding the query and
  its exit. B runs from P to the end or back to H; a thread at H resumes in
  the next round's A, which runs from H to the query again. Every round is
  A, Q, B, with the same three shaders. How many rounds only the GPU knows,
  so a split in a loop runs at submit: after each round's B the shim reads a
  flag back (any thread went round) and runs another while it is set,
  waiting on its fence between rounds. A direct dispatch is queued for
  submit like a deferred one; an indirect one already was. Cut off, named,
  past 65536 rounds.
- **A** gets an entry of its own holding the local arrays, the prologue
  and the pure values the loop reads from before it (hoisted there), then
  the round from the header: the first enters at the shader's entry; a later
  one copies groupshared memory in and switches on the alive flag into a
  resume block per edge back to H, which loads that edge's phi values and
  stands in for it in H's phis. **A value from before the loop read inside
  it** gets a phi at H, the value itself on entering the loop and the stored
  one on a resume, so A stores it at every exit; a local array the loop uses
  is carried from round to round.
- **B** ends every way at a join that takes the barrier before groupshared
  memory is copied out (a return leaves the thread done, alive 0); an edge
  back to H goes through a block storing its resume code, H's phi values for
  that edge and the loop's local arrays, and setting the flag. In a loop
  every groupshared array A or B uses is saved. The header grows to 32
  bytes: the group counts, the round, the flag. Both rewriters,
  byte-identical, `dxrw split` says "in a loop".
- **Tests.** `gs_loop` (1 to 3 iterations a group, so groups leave in
  different rounds; each ray offset by a neighbour's previous hit exchanged
  through groupshared memory across two barriers; a value from before the
  loop read in it), at 6.5 and 6.6. Dispatch suite: `splitloop`,
  `splitloopsm66` (mixed scene), `splitloopind`, `splitloopstale` (scene
  GPU-written and rebuilt), all match WARP; 3 rounds counted where 3
  iterations run. `DXR_TIER11_SPLITPOISON=6` (no round after the first)
  diverges, and so do 1 and 2 on it. Rewriter checks 123 of 123; dispatch
  suite 181 of 181 plus every gate.
- Escher: all 845 dumped Unreal shader inputs lower byte-identically to
  0.87.0.

## 0.87.0

**Plan step 5 d, first item: a path around the query that rejoins past
where the query's control flow does** (P): the else-branch of an `if`
holding the query, which until now was refused by name.

- **Each such edge**, from a block X of part A to a block T of part B, goes
  through a block of its own in A (`sp.lx<k>`) that stores the alive flag
  3 + k and the values B reads that reach X, and copies out the local
  arrays B reads. Part B loads its values once, then switches on the flag: 1
  and 2 go to P, 3 + k to T through a block (`sp.bgx<k>`) that stands in
  for X in T's phis, so a phi's value for that edge is the one A stored.
- **What A stores at its tail is now only what reaches the query** (dominates
  its block): a value read only past P is defined on the else-branch alone.
  A value a leave block does not reach is not read on its path, so it is
  skipped there instead of refused. Both rewriters, byte-identical.
- **Tests.** `gs_past` (an inner `if` holding the query, whose false edge
  joins at P, inside an outer `if` whose else-branch works in A and joins
  past P; both divergent within a group, groupshared and barriers on both
  sides), at 6.5 and 6.6. Dispatch suite: `splitpast`, `splitpastsm66`
  (mixed scene), `splitpastind`, all match WARP;
  `DXR_TIER11_SPLITPOISON=5` (the path past P stores alive 2, so B resumes
  it at P) diverges on both and changes nothing where there is no such
  path. Rewriter checks 121 of 121; dispatch suite 177 of 177 plus every
  gate.
- Escher: all 845 dumped Unreal shader inputs lower byte-identically to
  0.86.0.

## 0.86.0

**Plan step 5 c, first item: values of other shapes cross the split.**
Measured first (`phase5/cases/reference/split_shapes_ref.hlsl`): DXC leaves
every groupshared variable a scalar or a one-dimensional array of scalars
(vectors and nested arrays flattened, `.v.1dim`; a struct one array a
field; a bool an i32), and a local array indexed dynamically an alloca of
`[N x scalar]`. So the gaps were element types and local arrays.

- **Groupshared of any scalar element type** (half, i16, double, i64 beside
  i32 and float) is saved per group, two dwords an element for double and
  i64.
- **Local arrays are carried per thread.** An alloca a later part uses is
  made again in that part's entry block and filled from the scratch
  buffer; A copies it out at its tail and in a path-around block, and Q
  copies one out again when B reads it too (Q may write it). Addresses in
  it (GEPs, and the bitcasts `llvm.lifetime` markers take at 6.6) are
  rebuilt. Both rewriters, byte-identical; one copier serves groupshared
  and local arrays.
- **Found doing it:** every block header Q copies loses its `; preds =`
  comment, which can name the entry block (the normaliser took it for a
  reference and labelled an empty entry). And the first test could not
  see the copy-out: DXC forwarded the element Q wrote to B as a phi, so B
  read it from the array only once it read an element that may alias it.
- **Tests.** `gs_shapes` (groupshared double and uint64_t arrays across the
  query; a local float array read for the ray, inside the query region and
  after it; a local uint64_t array written inside the region and read
  after), at 6.5 and 6.6. Dispatch suite: `splitshapes`, `splitshapessm66`
  (four geometries), `splitshapesind`, all match WARP;
  `DXR_TIER11_SPLITPOISON=4` (Q does not copy its arrays out) diverges.
  Rewriter checks: both inputs split, and a groupshared and a local array
  of handles refused by name by both. Rewriter checks 119 of 119; dispatch
  suite 174 of 174 plus every gate.
- Escher: all 845 dumped Unreal shader inputs lower byte-identically to
  0.85.0.

## 0.85.0

**Plan step 5 b, first two items: an indirect dispatch of a split pipeline,
and a path around the query that joins it after.** Both were refused by
name in 0.84.0.

- **Indirect.** `ExecuteIndirect` with a DISPATCH signature on a split
  pipeline is queued like any indirect lowered dispatch (the group counts
  captured on the GPU, read back at submit), and at submit A, Q and B are
  all issued on the dispatch list, since the scratch buffer's size and
  header need the counts. The split's recording is shared by the direct and
  the submit path (`SplitScratch`, `SplitBefore`, `SplitAfter`). Arguments
  in an upload heap still take the direct path.
- **A path around the query** (`if (c) { query }` and on, the commonest
  shape): an edge from part A straight to the block where the query's
  control flow rejoins (P) goes through a block of its own in A that stores
  the alive flag 2 and P's phi values for that edge. Q runs only for alive
  1; B resumes 1 and 2 at P. Q's copy of a P phi keeps only its incomings
  from the query region (and its header loses the preds comment, which the
  normaliser read as a reference to the entry block). Both rewriters,
  byte-identical. A path joining past P is still refused by name.
- **Tests.** `gs_around` (the query under an `if` divergent within a group,
  groupshared and barriers on both sides), at 6.5 and 6.6. Dispatch suite:
  `splitindirect`, `splitindirectgpu` (GPU-written, rebuilt scene),
  `splitindirectup`, `splitaround`, `splitaroundsm66` (mixed scene),
  `splitaroundind`; all match WARP. The split poisons 1 and 2 diverge
  indirect too; `DXR_TIER11_SPLITPOISON=3` (the path around stores alive 1,
  so Q runs for it) diverges on both around cases and changes nothing on a
  shader with no such path. Rewriter checks 116 of 116; dispatch suite 171
  of 171 plus every gate.
- Escher: all 845 dumped Unreal shader inputs lower byte-identically to
  0.84.0.

## 0.84.0

**Plan step 5, first version: a RayQuery compute shader beside groupshared
memory, group barriers or wave ops is split at its query and drawn.** Such a
shader cannot become a raygen (no thread group, waves laid out differently),
and until now it was refused and drew nothing.

- **The split** (`phase5/rewriter/split.py`, `proxy/rewriter/split.cpp`,
  byte-identical; `dxrw split`). Three compute shaders: A runs the original
  up to the first query op, Q is the query region alone (to the nearest
  block that post-dominates every query op), B runs from where its control
  flow rejoins. Values cross through a scratch buffer, a root UAV at u0 in
  the shim's space: per thread an alive flag and every scalar a later part
  needs (one dword, two for i64 and double), per group every groupshared
  array of i32 or float that A writes and B reads, copied out after a
  barrier in A and back in before one in B. Handles, cbuffer reads, thread
  and group ids and groupshared addresses are rebuilt instead. An early
  return before the query joins A's barrier with the alive flag 0, so Q and
  B return for that thread as the original did. Q is an ordinary RayQuery
  compute shader and is lowered as any. Each part drops the resource records
  it makes no handle for: lowered into a library an unused resource is an
  unused global, which the validator refuses.
- **The proxy.** `CreateComputePipelineState` splits a shader the lowering
  refuses for groupshared, barriers or wave ops, makes A and B on the
  application's root signature extended with the scratch buffer, and builds
  Q's state object on the same signature. `Dispatch` writes the group counts
  into the scratch buffer's header (`WriteBufferImmediate`), replays the
  application's bindings onto the extended signature, and runs A, Q (as any
  lowered dispatch) and B with UAV barriers between. A Q deferred to submit,
  its scene not read from its latest build yet, puts B in the segment after
  it. Scratch buffers are pooled and released through `gpu_hold`. The stats
  line counts split dispatches drawn and refused.
- **Tests.** `phase5/cases/split/`: `gs_orig` (a groupshared jitter across a
  barrier before an opaque query, the hit distance shared across a barrier
  after it, a wave op) and `gs_save` (groupshared written before an
  alpha-tested query and read after it, an atomic and a barrier after, whole
  groups returning before the query), each at 6.5 and 6.6. Dispatch suite:
  7 new cases, deferred to submit, mixed scene and four geometries included,
  all match WARP; `DXR_TIER11_SPLITPOISON=1` (B told one group fewer a row)
  and `=2` (A skipped) diverge; an indirect split is refused by name.
  Rewriter checks: the split in both rewriters on all four inputs, three
  parts and the lowered query part valid, and two refusals word for word.
  Rewriter checks 114 of 114; dispatch suite 165 of 165 plus every gate.
- Escher: all 845 dumped Unreal shader inputs lower byte-identically to
  0.83.0 (none of them is split: Escher has no such shader).
- **Refused by name.** For step 5's next version: an indirect dispatch of a
  split pipeline; a path around the query that rejoins after it; a query
  inside a loop; a local array or a groupshared variable of another shape
  crossing the split; a barrier or wave op inside the query region. On the
  limits list: a scratch buffer past 4 GB; a root signature with no room for
  the scratch buffer's root UAV.

## 0.83.0

**Plan step 4 d: collections, Unreal's way, and libraries through export
lists. Step 4 is done.** RayQuery in a raygen, closest-hit or miss now draws
however the application builds its pipeline: one state object, collections
linked into a pipeline, or a pipeline grown by AddToStateObject.

- **What a shader takes from the shim is read at run time.** Its first query
  slot and the pipeline's query slots joined the miss index as constants the
  shim appends to its local root signature (b0 in the shim's space, x the
  miss index, y the first slot, z the slots); the lowered TraceRay traces
  with ray contribution y + k and multiplier z. Until now both were literals,
  so a library could not be lowered before the pipeline linking it existed,
  which is what a collection is. Both rewriters, byte-identical
  (`point_queries`, `PointRaygenQueries`). A DXR shader that uses RayQuery
  and reads GeometryIndex() is refused by name: the shim reads its constants
  there.
- **Export lists.** A library included through one keeps its list, less the
  shaders the shim moved out; a library left exporting nothing goes. Every
  shader with RayQuery is removed from its library, exported or not (one it
  does not export would still make the driver reject the library), and only
  the exported ones are lowered. A renamed shader's shim shaders are named
  after the name it is exported by, so two libraries holding the same
  function do not clash; each lowered library is included through an export
  list that renames them.
- **Collections.** A collection is transformed like a pipeline and keeps its
  hosted shaders; a pipeline linking it takes them over, assigns every query
  slot and reads the identifiers. **D3D12 refuses a pipeline whose
  collections disagree with it on the shader or pipeline config**, so a
  linked collection built with other configs (one with no RayQuery at all,
  left as it was) is built again from its kept description
  (`pflags::CollectionOriginal`) with the pipeline's configs imposed
  (`rgq::Force`), through the device's own path.
- **Tests.** `gitest --collections` and `--grow` (AddToStateObject) with
  `--rgquery`, `--chquery` and both, at 6.5 and 6.6; the hit collection
  exports `ClosestHit` renamed `CH_a`. `--rgsplit` compiles the hit
  collection's library apart with no RayQuery, as Unreal compiles every
  shader alone, so the shim builds it again with the configs the raygen's
  query needs: 7 rebuilds a run, all match. All 11 shapes match WARP in all 7
  layouts. `DXR_TIER11_RGQ_POISON=3` (every shader told the pipeline has one
  query slot) diverges, as poisons 1 and 2 do on the collection shapes.
  Rewriter checks 108 of 108; dispatch suite 158 of 158 plus 39 raygen, closest-hit, miss and collection runs.
- **Refused by name, on the limits list:** a collection with RayQuery shaders
  linked through an export list; a closest-hit with RayQuery in a collection
  holding no hit group that imports it; GeometryIndex() in a DXR shader that
  uses RayQuery.
- Escher: all 845 dumped Unreal shader inputs lower byte-identically to
  0.82.0.

## 0.82.0

**Plan step 4 c: RayQuery in an application's closest-hit and miss is
drawn.** A closest-hit and a miss can call TraceRay, so their queries lower as
a raygen's do, one recursion level deeper.

- **Rewriter.** The shader is hosted as a compute shader as a raygen is
  (0.80.0); the lowering hands it back with a raygen's signature, entry and
  annotation, so a new pass gives it its own back (`rghost.restore_function`,
  `rg_host` `RestoreFunction`): its parameters, the function type they make,
  and the entry properties (shader kind, payload and attribute sizes) and
  parameter annotations the library gives it. The lowering no longer declares
  a dx.op function the module already declares (a closest-hit declares hit
  intrinsics the generated shaders call too: "invalid redefinition"). The
  strip matches a function type with parameters. `point_queries` takes the
  shader's first query slot of the pipeline's: several shaders share one
  shim block.
- **Proxy** (`proxy/rg_query`, reworked around HOSTED shaders). Each hosted
  shader's queries take ray contributions `base .. base + Q - 1` of the
  pipeline's query slots (at most 15, one scene copy structure). Its UNITS
  carry its appended arguments: a raygen or miss itself, a closest-hit each
  hit group importing it (`gidx::HitGroupUnits`), extended with that group's
  shaders. A closest-hit or miss raises the recursion depth by 1. At
  DispatchRays a new pass (`proxy/rg_table.hlsl`) copies every application
  record, raygen, miss and hit group alike, and writes the arguments into the
  records of each unit, recognised by identifier ON THE GPU; each hosted
  shader has a miss of the shim's after the application's, its miss index
  its own. That also lifts 0.81.0's refusal of a raygen record in GPU memory
  in a pipeline with several raygens. A dispatch reaching no hosted shader is
  forwarded untouched.
- **Tests.** `gitest --chquery`: the closest-hit queries from beside its hit,
  the lower half of the rays miss and the miss queries from their origin,
  both encoding the committed geometry, instance, contribution and primitive;
  with `--rgquery` the raygen, closest-hit and miss all hosted in one
  pipeline. All 7 layouts match WARP in 14 shapes (6.5 and 6.6, root SRV,
  table, heap index in a root CBV or constants, two misses, indirect, tables
  in GPU memory, GPU-written instances, two scenes). WARP removes its device
  on a heap-indexed scene traced from a closest-hit or miss (known since
  0.56.0), so those bind WARP's scene globally. `DXR_TIER11_RGQ_POISON=2`
  diverges; `--rgquery` still matches, and both its poisons diverge.
  `lib_chquery.hlsl` at 6.5 and 6.6: both rewriters byte-identical, valid,
  in the shared block's second slot of three. Rewriter checks 108 of 108; dispatch suite 158 of 158 plus the raygen, closest-hit and miss runs.
- **Refused by name, on the limits list:** more than 15 query slots in one
  pipeline; a closest-hit or miss query in a pipeline already at depth 31.
  RayQuery in an any-hit, intersection or callable shader: plan step 7.
  Collections and export lists: plan step 4 d, next.
- Escher: all 845 dumped Unreal shader inputs lower byte-identically to
  0.81.0.

## 0.81.0

**Plan step 4 b: RayQuery in an application's raygen is DRAWN.** The proxy
half of 0.80.0's rewriter half (`proxy/rg_query.{h,cpp}`). Until now such a
library was forwarded and the driver rejected the whole state object.

- **CreateStateObject.** Each raygen using RayQuery is lowered (0.80.0) into
  a library of its own and removed from the application's; a library left
  with no shader is replaced by it. The lowered TraceRay, and only it, is
  pointed at the shim's copy of the scene with (query k, queries), as the
  compute path's own layout does (0.61.0): `shimtrace.retrace` and
  `RetraceToShimScene` take the one payload overload to rewrite, so the
  raygen's own TraceRay is left alone. Its miss index is read at run time,
  as a GeometryIndex() read that geomidx turns into the constant at b0 in
  the shim's register space: the mechanism the 1070 has run since 0.44.0
  (`rghost.point_queries`, `rg_host` `PointRaygenQueries`). The raygen's
  local root signature gets the scene copy's address and that constant
  appended (`gidx::ExtendUnits`, `Extend` taking constants after the SRVs),
  so its own arguments keep their offsets. The shim's hit groups and miss
  join the pipeline with explicit local root signatures (a pair SRV, or
  none), so no default of the application's reaches them, and with every
  other association the raygen has by name. Payload and attribute limits are
  raised to the lowering's, a recursion depth of 0 to 1.
- **DispatchRays.** The three tables are copied on the GPU, by address, with
  the table copy pass (`gidx::CopyRecords`), so the application's records
  can be anywhere: the raygen record with the appended arguments, the
  application's misses then the shim's (the miss index is their count), the
  application's hit records then the shim's block, one per (instance,
  geometry, query), which the scene copy's contributions (base = the
  application's record count) point at. Which raygen a dispatch runs is read
  from its record; another raygen's dispatch is forwarded untouched. An
  indirect dispatch issued at submit takes the same path.
- **Tests.** `gitest --rgquery`: the raygen runs a query beside its own
  TraceRay (geometry 2 rejected, the answer encoding the committed geometry,
  instance, contribution and primitive), the hit shaders no GeometryIndex().
  All 7 layouts match WARP at 6.5 and 6.6, with the scene as a root SRV, in a
  table, through the heap (index in a root CBV or root constants), with two
  misses, indirect from upload and GPU memory, the tables in GPU memory,
  GPU-written instances and two scenes. `DXR_TIER11_RGQ_POISON=1` (the miss
  index at the application's miss) diverges in exactly the query's misses,
  4096 pixels a structure; `=2` (every record the first instance's
  contribution) wherever instances differ. The refusals below are shown
  logged by the suite.
- **Found doing it, fixed: a resource record whose type name holds a comma.**
  `%"class.RWStructuredBuffer<vector<unsigned int, 4> >"`: the Python split
  records on every comma and refused it; the C++ split right, but neither
  side's pattern for a 6.6 library record (a bitcast of the global) took a
  quoted type, so the C++ took the library's own global for a missing one
  and declared a 6.5 handle function nothing called, which the validator
  rejects. Both now split as the C++ model does and match quoted types;
  `lib_rgquery_vec_sm66.hlsl` is the case (0.80.0's C++ emits an invalid
  library for it, its Python refuses it). And a quoted global name's `\01`
  no longer reaches a regular expression replacement in the Python.
- **Refused by name, on the limits list:** a query whose scene is picked per
  ray among several scenes (the key table would need a capacity fixed when
  the application creates its state object); its scene in the raygen's local
  root signature; a scene not read from its latest build at the dispatch (not
  deferred to submit yet); a raygen record in GPU memory in a pipeline with
  several raygens; a miss or hit table of stride 0; a library with an export
  list or subobjects of its own, or a raygen associated by name with a
  library's subobject; a shader config not at state object scope;
  GeometryIndex() in the same pipeline. RayQuery in a collection, in a
  pipeline linking one, or in a closest-hit or miss: plan step 4 c.
- Rewriter checks 104 of 104; dispatch suite 158 of 158 plus the raygen
  runs. Escher: all 845 dumped Unreal shader inputs lower byte-identically
  to 0.80.0; none is a raygen with RayQuery.

## 0.80.0

**Plan step 4, first part: RayQuery in an application's raygen, the
rewriter half.** A raygen can call TraceRay, so its queries lower exactly as
a compute shader's do. Nothing in the proxy uses this yet: a library with
RayQuery in a raygen is still forwarded and refused by the driver, as before.
The proxy half is 0.81.0.

- **Probed first** (`gitest --dynmiss`): a TraceRay whose miss index is
  computed at run time selects that miss record on WARP and on the 1070, so
  the shim's own miss can sit after the application's, at an index the shim
  passes in. 16384 of 32768 pixels miss, all through the right record; a decoy
  at index 0 would have shown.
- **The raygen presented as a compute shader** (`phase5/rewriter/rghost.py`,
  `proxy/rewriter/rg_host.cpp`): the library with its other shaders, their
  entry points and annotations, and the declarations and resources only they
  used removed, the raygen renamed `@main` with a compute entry. The compute
  lowering turns it back into a library: the raygen under its own export
  name, its own TraceRay calls kept, and the generated shaders named
  `dxr11_rq_<raygen>_*` so they clash with nothing the application exports.
  An application struct named `Payload` is renamed first.
- **The library without the raygen** (`strip_function`): its function, entry,
  annotation, and what only it used; the RayQuery flag cleared; the module
  flags the remaining shaders need taken from the validator, which computes
  them ("Flags declared=D, actual=A", `fix_flags`).
- **The lowering, for a library's own resources:** a resource global the
  record already names is used as it is (no second declaration, the record
  left alone), in both forms (6.6 records bitcast a handle global); a load of
  a resource global, `createHandleForLib`, `DispatchRaysIndex` and
  `DispatchRaysDimensions` are rebuilt in the hit shaders like any other value
  the shader determines; the built-in attribute type is not declared twice.
  The C++ matched a resource record's type as the whole field where the
  Python matched a prefix, so it refused a 6.6 library's records; now a
  prefix in both.
- **Tests.** `phase5/cases/lib_rgquery.hlsl` at 6.5 and 6.6 (an alpha-tested
  query beside the raygen's own TraceRay): both rewriters byte-identical on
  both outputs, both valid and signed (`dxrw lowerraygen`,
  `dxrewrite.py lowerraygen`). Rewriter checks 103 of 103; dispatch suite 158 of 158.
- **Escher unchanged:** all 845 dumped Unreal shader inputs lower
  byte-identically to 0.79.0.

## 0.79.0

**Plan step 3 l, second half: a query used inside another query's Proceed
loop. Step 3 is done.** Refused until now: the outer loop became an any-hit
shader, which cannot call TraceRay, so the inner query had nowhere to go.

- **The outer query is STEPPED** by a new pre-pass (`phase5/rewriter/nest.py`,
  `proxy/rewriter/nest_step.cpp`, run after the NVAPI fold). Its loop stays in
  the raygen. Each of its `Proceed()` calls becomes a search by a fresh query
  on the same ray, which commits nothing and keeps the nearest non-opaque
  candidate past the last one yielded, by (t, instance, geometry, primitive).
  Front to back is a legal RayQuery order. A closer opaque hit the search's
  traversal committed is committed for the outer query, without the body, and
  the search runs again behind it. The outer query's state (last key,
  candidate, committed hit, abort) lives in local variables, so commits,
  `Abort()` and every accessor become stores and loads, and the body, inner
  query included, runs where TraceRay can be called. The searches are ordinary
  queries; nothing after the pre-pass knows a query was stepped.
- **Probed first:** the stepped form written by hand
  (`phase5/cases/probe_nested_step.hlsl`) gives the nested original's result
  on WARP (18496 hits), and through the shim on the 1070 the same, 0
  mismatches.
- **Also stepped:** a query traced again inside its own Proceed loop (refused
  since 0.73.0); the retrace starts a new search the next `Proceed()` steps.
- **Refused by name, on the limits list:** a stepped query whose body does
  something for a procedural candidate. The search records triangles only,
  because recording a box needs loop state in an intersection shader (already
  on the list). A box that passes through the body untouched (CandidateType()
  folded, no effect, loop state unchanged) is fine and checked.
- **Found doing it, fixed:** the analysis took ANY loop whose latch holds a
  query's `Proceed()` for that query's Proceed loop, without asking whether
  the latch branches on it. A query traced and proceeded once per iteration
  of an ordinary loop was refused ("unexpected header shape"); a lone
  `Proceed()` inside another query's loop, which stepping makes, was taken
  for that loop. Now the branch has to test the call. `rayquery_looped.hlsl`
  (three rays per pixel) matches WARP, 17268 hits.
- **Tests.** `rayquery_nested.hlsl` (back layer committed when the inner query
  finds something in front), `rayquery_nestedop.hlsl` (opaque geometry
  committed by traversal in half the quadrants, the body in the others),
  `rayquery_nestedloop.hlsl` (an inner query with a loop of its own, reading
  the outer candidate's t and the outer committed state),
  `rayquery_nestedfront.hlsl` (the front layer, and on a mixed scene),
  `rayquery_retraceinloop.hlsl`, and the old refusal case: all match WARP.
  `DXR_TIER11_NEST_POISON=1` (an opaque hit a search found is not committed)
  diverges in exactly the 9248 opaque-quadrant rays. Byte-identical in both
  rewriters; rewriter checks 101 of 101; dispatch suite 158 of 158.
- **Escher unchanged:** all 845 dumped Unreal shader inputs lower
  byte-identically to 0.78.0. None has a nested query.

## 0.78.0

**Plan step 3 l, first half: a resource indexed at run time inside the
Proceed loop.** Refused since the dynamic index work ("the index is computed
in the raygen and the any-hit shader is a separate invocation that cannot
see it"), in the Shader Model 6.5 form. The index is a value like any other.

- **The index is rebuilt where it can be** (a cbuffer read and arithmetic
  on it, as every other value the any-hit rebuilds) **and otherwise carried
  in the payload** (0.42.0's carried values); the handle is rebuilt from it,
  with `!dx.nonuniform` kept where the original had it.
- **A handle made inside the loop body** is what DXC emits for such an index,
  at 6.5 and 6.6 alike. Both hit shader generators now turn it into its
  library form (`createHandleForLib`). Found probing: the 6.6 form was not
  refused but failed at the assembler (`use of undefined value
  '@dx.op.createHandleFromBinding'`), so the shader was not lowered and the
  driver refused it. Loud, not drawn wrong.
- **A handle made before the loop** from a value the any-hit cannot rebuild:
  its index travels as a leaf of the chain that rebuilds it.
- **Tests.** `rayquery_dynloop*.hlsl`, eight cases (index rebuilt, carried,
  through `NonUniformResourceIndex`, handle made before the loop; 6.5 and
  6.6), each writing its candidates through the array inside the loop body
  under `--table` (real output at slot 2, decoys at 0, 1, 3): all match WARP,
  10837 hits. `DXR_TIER11_DYNIDX_POISON=1` (every handle a hit shader
  rebuilds from a run-time index takes element 0) gives 0 hits, diverging,
  on the carried form and the handle made before the loop. Byte-identical in
  both rewriters; rewriter checks 89 of 89 (the old refusal is an acceptance
  now); dispatch suite 150 of 150.
- **Escher unchanged:** all 845 dumped Unreal shader inputs lower
  byte-identically to 0.77.0.
- **Left of step 3 l:** a query used inside another query's loop. Its loop
  becomes an any-hit, which cannot call TraceRay. Design for 0.79.0: that
  query's loop stays in the raygen, each `Proceed()` one TraceRay that finds
  the next candidate front to back (the any-hit keeps the nearest candidate
  past the last one and ignores every hit), so the body, and the query inside
  it, run in the raygen. Refused by name until then.

## 0.77.0

**Plan step 3 k: several queries where one needs an intersection shader.**
Several queries in one entry point (0.43.0) shared one set of hit shaders,
the any-hit choosing the loop body by a query id the raygen stores in the
payload. An intersection shader has no payload, so a shader with several
queries where one serves procedural primitives was refused.

- **Records per query.** In such a shader every query now gets hit shaders of
  its own, generated exactly as for a shader with that query alone
  (`AnyHit_q1`, `Isect_q1`, `ClosestHit_q1`, `ClosestHitProc_q1`,
  `AnyHitProc_q1`; query 0's names unchanged), and its TraceRay passes its
  query id as the ray contribution. No query id is read by any of them.
- **Drawn in the shim's own record layout** (0.61.0), where the shim sets
  every instance's contribution: with Q queries the scene copy keeps Q ray
  contributions per (instance, geometry), the retraced calls pass multiplier
  Q, and record (i, g, k) holds query k's hit group of the kind instance i's
  geometry is, the rejecting procedural one where query k serves no boxes.
  Refused by name: a scene not resolved (the application's layout has no
  room for records per query), and more than 15 queries (one scene copy
  holds 15 ray contributions).
- **Found doing it, fixed:**
  - The shim's own layout of a tracked procedural query (0.71.0) never had
    its procedural any-hit: the state object was built without it and
    `CreateStateObject` failed (E_INVALIDARG), so such a query, wherever its
    scene needed the own layout, was refused ("could not draw it either").
    Measured: 8 of 8 procedural abort and break cases with the own layout
    forced fell back on 0.76.0; on 0.77.0 all 8 draw in it and match WARP.
  - The own layout wrote record (i, g) at `base + i * gmax + g`, right only
    while the scene copy holds one ray contribution per instance; a
    `GeometryIndex()` variant asking for more in the same process makes the
    copy hold more, and the records then sat where no ray looked. Now
    `base + i * kc * gmax + g * Q + k`, the copy's own stride.
  - The C++ rewriter emitted an empty operand for a procedural commit at a
    constant t (`ReportHit(float , ...)`); the Python wrote the constant.
    Reached by the old refusal case once it lowered.
- **Tests.** `rayquery_twoqproc.hlsl` (two procedural queries committing
  boxes at different planes, triangles under different rules) and
  `rayquery_twoqmix.hlsl` (a triangle query and a procedural one) match WARP
  on mixed scenes, with and without the kinds on their own records, and on
  boxes only. `DXR_TIER11_PERQUERY_POISON=1` (every query's boxes served by
  query 0's intersection shader) diverges in 7396 rays. Every dispatch case
  with the own layout forced: 133 of 133 match. Byte-identical in both
  rewriters on 76 lowered cases; rewriter checks 74 of 74 (the old refusal is
  an acceptance now); dispatch suite 142 of 142.
- **Escher unchanged:** all 845 dumped Unreal shader inputs lower
  byte-identically to 0.76.0. None of them has a query needing an
  intersection shader.

## 0.76.0

**Plan step 3 j: more than 16 carried values, and carried values of other
types.** Values the loop body reads from before it, loop state and values
leaving the loop travel in the payload; there were at most 16, each an
`i32`, `float` or `i1`.

- **The cap is measured, not assumed.** DXR sets no limit on a payload
  (`d3d12.h` has one for attributes, 32 bytes, none for payloads), and the
  GTX 1070 has refused two sizes before (124 and 128 bytes). So the 1070 was
  swept against WARP with a loop carrying K integer sums (each a different
  nonlinear function of the candidate, so DXC cannot merge them; on
  `--geom --stack`): every 4 bytes from 132 to 1032, and 1500, 2048, 3072,
  4096 and 8192 bytes, all match. 16384 could not be measured: that compute
  shader overflows the compiler's own stack, on WARP too. The cap is now 2024
  values, a payload of at most 8192 bytes.
- **Other types.** `half` (what DXC makes of `min16float`) travels in a
  `float` field, `i16` in an `i32`, `i64` in two `i32` fields, and `double`
  in two through `splitDouble` and `makeDouble`, as DXC does for `asuint`.
  Fields are now counted in 32-bit words.
- **Found doing it, fixed:** a loop left top-tested (0.72.0) whose header phi
  is used after the loop got the GEP of that phi's field defined twice in the
  raygen, once to start it and once to read it back; the assembler refused
  the module ("multiple definition of local value"), so such a shader was not
  lowered. `rayquery_toploopstate.hlsl`; the 0.75.0 rewriter refuses it.
- **Tests.** `rayquery_carrymany.hlsl` (77 values, a 400 byte payload),
  `rayquery_carrytypes.hlsl` (a `double`, an `i64` and a `min16float` read
  from a UAV, a `double` and an `i64` as loop state leaving the loop): refused
  on 0.75.0, both match WARP on one and two candidates and two instances.
  `DXR_TIER11_CARRY_POISON=1` (the high word of an `i64` or `double` dropped)
  diverges in 18496 rays; `DXR_TIER11_STATE_POISON=1` on the many-values case
  too. Byte-identical in both rewriters on 79 cases; rewriter refusal checks
  70 of 70; dispatch suite 135 of 135.
- **Escher unchanged:** all 845 dumped Unreal shader inputs lower
  byte-identically to 0.75.0.

## 0.75.0

**Plan step 3 i: `Abort()` outside the Proceed loop.** Refused until now
("traversal can only be stopped from the generated any-hit shader").

- **An `Abort()` ends the search, and only the `Proceed()` calls after it
  see that.** One that can reach the call where the search starts (with no
  other `TraceRayInline` of the query between) makes the search empty: the
  raygen keeps a flag the abort sets, cleared at the trace, and the
  `TraceRay` is traced with instance mask 0 when it is set, so nothing is
  met, nothing committed, the loop never runs and every chain call
  yields nothing. One after the search changes nothing and is dropped. One
  between two calls of a chain (0.74.0) is refused by name, since whether
  the next call yields would depend on code that runs after the search in
  the lowering. An `Abort()` DXC sinks into a break's way out still joins
  the body, as in 0.72.0, but only where nothing else reaches it.
- **The search now starts at the guard `Proceed()` wherever it is.** An
  abort between `TraceRayInline` and the loop puts the guard in a block
  after the trace's; the routing goes there and the phis after the loop
  name it. A bare `Proceed()` of a query forced opaque with an abort before
  it starts the search at itself.
- **Tests.** `rayquery_abortpre.hlsl` (an abort on every third column before
  the loop, one and two candidates), `rayquery_abortpost.hlsl` (after the
  loop), `rayquery_abortopaque.hlsl` (before the one `Proceed()` of an opaque
  query), `rayquery_abortchain.hlsl` (before a chain): all refused on 0.74.0,
  all match WARP. `DXR_TIER11_PREABORT_POISON=1` (the flag never read)
  diverges in 6256 and 4816 rays. `rayquery_refuse_abortbetween.hlsl`
  provokes the one new refusal. Byte-identical in both rewriters on 76
  cases; rewriter refusal checks 70 of 70; dispatch suite 129 of 129.
- **Escher unchanged:** all 845 dumped Unreal shader inputs lower
  byte-identically to 0.74.0.

## 0.74.0

**Plan step 3 g: `Proceed()` called without a loop, once or more. And a
fourth silent wrong result, fixed: a query never asked to `Proceed()` was
lowered as if it had searched.**

- **Never asked, never searched.** A query traced and then read without any
  `Proceed()` call has committed nothing, whatever its flags. The lowering
  traced it anyway: `rayquery_noproceed.hlsl` (forced opaque) gave 14450
  hits where WARP commits none, nothing logged. Now no `TraceRay` is emitted
  for it; the payload keeps its start values, nothing committed and
  `CommittedRayT()` the ray's TMax.
- **A chain of calls.** Each `Proceed()` yields the next non-opaque
  candidate, the code its true edge guards is that candidate's body, and
  after the last call the shader never asks again, so the search stops there.
  So the calls are one virtual loop: the any-hit counts candidates in the
  payload and runs the k-th call's body for the k-th, ending the search
  after the last call's (the 0.67.0 abort machinery, tracked where committed
  state is read, so opaque candidates met later are not committed); the
  raygen reads each call as whether that many candidates came, and each
  body's way out goes on from a block of its own. A bare `Proceed()` (result
  unused, not forced opaque), refused until now, is a chain of one with an
  empty body: opaque candidates are committed, the first non-opaque one
  stops the search.
- **Refused by name:** a `Proceed()` inside the body of the one before it
  (`rayquery_refuse_proceednest.hlsl`); code between two calls that writes
  memory a later body may read, since that body now runs during the search
  (`rayquery_refuse_proceedwrite.hlsl`); a body with more than one way out,
  or one not always followed by the next call; the candidate used where no
  call's result guards it; and a chain in a query that serves procedural
  primitives.
- **Tests.** `rayquery_proceed1.hlsl` (one call, a body that counts and
  commits), `rayquery_proceed2.hlsl` (two calls, the first body's value used
  after, the second commits), `rayquery_proceedbare.hlsl` (on `--opaquemix`):
  all refused on 0.73.0, all match WARP with one candidate per ray and with
  two (`--stack`). `DXR_TIER11_CHAIN_POISON=1` (every candidate runs the first
  call's body, nothing ends the search) diverges in 9423 and 18496 rays. The
  "no loop, not FORCE_OPAQUE" refusal test is flipped to an acceptance.
  Byte-identical in both rewriters on 71 cases; rewriter refusal checks 68 of
  68; dispatch suite 123 of 123.
- **Escher unchanged:** all 845 dumped Unreal shader inputs lower
  byte-identically to 0.73.0.

## 0.73.0

**Plan step 3 f: one query traced more than once.** A second
`TraceRayInline` on the same `RayQuery` object was refused ("more than one
TraceRayInline on one query").

- **Each search is a query of its own.** A `TraceRayInline` starts a new
  search and forgets the old one, so which search an op reads is a reaching
  definitions question: the traces that reach it with no other trace of the
  query between. Each search gets its own `TraceRay`, payload and names, and
  the shared any-hit picks its loop body by query id, exactly as several
  queries do since 0.43.0.
- **A search a branch chooses the ray of.** Traces on either arm of an `if`
  that meet before one Proceed loop are one search. The differing ray
  arguments become phis at the block holding the first `Proceed()`, where the
  `TraceRay` now goes (0.72.0 put it there), and the traces go. Refused by
  name: a different acceleration structure on each arm (a phi of resource
  handles), such a search into a top-tested loop or one with no guard
  `Proceed()`, an op of the query before the arms meet, and the query traced
  again inside its own Proceed loop (`rayquery_refuse_retraceinloop.hlsl`;
  the loop becomes an any-hit, which cannot call `TraceRay`).
- **A trace inside a loop** (one `TraceRayInline` run several times) already
  lowered; now tested.
- **Tests.** `rayquery_retrace.hlsl` (two searches, the second ray shifted,
  each with its own loop body), `rayquery_retracebranch.hlsl` (the flags and
  direction chosen by a branch), `rayquery_retraceloop.hlsl`: the first two
  refused on 0.72.0, all three match WARP on one triangle, four geometries and
  two instances. `DXR_TIER11_RETRACE_POISON=1` (every search runs the first
  one's loop body) diverges in 12212 rays; `DXR_TIER11_MERGE_POISON=1` (the
  first arm's ray on every path) in 2956. Byte-identical in both rewriters on
  65 cases; rewriter refusal checks 63 of 63; dispatch suite 116 of 116.
- **Escher unchanged:** all 845 dumped Unreal shader inputs (781, and the 64
  from the 0.72.0 run) lower byte-identically to 0.72.0.
- **0.72.0 in the game (2026-11-23, 2 min 24 s):** clean end marker, 163
  RayQuery shaders lowered, 0 not lowered, no `CreateStateObject` failure,
  11701 lowered dispatches drawn (all indirect), REFUSED 0 of every kind, no
  device removal.

## 0.72.0

**Plan step 3 e: a `break` or `return` out of the Proceed loop body, and
loops with several exits.** All three were refused: an edge out of the body
that did not go through the latch ("branches outside the loop"), and a loop
DXC leaves top-tested ("no Proceed loop", because the one `Proceed()` sits in
the header and the latch does not call it).

- **An exit ends the search and says which way it left.** A `break` or
  `return` leaves RayQuery with the committed state as it stands, as
  `Abort()` does, so the exit's tail in the any-hit stores its exit id (a
  payload field) and the values the code after the loop reads, sets the
  abort flag, and accepts (an exit through a commit) or rejects; the 0.67.0
  abort machinery then ends the search, tracked where committed state is
  read. After `TraceRay` the raygen branches on the exit id to where each
  edge went, through blocks of its own, so the phis there name a predecessor
  each.
- **What DXC sinks into the way out joins the body.** A commit or a candidate
  read just before a `break` lands in the block that leaves, outside the
  natural loop. Blocks the body reaches through a non-latch exit that hold
  the candidate's ops become part of the any-hit. Refused by name: such a
  block that code which did not leave through an exit also reaches (a
  candidate read after the loop, `rayquery_refuse_candafter.hlsl`), and a
  committed read there.
- **Top-tested loops.** `while (q.Proceed()) { ...; if (c) break; }` keeps
  its `Proceed()` in the header, which DXC does not rotate because the latch
  already exits. The header is then the latch: an edge into it ends an
  iteration, its phis are the loop state, and a `continue` (a second edge
  back) merges into the same loop.
- **Procedural bodies too.** The intersection shader notes an exit and
  reports it at its one exit as a hit of kind 127 - k (an `Abort()` stays
  127), which `AnyHitProc` turns into the exit id and the end of the search;
  so a procedural query with an exit is tracked procedural (0.71.0). Still
  refused there, as before: loop state or values carried out of a body that
  is also an intersection shader (no payload).
- **Traversal starts at the first `Proceed()`, not at `TraceRayInline`.**
  The `TraceRay` call and its routing now replace the branch the first
  `Proceed()` fed, so what the shader does between the two (a store the
  body's atomics add to, found by `rayquery_break.hlsl`) happens before any
  candidate, as it did. Every earlier case had nothing there, so nothing
  else moved.
- **Tests.** `rayquery_break.hlsl` (a break with a commit and one without,
  a per-candidate atomic, loop state leaving through the break),
  `rayquery_return.hlsl`, `rayquery_twoexits.hlsl` (top-tested, two exits
  into one block, a candidate value used after), `rayquery_proc_break.hlsl`
  (a commit-and-break and a return in a procedural body): all refused on
  0.71.0, all match WARP on one candidate per ray and on two (`--stack`), the
  procedural one on the mixed scene too. Order-free: both stacked layers have
  the same barycentrics, and the box test commits only the box it computes.
  `DXR_TIER11_EXIT_POISON=1` (an exit neither ends the search nor says which)
  diverges: breakstack 3025 rays, return 3025, twoexits 4624;
  `DXR_TIER11_PROCABORT_POISON=1` on the procedural case 5547. A break that
  commits cannot show a continuing search on the 1070, which meets the near
  layer first; the break without a commit can, whatever the order.
  Byte-identical in both rewriters on 61 cases; rewriter refusal checks 61 of
  61; dispatch suite 110 of 110.
- **Escher unchanged:** all 781 dumped Unreal shader inputs lower
  byte-identically to 0.71.0.

## 0.71.0

**Plan step 3 h, finished: `Abort()` in a procedural query, exact.** An
intersection shader can neither stop traversal nor write the payload, so an
`Abort()` there was dropped, writes beside it were refused, and an `Abort()`
or a committed read a triangle candidate reaches in a procedural query was
refused (0.69.0).

- **Tracked procedural**, for a procedural query with an `Abort()` anywhere in
  its loop, or committed state read where a triangle candidate reaches:
  - the ray is traced forced non-opaque, the 0.66.0 tracking, so every hit
    of either kind reaches an any-hit, the triangle one applying opacity;
  - a new procedural any-hit, `AnyHitProc`, records each procedural commit in
    the payload as the triangle any-hit does, and turns a hit of kind 127
    into `AcceptHitAndEndSearch`;
  - an `Abort()` in the intersection shader is noted and reported at its one
    exit as `ReportHit(RayTCurrent(), 127)`, so the body's own code after it
    still runs, as in RayQuery, and nothing after that invocation does;
  - every abort ends the search, triangle side too;
  - both closest-hits leave the payload alone once an abort has ended the
    search, since the hit it ended on is a stand-in and the payload already
    holds what was committed;
  - the intersection shader, now seeing the forced flags, takes the query's
    own as constants for its opacity accessor and for the culls traversal no
    longer applies (`CULL_OPAQUE` / `CULL_NON_OPAQUE`). Ray flags computed at
    run time are refused by name, the only new refusal.
- **Lifted:** writes beside an `Abort()` in a procedural body; an `Abort()` or
  a committed read reached by a triangle candidate in a procedural query.
  Committed state other than `CommittedRayT()` read where a procedural
  candidate reaches is still refused (no payload in an intersection shader),
  now checked against what that candidate reaches rather than the whole body.
- **What can be measured, and what cannot:** an abort's effect on committed
  state depends on traversal order, which RayQuery leaves to the
  implementation, so the order-free test is the COUNT of body runs. A body
  that counts, commits and aborts runs once per ray on any implementation.
  `rayquery_proc_writeabort.hlsl` (two stacked boxes) and
  `rayquery_proc_abortmix.hlsl` (either kind first, the mixed scene): both
  refused on 0.70.0, both match WARP now; `DXR_TIER11_PROCABORT_POISON=1`
  (the abort unreported) diverges in 7396 rays. `rayquery_proc_abortcmt.hlsl`
  (commit then abort, committed status, t and instance read; the box in front
  of the triangle, so order-free) matches opaque and not, on one box and the
  mixed scene: the committed state survives the stand-in hit.
  `rayquery_proc_abort.hlsl` (0.68.0) still shows the near box never
  committed. Dispatch suite 102 of 102, rewriter suite 59 of 59.
- **Escher unchanged:** all 781 dumped Unreal shader inputs lower as before,
  pattern 3; none is procedural.

## 0.70.0

**A third silent wrong result in procedural queries, fixed:
`CandidateProceduralPrimitiveNonOpaque()` was folded to true.** The comment
said only non-opaque procedural primitives reach a Proceed loop. Every one
does: RayQuery hands each box to the body, and this accessor is how the body
tells an opaque one. Measured on an opaque box (raytest's `opaque` pattern):
7396 rays read it non-opaque.

- **Now computed in the intersection shader, as traversal decides it:** the
  ray's `FORCE_OPAQUE` / `FORCE_NON_OPAQUE` first, else the record's word 2,
  which since 0.66.0 holds the instance's force flags, else the geometry's
  `OPAQUE`, for every geometry kind. A procedural query is traced with its own
  flags, so `RayFlags()` there is the query's. A procedural body reading the
  accessor now reads record data (`needs_record_constants`).
- **Measured, against WARP on the 1070:** `rayquery_proc_opacity.hlsl` on an
  opaque box, a non-opaque one, and both in the mixed scene: all match, the
  per-candidate histograms identical; on 0.69.0 the opaque box diverges in
  7396 rays. Dispatch suite 96 of 96, rewriter suite 57 of 57.
- **Escher unchanged:** no Unreal shader commits a procedural hit (0.69.0).
- **Still open, next: exact `Abort()` in a procedural body.** Found reading
  for it: exactness needs every commit to pass an any-hit that records it in
  the payload, so the trace is forced non-opaque, as 0.66.0 does for
  triangles. A procedural hit group then needs its own any-hit (recording
  procedural commits, ending the search for an abort reported as a hit of a
  reserved kind), and the intersection shader loses the query's own
  opacity and cull flags, which it would then take as constants (refused by
  name when they are computed at run time).

## 0.69.0

**Two silent wrong results, found starting on exact `Abort()` in a procedural
body, and fixed: a query was lowered as if the scene held only the kind of
geometry it commits.** RayQuery yields every candidate to the Proceed loop,
triangles and boxes alike, whatever the body commits, and commits an opaque
triangle itself. The lowering gave the other kind an empty hit group.

- **A procedural query lost its triangles.** Its triangle records ran
  `AnyHitNull`, with no closest-hit. Measured on `--mixed --contrib`, against
  WARP: a body counting every candidate missed 14450 triangle candidates
  (`rayquery_proc_tricand.hlsl`), and with the triangle opaque, the committed
  status and t came back wrong in 14450 rays (`rayquery_proc_status.hlsl`,
  raytest's `opaque` pattern), because the commit traversal made was never
  recorded. That one predates 0.68.0; the first became reachable with it.
  Now every procedural query is lowered with both kinds' shaders: the triangle
  any-hit made from the same body, and the triangle closest-hit.
- **A triangle query lost its boxes**, the mirror case. A body counting every
  candidate missed 7396 procedural ones (`rayquery_tri_proccand.hlsl`). Now a
  triangle query whose body WRITES where a procedural candidate can reach it
  gets the intersection shader made from its body too. The shader table
  serves both kinds for it (`m_servesProc`).
- **Where a candidate can reach is decided, not assumed:** CandidateType()
  folds to the shader's kind, so an `icmp` of it against a constant is known
  and a branch on one has a dead edge (`reach_as` in `rayquery.py`, `ReachAs`
  in `rq_analyze.cpp`). Only what a candidate of the other kind reaches has
  to be lowerable in the other shader.
- **Refused by name, all new, none reached by Escher:** committed state read
  where a triangle candidate reaches it in a procedural query (the payload
  cannot hold procedural commits); `Abort()` reached by a triangle candidate
  in a procedural query (not exact there yet); committed state read in a
  triangle query whose body writes for procedural candidates.
- **Escher unchanged, measured:** all 781 dumped Unreal shader inputs lower
  as before, pattern 3, none both-kinds, none refused. No Unreal shader
  commits a procedural hit, and none writes, aborts or reads committed state
  where a procedural candidate reaches it.
- **Measured, against WARP on the 1070:** the three cases above match;
  on 0.68.0 they diverge in 14450, 14450 and 7396 rays. `raytest --procch`
  (new) gives the harness's procedural hit group `ClosestHitProc`, as a
  both-kinds library exports it. Dispatch suite 93 of 93, rewriter suite 57
  of 57 with the three refusals provoked, Python and C++ byte-identical.
- **Still open, next:** exact `Abort()` in a procedural body (0.68.0), and
  `Abort()` reached by a candidate of the kind the query does not commit.

## 0.68.0

**Plan step 3 (spec item 3), gap h, the procedural half: writes in a Proceed
loop body that becomes an intersection shader.** Refused until now, on the
premise that the spec lets an intersection shader run more than once per
primitive "whatever the flags say".

- **The spec says otherwise, read again (Raytracing.md v1.49, dated
  2026-10-19, "Minor intersection shader details"; whether that text was
  there at 0.41.0 is not known):** an implementation may invoke an
  intersection shader redundantly unless the geometry carries
  `D3D12_RAYTRACING_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION`, and with it
  "must not redundantly invoke the intersection shader for the same ray and
  procedural primitive instance"; the flag "applies to all geometry types".
  The proxy has set it on every bottom-level geometry, AABBs included, since
  0.41.0. So a body's writes run once per procedural candidate, as in
  `Proceed()`: both rewriters accept them, the dead append bookkeeping went.
- **Still refused, by name:** a write beside an `Abort()` in such a body. An
  intersection shader cannot stop traversal, so the write would happen for
  AABBs RayQuery never yields.
- **Found reading it, and stated, not fixed:** `Abort()` in a procedural body
  was dropped with the comment "there is no later invocation to gate", which
  is wrong; traversal continues. The result is still one some traversal order
  gives wherever the body commits only a nearer hit independently of earlier
  commits, as the spec requires of procedural commits; a body whose commit
  depends on an earlier one can end differently. `rayquery_proc_abort.hlsl`
  is that case: the near box can be committed only after something else, and
  the body aborts on its first candidate. 0 of 65536 rays committed the near
  box on the 1070 and on WARP; the 1070 meets the near box first, so the gap
  is not observed here. It stays on step 3 h's list.
- **Measured, against WARP on the 1070:** `rayquery_proc_writes.hlsl` (a store
  and an atomic counting the body's runs per ray) on one box, on two stacked
  boxes (`raytest --proc --stack`, new: 7396 rays meet two candidates, the
  count identical on both sides), and on a mixed scene: all match.
  `DXR_TIER11_WRITE_POISON=1` (the stores dropped from the intersection
  shader) diverges in 7396 rays. `DXR_TIER11_NODUP_POISON=1` (the geometry
  flag left off) changes nothing on the 1070 in these scenes, so it is an
  instrument, not a gate: this driver did not repeat an intersection
  invocation even without the flag. Rewriter suite 51 of 51, Python and C++
  byte-identical on the new case. Dispatch suite 89 of 89.

## 0.67.0

**Plan step 3 (spec item 3), gap h: writes in the Proceed loop body, and
`Abort()` made exact.** Both were refused or approximate.

- **Any write in the loop body lowers**, not only a counter append: a plain
  store, an atomic. With `NO_DUPLICATE_ANYHIT_INVOCATION` on every geometry
  (set by the proxy since 0.41.0) the any-hit runs once per candidate
  `Proceed()` would yield, never after an `Abort()` (its flag is checked
  first), in an order that is implementation-defined for RayQuery too: the
  same writes. Still refused: a write in a body that becomes an INTERSECTION
  shader, which the spec lets run more than once per primitive.
- **`Abort()` stops the search.** It used to set a flag and let traversal run
  to its end, ignoring each later candidate. Now: commit then abort accepts
  the hit and calls `AcceptHitAndEndSearch()`; a bare abort in a query that
  never reads committed state ends the search too (the hit it commits is
  never read); a bare abort where committed state IS read traces the query
  forced non-opaque (the 0.66.0 machinery), so an opaque candidate met after
  the abort reaches the any-hit and is rejected, where before traversal
  committed it, which RayQuery never does. Appends next to an `Abort()` lower
  now for the same reason.
- **TWO DRIVER FAULTS, found by the new cases and fixed: payloads of 124 and
  128 bytes.** `rayquery_abortstack` carries enough values to make the payload
  124 bytes, and the 1070's driver access-violated inside `CreateStateObject`
  on it, 3 of 3, offline too; WARP builds it. Bisected
  (`phase5/cases/driver-crash/`, `pay124` and its controls): an any-hit
  reading the LAST dword of a 124 byte payload crashes; reading the last field
  of payloads from 80 to 260 bytes in steps of 4, only 124 does; a larger
  declared `MaxPayloadSizeInBytes` does not help. Padding it to 128 built, and
  then REMOVED THE DEVICE when dispatched, and so does a payload that is 128
  bytes by itself (`rayquery_carry128`, `carryout` with one more counter);
  run at 120 and at 132 to 156 bytes, all match WARP. So the lowering never
  emits 124 or 128: both get unused fields up to 132, in both implementations.
  No case before this one reached either size.
- **Measured, against WARP on the 1070:** `writes` and `writesop` (a store
  and an atomic, one candidate per ray, two quadrants opaque), `abortflag`
  (`--stack`), `abortcmt` and `abortcmtc` (commit then abort and a bare
  abort, `--opaquemix`, contribution 2), `abortstack` and `abortmix` (two
  candidates per ray, checks order-free that nothing commits after the
  abort), `carry128`. `DXR_TIER11_ABORT_POISON=1` (the aborting query keeps
  its own flags) diverges in 11936 rays on `raytest --stackmix`, new: the
  back instance forced opaque. On `--stack --opaquemix` the poison MATCHED,
  because both layers are one structure and so one opacity per quadrant: no
  ray there meets both kinds, though the case's comment said it did. Dispatch suite 86 of 86. Rewriter suite 49 of 49, Python and C++
  byte-identical on all four new cases; the `abort` case renders only in the
  dispatch suite now, as it reads record words.

## 0.66.0

**Plan step 3 (spec item 3), gap c: committed state read inside the Proceed
loop.** Comparing a candidate's t with the committed one is the common alpha
idiom (`if (q.CandidateTriangleRayT() < q.CommittedRayT())`). It was refused.

- **The any-hit keeps the committed hit in the payload.** The raygen starts
  it at none, with t at TMax; the any-hit's accept path records t,
  barycentrics, status, the indices, the record words and the object-to-world
  rows; a committed read in the body loads them. The spec keeps an any-hit's
  payload writes whether it accepts or not, and an accepted hit is the next
  committed one, so this is RayQuery's committed state, candidate by
  candidate.
- **Opaque candidates are the hard part.** RayQuery commits them during
  `Proceed()` without yielding them, and a DXR 1.0 any-hit never sees them,
  so the payload would miss them. A tracked query is therefore traced forced
  non-opaque, with its own flags carried in the payload, and the any-hit
  decides opacity itself, before the body: the geometry's `OPAQUE` flag (a
  third word in each hit record, from the bottom-level build), the instance's
  `FORCE_OPAQUE` and `FORCE_NON_OPAQUE`, then the ray's, then
  `CULL_OPAQUE` and `CULL_NON_OPAQUE`. An opaque candidate is accepted
  without running the body, exactly as `Proceed()` would commit it.
- **The table carries opacity.** Records the application's layout would give
  two opacities (two instances, or a structure's builds, disagreeing) go to
  the shim's own layout, and a structure whose opacity is unknown (a
  deserialized one) is refused by name.
- **Procedural bodies:** `CommittedRayT` is `RayTCurrent()` in an
  intersection shader, which is exact; any other committed read there is
  refused (no payload).
- **Measured, all against WARP:** `cmt` (`--geom`), with two quadrants
  opaque (`--opaquemix`), contribution 2, the instance forced non-opaque and
  forced opaque, `CULL_OPAQUE`, `CULL_NON_OPAQUE`, `FORCE_NON_OPAQUE`, two
  queries, and two candidates per ray (`--stack`, the final hit only, since
  which candidate a body sees first is implementation-defined, on WARP too);
  procedural in a procedural and in a mixed scene. `DXR_TIER11_OPACITY_POISON=1`
  (every record not opaque) diverges in 9248 rays. Dispatch suite 78 of 78,
  rewriter suite 49 of 49.

## 0.65.0

**Plan step 3 (spec item 3, RayQuery in compute shaders): a `switch`
through the Proceed loop, Shader Model 6.6 resource arrays, and state carried
across candidates and out of the loop.** The step's full list was read off
the rewriter's refusals first (docs/tier11-plan.md, 3 a to l); these are a,
b and d.

- **a, `switch`.** Both CFG models followed only `br`; a switch spans lines,
  so its block had no successors and a Proceed loop through one was not
  found ("2 Proceed calls but no loop"). Now its default and case labels are
  successors, in both implementations. `rayquery_switch.hlsl` (`[forcecase]`
  in the loop and after it) matches WARP; it had been refused and forwarded,
  and the driver rejected the pipeline.
- **b, 6.6 resource arrays, and a silent wrong result found doing it.** The
  shape was read off DXC (`reference/lib_sm66_dynarray_ref.hlsl`): an array
  of handles, `getelementptr` at the register less the range's lower bound,
  `!dx.nonuniform` kept. The dynamic index was refused. The CONSTANT index was
  worse: the global was declared one handle, so `bufs[2]` bound element 0,
  silently. Measured on the 0.64.0 DLL: `rayquery_table_sm66` 0 hits of
  14450. Now `table66`, `dyn66`, `dynnu66` all match, the decoys making a wrong
  element write nowhere visible.
- **d, loop state.** A value the loop defines and code after it reads, and a
  loop-carried variable (a header phi: a count, the nearest t), were refused,
  or for a header phi emitted into the any-hit's entry block as invalid IR.
  The spec keeps an any-hit's payload writes even when it ignores its hit
  ("Any modifications made to the ray payload up to this point in the any
  hit shader are preserved"), so an any-hit invocation is one iteration: each
  header phi is a payload field the raygen starts and each iteration loads
  and, through a tail block per edge into the latch, stores again; each
  escaping value a field each iteration stores and the raygen loads after
  TraceRay; and a flag says whether any iteration ran, which picks the
  guard's edge the original would have taken. `rayquery_carryout.hlsl` (a
  candidate count, the nearest t, a value chosen with it) matches WARP on all
  18496 rays that saw a candidate; `DXR_TIER11_STATE_POISON=1` (no iteration
  stores) diverges. Refused by name: the same in an intersection shader (no
  payload), and a latch that computes something itself.
- **Measured:** rewriter suite, Python and C++ byte-identical on every case
  including the new ones; dispatch suite 66 of 66, 7 of them new, plus the
  state poison.

## 0.64.0

**Spec Tier 1.1 items 7 and 6: the extra vertex formats and the pipeline
flags.** The first version worked from the spec's own definition of Tier 1.1
(docs/tier11-plan.md), which lists seven additions; item 7 had never been
tracked.

- **Item 7, the vertex formats Tier 1.1 adds** for bottom-level builds
  (`R16G16B16A16_UNORM`, `R16G16_UNORM`, `R10G10B10A2_UNORM`,
  `R8G8B8A8_UNORM`, `R8G8_UNORM`, `R8G8B8A8_SNORM`, `R8G8_SNORM`): MEASURED
  native on the GTX 1070. `raytest --vformat N [--vstride S]` builds the
  triangle in each, the packed 3 and 6 byte strides too: every one bit-exact
  against WARP (max |dt| and |dbary| 0.000000), and 8-bit positions against
  float ones diverge in 2278 rays, so the case sees the format. No shim code.
- **Item 6, `D3D12_RAYTRACING_PIPELINE_CONFIG1`:** MEASURED that the 1070
  REJECTS a pipeline carrying one, as a subobject or declared in a library
  (`CreateStateObject` E_INVALIDARG), so until now an application using it
  got no pipeline at all. The ray flags themselves are native. So
  `proxy/pipe_flags` does what the spec says the pipeline flags mean, before
  anything else the shim does to a state object: every `TraceRay` in the
  pipeline's libraries gets the flags OR'd into its ray flags (a literal
  folded, a value through an `or`), a `CONFIG1` becomes a `CONFIG` of the same
  depth (a library's own too, written back as `!dx.subobjects`), and a
  collection linked with other flags is built again from a copy of its
  description the shim keeps for every collection.
- **`RayFlags()`**: the spec says the pipeline flags do not show up there.
  WARP shows them (measured, against the spec). The shim masks them off
  where that is exact, when every `TraceRay` of the pipeline passes literal
  flags without those bits; otherwise it cannot tell a ray the application
  flagged itself, leaves them showing, as WARP does, and logs it.
- **Measured:** `tier11/pflagtest.exe`, a triangle and a procedural box, the
  config as a subobject and in the DXIL, masked and not, in a collection,
  in a collection the shim has to build again (a second library tracing with
  cbuffer flags: "1 collection built again"), and grown by
  `AddToStateObject`: 12 of 12 against WARP (RayFlags() against the spec
  where masked). `DXR_TIER11_PFLAGS_POISON=1` (the config stripped, the
  flags not applied) diverges. Dispatch suite 59 of 59 with a vertex format section (13 cases) and a pipeline flag section (12); gitest matrix 511 of 511, plus 2 gates.
- **Tier 1.1 after this:** items 1, 2, 4, 5, 6 and 7 done; item 3, RayQuery
  outside compute shaders, is what is left.

## 0.63.0

**The shim's own layouts past the GTX 1070's local root signature limit are
drawn, and the limit itself was measured wrong.** The shim's own record
layouts (the `GeometryIndex()` variant, and a lowered RayQuery dispatch in
its own layout) give each shader that traces one root SRV per scene copy
it can trace, 2 dwords each. Past the size the 1070's driver takes, which
REMOVES THE DEVICE inside `CreateRootSignature`, both were refused by name:
many scenes at once (keyed slots, TraceRay arguments computed at run time),
or an application signature already near the limit.

- **Now:** past the limit the copies go in ONE descriptor table, 1 dword
  however many there are (form 1; the pair and key tables stay root SRVs),
  and if that does not fit either, everything in the table (form 2). Root
  descriptors stay wherever they fit, so Unreal's path is unchanged.
- **The descriptors** live in a reserve at the END of the heap bound at the
  dispatch (`proxy/heap_reserve`): every shader-visible CBV/SRV/UAV heap is
  created 4096 descriptors larger, and `GetDesc` is hooked to report the
  size the application asked for, so nothing of the application's reaches
  the tail. Ranges are cached by content and reused only when no work can
  read them (`gpu_hold`). With no heap bound, the shim binds its own for the
  dispatch. Measured first (`tier11/heapprobe.cpp`): descriptor heaps share
  ONE vtable (`D3D12Core.dll`, `D3D12SDKLayers.dll` with the debug layer),
  slot 8 is `GetDesc` with the `(this, RetVal*)` ABI; the 1070 creates a
  shader-visible heap of at most 1,000,000 descriptors, WARP 2 million. So
  a heap is grown only up to 1,000,000, which every device takes.
- **The variant's tables need no new shader:** in a table form each tracing
  record's selection is a range, and the table shader, told there is one
  sub-slot of one structure per range, writes the range's handle where the
  addresses went.
- **The limit was measured again, and the old rule was wrong.** A test
  signature the rule called safe at 191 dwords removed the device. The
  driver's rule, from 20 measured points (`tier11/lrsprobe.cpp` modes 8 to
  10), now `proxy/lrs_limit.h`: walk the parameters in order, costing a
  constant 1 dword, a root descriptor 2, a table 1; if a constants
  parameter ENDS past dword 64, the total may be at most its start + 128,
  otherwise 192. So a root descriptor before 64 constants leaves room for
  130, not 192, and the old check could have extended an application's
  signature into a device removal.
- **Measured:** `gitest --biglrs` pads the raygen's own signature to 191 of
  192 dwords (62 constants ending at dword 64, 63 root SRVs, a table), so
  there the table is the only way: all 7 layouts match, with the heap bound
  (`--localscenetable`, the reserve) and without (`--localscene`, the shim's
  own heap). The 0.59.0 gate case, 129 root descriptors, refused until now,
  matches. `DXR_TIER11_LRS_TABLE=1` or `2` forces a form everywhere:
  `tools/run_gitest_matrix.ps1 -Form 1` and `-Form 2`. Matrix 511 of 511 in root form and in both forced table forms, plus 2 gates.
  Dispatch suite with the own-layout cases in form 1; `DXR_TIER11_RANGE_POISON=1`
  (every descriptor of a range its first) diverges on two scenes.
- **Still refused by name:** an application signature with no dword left
  (`gitest --biglrsfull`, 192 of 192; the gate), and a heap already at
  1,000,000 descriptors when a table is needed (Unreal's bindless heap; its
  ray tracing heap is 250,000 by default). Also still: a scene not resolved
  through the root signature, and a build older than the last 8 kept.

## 0.62.0

**A deserialized acceleration structure is decoded, and drawn.** Unreal
loads offline structures by `CopyRaytracingAccelerationStructure(DESERIALIZE)`,
and what one holds is a driver-opaque blob: a bottom-level one's geometry
count and kinds, a top-level one's instances. 0.52.3 drew an instance on one
wrong (0 hits of 13872, nothing logged); since 0.53.0 both were refused by
name, the RayQuery path and the `GeometryIndex()` path alike.

- **Measured first**, `tier11/decodeprobe.cpp`, developer mode off: the
  copy mode `VISUALIZATION_DECODE_FOR_TOOLS` decodes a deserialized
  structure on WARP and on the GTX 1070 alike. A bottom-level one: its
  geometries' count and kinds (flags differ, 0 on the 1070 where WARP gives
  NO_DUPLICATE_ANYHIT; the spec says the geometry data only "roughly"
  matches). A top-level one: its instances exactly, as built. The spec says
  since its v1.19 that no copy mode needs developer mode. The probe's first
  version put triangles and boxes in one bottom-level structure, which DXR
  does not allow: WARP built it, the 1070 removed its device.
- **How** (`proxy/as_decode`): right after a DESERIALIZE the shim records
  the decode's size query into the application's list (8 bytes, in pooled
  buffers). A dispatch meeting the structure is deferred to its split
  instead of refused; there, the query having run, the shim decodes on a
  list of its own on the same queue, waits once, and the tracker takes the
  result (`astrack::ApplyDecoded`): a bottom-level structure's geometry count
  and kind, every top-level read that met it unknown read again from the
  instances it keeps; a top-level structure's instances, as a read of that
  build. Until decoded a deserialized structure counts as both levels.
- **Measured:** dispatch suite 59 of 59, 6 of them new: `deser`,
  `desergpu`, `deserind`, `tlasdeser` (a new `raytest --tlasdeser`: the
  dispatch traces a deserialized top-level structure), `tlasdesergpu`,
  `deserboth`. The two gates that expected a refusal now expect a match, and
  a poison (every decoded bottom-level structure one geometry short, every
  decoded instance's contribution one higher, `DXR_TIER11_DECODE_POISON=1`)
  must diverge: `raytest --deserialize` and `--tlasdeser` 4624 mismatches
  each, `gitest --deserialize` 4096 pixels a layout.
  `tools/run_gitest_matrix.ps1 457 of 457, plus the root signature gate`, 40 of them new
  `--deserialize` configurations, each refused until now.
- **Cost:** one wait at a split, once per deserialized structure a lowered
  or `GeometryIndex()` dispatch meets, which an engine does at load.
- **Still refused by name:** a scene not resolved through the root
  signature (judged over every live one), a build older than the last 8
  kept, and a raygen local root signature past the GTX 1070's limit.

## 0.61.0

**The RayQuery path draws the record layouts it used to refuse.** A lowered
RayQuery dispatch whose scene the application's records cannot serve was
refused, and drew nothing, in three cases: a record two instances put
different (contribution, geometry) pairs on, two live scenes that disagree
about a record when the dispatch traces both, and triangles and procedural
primitives on one record for a shader that commits procedural hits.

- **Measured first**, with a new `raytest --overlap` (with `--geom`: two
  instances of the four-geometry structure, the second's contribution one
  past the first's, so record c + 1 is geometry 1 of one and geometry 0 of
  the other): WARP 6936 hits, the GTX 1070 on 0.60.0 none, refused by name.
- **The shim's own record layout, as the GeometryIndex() variant has had
  since 0.46.0.** A second state object, built on first need: the lowered
  library's TraceRay calls are retraced to the shim's copy of each scene
  (`rq::RetraceToShimScene`, the variant's own pass), the copies in root SRVs
  of a raygen local root signature. In a copy instance i sits at contribution
  base + i * gmax, so every (instance, geometry) has a record of its own: of
  the one kind its bottom-level structure holds, carrying its own (geometry,
  contribution) pair, written on the CPU from the instances the shim read.
  Several scenes and scenes picked per ray by key work as in 0.59.0 and
  0.60.0, and the state object grows on demand the same way.
- **Only where it is needed.** A layout the application's records serve is
  drawn exactly as before, so nothing changes for Unreal's (0 refusals in the
  last Escher run). `DXR_TIER11_RQOWN=1` forces the own layout on every
  dispatch whose scene is resolved, as a check.
- **Deferred and indirect dispatches** get a copy of the build they were
  recorded against, not the latest: the tracker now keeps the instances of
  each structure's last 8 read builds (`astrack::InstancesAt`), and
  `shimscene::EnsureFrom` copies one of them. Forcing the own layout found
  both this and an empty scene (traced as it is: every ray misses).
- **Measured:** the dispatch suite 53 of 53, 6 of them new (`overlap`,
  `overlapgpu`, `overlapind`, `collapse`, `collapseboth` and `heapkey`, the
  scene picked per ray from two conflicting ones in the heap,
  `rayquery_geom_heapkey_sm66.hlsl`). The gate "both kinds collapsed onto one
  record is refused" is now the `collapse` cases. Three new gates, each a
  poison that touches only the own layout and must diverge: every record's
  pair from the first instance (2312 mismatches), every record the shader's
  own hit group whatever its kind (8022, exactly the triangle hits), every
  key to the first scene (4624). With `DXR_TIER11_RQOWN=1` all 117
  dispatches of the suite drew in the own layout and every case matched.
  Rewriter suite: the retrace of a lowered RayQuery library is byte-identical
  between Python and C++ and validates. `tools/run_gitest_matrix.ps1 417 of 417, plus the root signature gate`.
- **Still refused by name:** an instance on a bottom-level structure of
  unknown geometry (deserialized: next), a scene not resolved through the
  root signature (then judged over every live one), a build older than the
  last 8 kept, and a raygen local root signature past the GTX 1070's limit.

## 0.60.0

**A scene picked per ray at run time, and a scene the CPU cannot read, are
drawn** (the two refusals 0.59.0 left in item a). Until now a `TraceRay` on
an array of scenes at a dynamic element, on `ResourceDescriptorHeap[i]` with
`i` computed in the shader, or with `i` in a cbuffer the CPU cannot read (GPU
memory, a descriptor table), was refused whenever the shader's records
needed the shim's own layout.

- **Measured on 0.59.0 first**, with new `gitest` modes: `--scenearray`
  (`Scenes[2]` through a descriptor table, element `x & 1` per ray, the real
  scene and the second one of `--twoscenes`), `--sceneunbounded` (`Scenes[]`
  over the rest of the heap), both also through the records' local tables
  (`--localscenetable`, where every other hit record's table starts one
  later, so element 0 is the other scene there), `--heapdyn`
  (`ResourceDescriptorHeap[Pad + (x & 1)]`) and `--heapgpu` (the index in a
  root CBV in GPU memory). 8 modes, 56 of 56 layouts NOT DRAWN, each by name.
- **DXC was asked first whether a scene can be chosen by a branch**: it
  refuses (`local resource not guaranteed to map to unique global resource`),
  even in a library, so that shape cannot reach the shim.
- **Keyed scene slots.** An array at a dynamic element and the heap are
  KEYED: the key is the element, or the heap index, read off the handle's
  definition. A dispatch resolves the scene of every key it can use (every
  element holding a top-level structure the shim saw built; for the heap the
  one slot the cbuffer names when the CPU can read it, else every such slot),
  and a slot holds one sub-slot per group of keys naming the same scene,
  per record where the records carry their own tables.
- **The variant grows.** Each slot starts with room for one scene, which
  rewrites exactly as before; a dispatch reaching more builds a larger
  variant (at least double), each call finding its sub-slot in the shim's
  key table by a binary search and tracing it through a switch. The old
  variant stays alive for lists still holding it. Both rewriters,
  byte-identical, `shimtrace --caps`.
- **Also fixed on the way:** the scene scan did not read a non-uniform array
  index (`!dx.nonuniform` after the `getelementptr`), so such a scene was
  "unknown".
- **Measured:** the 8 modes, 56 of 56 match; `tools/run_gitest_matrix.ps1 417 of 417, plus the root signature gate`. Sensitivity: `DXR_TIER11_KEY_POISON=1` (every key to
  the first sub-slot) diverges every layout the key decides: all 7 of
  `--heapdyn` and `--heapgpu`, 5 of 7 of `--scenearray --twoconflict`
  (the other two put the same geometry on the same records in both scenes,
  so the shim's plain table serves them and no key is looked up).
- **Still refused by name:** a scene handle the scan cannot trace back to a
  register or the heap (none known to DXC's output), and a variant whose
  local root signature would pass the GTX 1070's limit.

## 0.59.0

**The shim's own layout traces several scenes** (Tier 1.1 item a, "the
variant with several scenes"). Its copy of the scene was one, so a
`GeometryIndex()` dispatch whose `TraceRay` calls traced two scenes, or whose
records carried different ones, was refused whenever it needed that layout.

- **Measured on 0.58.0 first**, with the new `gitest --twoscenes` (the raygen
  traces the scene, then a second one, the same instances in reverse order;
  with `--recurse` the closest-hits trace the second; with `--localscene
  --recurse` the hit records alternate between the two) and `--twoconflict`
  (the second scene puts other geometries on the same records, so no table
  labelled for both can serve them): every layout needing the shim's layout
  NOT DRAWN, "its TraceRay calls trace different scenes, and the variant has
  one scene copy"; with `--twoconflict` 6 of 7.
- **Scene slots.** Every place a `TraceRay` takes its scene from (a register,
  or a heap index in a cbuffer) is a slot; each call traces the copy of its
  slot's scene. Both rewriters take the slot of each call, byte-identical,
  and give slot j its own root descriptors (`@dxr11.tlas.sJ`); with one slot
  the output is exactly what it was, checked against 0.58.0's.
- **One copy per scene**, each with a part of the hit group table of its own:
  a copy's contributions start at a base (the copy shader's fifth constant),
  and the table is built one scene at a time.
- **Which scene each slot traces is resolved per dispatch**: from the global
  root signature, or per record from its local root signature, where every
  record gets its own scene's addresses (the table shader reads a selection
  per record).
- **Measured:** `--twoscenes` and `--twoconflict` all match, alone, through
  collections, grown, at 6.6, recursing, with the scene in the records, with
  GPU-written instances, stale builds, indirect dispatch, run-time arguments
  and library hit groups. `tools/run_gitest_matrix.ps1` 365 of 365, plus the root signature gate.
  Sensitivity: `DXR_TIER11_SCENE_POISON=1` (every slot on the first scene)
  diverges every layout where the two scenes differ.
- **A driver limit found on the way, and it was 0.57.0's "128 structures".**
  On the GTX 1070 a LOCAL root signature past a size removes the device
  inside `CreateRootSignature` (DRIVER_INTERNAL_ERROR); WARP took 520 root
  descriptors. Measured with the new `tier11/lrsprobe.cpp`: with at most 64
  dwords of constants, constants + 2 per root descriptor + 1 per table up to
  192 survives, 193 does not; with more constants the rest shrinks (a 100
  dword parameter leaves 14 root descriptors). The shim extends applications'
  local root signatures, so one near the limit could have been pushed past
  it: every extension is now checked and refused by name beyond a rule that
  covers every point measured. Two scenes of 64 structures each (129 root
  descriptors) removed the device before the check and are refused after it;
  a gate in the matrix holds that.
- **Still refused by name, for the shim's own layout:** a `TraceRay` whose
  scene is picked at run time from an array of several, and a dispatch whose
  scene is not resolved at all (the table path still serves both where the
  scenes agree).

## 0.58.0

**A library's own subobjects, whatever includes them** (Tier 1.1 item a, "a
rewritten library with its own subobjects AND an export list" and "a library
association to another library's subobject"). Both were refused by name.

- **Measured first, because the spec does not say** (a probe of 35 cases,
  identical on WARP and the 1070): with an export list, the runtime includes
  a library's own subobject only when the list NAMES it, under the name the
  list gives it; associations, their targets and hit group imports use names
  as exported, and nothing follows a rename; a library's association may name
  a signature declared in another library; a signature no association in its
  own library names is that library's default, reaching that library's
  exports only; the state object's associations, explicit or default, of its
  own subobjects or of a library's by name, override a directly included
  library's.
- **The rewritten library keeps its own subobjects.** A disassembly carries
  them only as comments, and 0.50.0 declared them again at state object
  scope, which cannot follow an export list or an association into another
  library. They are now written back into the library as the `!dx.subobjects`
  metadata DXC reads them from (layouts per kind from DXC's
  `DxilMDHelper::EmitSubobject`), so the runtime includes and associates them
  exactly as it did the original's. The result's subobject table is checked
  against the original's every time; a difference is a refusal.
- **Which local root signature each export has is decided by those rules**,
  for the signature the shim extends and for reading a record at a dispatch:
  export lists, associations across libraries, and the state object's
  `DXIL_SUBOBJECT_TO_EXPORTS_ASSOCIATION` (refused before for an extended
  export, and NOT READ AT ALL as a default, so such an export was judged
  against the wrong signature; not measured on 0.57.0 in that form). The
  state object's association of a library's signature
  loses the extended exports, as its own associations already did. An
  association of a subobject nothing here declares (a collection may leave
  one to its pipeline) leaves the exports it reaches unknown, and those are
  refused by name.
- **Hit groups a library declares are hit groups.** Only the state object's
  own were seen, so a library's group whose shader reads `GeometryIndex()`
  had its shaders extended apart from the group, which the runtime rejects:
  loud, not wrong.
- **Two default signatures in one library** refused the whole state object;
  a library holding only signatures has no export either reaches. Now only an
  export both would reach is unknown.
- **Measured:** `gitest` gains `--libhg` (hit groups in the library),
  `--libsplit` (signatures in a second library), `--dxilassoc` and
  `--dxildefault` (the state object associating a library's signatures by
  name); `--libassoc` now runs through collections and AddToStateObject,
  whose export lists name the subobjects. On 0.57.0 every one of these fails
  `CreateStateObject` (the refusals above); now all match, and
  `tools/run_gitest_matrix.ps1` is 334 of 334. Sensitivity:
  `DXR_TIER11_ASSOC_POISON=1` (every library signature taken as the first)
  and `=2` (a library's hit groups ignored) fail every such configuration.

## 0.57.0

**`TraceRay` arguments computed at run time are served** (Tier 1.1 item a,
"runtime TraceRay arguments"). Until now a `GeometryIndex()` pipeline whose
`RayContributionToHitGroupIndex` or multiplier was not a literal was refused
at every dispatch, and so was one with more than 15 argument pairs.

- **Measured on 0.56.0 first**, with the new `gitest --dynargs`: every
  `TraceRay` takes its multiplier from the constants and its contribution as
  a constant times the ray's column parity, and a new layout `perray` puts
  odd columns on the next record. All 8 layouts, at 6.5 and 6.6, alone,
  through collections and with `--recurse`: NOT DRAWN, "not known at pipeline
  creation".
- **Analysis** (`proxy/trace_args`). DXR uses 4 bits of each argument, so a
  call can use at most 256 pairs. Each argument is followed back through the
  shader: literals, cbuffer dwords, `select` and `phi` as either, integer
  arithmetic exactly, `and` with a small mask and `urem` by a small divisor
  as the values they can give, anything else every value. Evaluated at
  creation with the constants unknown, and at each dispatch with them read
  from what the application bound (root constants, a root CBV the CPU can
  read, and for a raygen's calls its record's local root signature). A
  pipeline whose arguments are all literals takes exactly the old path.
- **The table path** labels its records with the pairs the dispatch can use,
  so a constant-driven layout with no shared record stays on the fast path.
- **The shim's own layout** reads each call's pair at run time from a table
  of 256 entries the shim writes per dispatch, indexed by
  `16 * (R & 15) + (M & 15)`: the block in the copy's layout, the multiplier,
  and which structure of the copy to trace. Pairs that put every hit on the
  same record share a block, and a pair no hit can use gets none. More than
  15 pairs need a second structure (a multiplier has 4 bits), so a scene copy
  is now one top-level build per 15 pairs, chosen by a `switch`; splitting
  the call's block renames the `phi`s that named it, a loop's back edge
  included. Both rewriters, byte-identical, validated at 6.5 and 6.6.
- **Measured:** `gitest --dynargs` all layouts MATCH in every mode; with
  `--norefine` (no constant read, so 27 to 90 blocks on up to 6 structures)
  too. `tools/run_gitest_matrix.ps1` 298 of 298 on the final build. Two sensitivity
  checks: `DXR_TIER11_TARGS_POISON=1` (every pair onto the first block)
  diverges every layout that uses several blocks; `=2` (every structure's
  descriptor the first structure) diverges `perray` with `--perstruct 4`,
  the one that uses a second structure. The first check of the structure
  choice passed for the wrong reason: every pair used landed on structure 0,
  so the test knob `DXR_TIER11_TARGS_PERSTRUCT` (`gitest --perstruct`)
  lowers the pairs per structure.
- **Found on the way:** a variant of 128 structures (the knob at 2 pairs
  each, 256 pairs) removed the device on the 1070, and 256 crashed the
  process; 64 did not. The shim itself needs at most 18, and the knob stops
  at 4.
- **The shim's own layout is built when a dispatch first needs it** for
  run-time arguments, not with the pipeline: a pipeline whose constants keep
  it on the table path never pays for a second state object.
- **The ground truth is what fails intermittently, now shown.** The first
  full matrix had one failure (`--collections --localscene`, layout `zero`)
  whose printed counts, which are WARP's, were 20480 hits where every other
  run has 32768, with the shim's log identical to a passing run. So gitest
  now runs WARP again on any divergence. The second full matrix had 5
  failures in 5 unrelated configurations, and in all 5 WARP's two runs
  differed while the hardware matched the second exactly (0 pixels). The
  third: 298 of 298. WARP alone was stable in 630 runs, with or without the
  shim loaded and after a hardware run through it (`gitest --warponly N
  [--withhw]`); the shim never wraps a WARP device and its queue hook passes
  WARP's lists through. Why WARP drops work only in the matrix is not known.
  Such a layout now reports GROUND TRUTH UNSTABLE rather than failing, and
  the matrix names it apart. 0.56.0's lost failure was probably the same.
- **Assumed, as for the heap-indexed scene since 0.48.0:** a constant read at
  record time is what the GPU reads. An upload buffer rewritten between
  recording and execution would draw with the older value.

## 0.56.0

**`TraceRay` in a closest-hit or miss shader works in the shim's own record
layout, and a scene bound through the local root signature of a miss or hit
group record is resolved** (Tier 1.1 item a, "TraceRay in a closest-hit or
miss in the shim's layout").

- **Measured on 0.55.0 first**, with the new `gitest --recurse`: recursion
  depth 2, each closest-hit reading `GeometryIndex()` traces a second ray and
  folds its geometry and record into its answer, and the bottom half starts
  off the scene so the miss traces the real ray. The layouts on the table path
  already matched; the two needing the variant (`zero`, `zero1`) were refused,
  "a closest-hit or miss shader that calls TraceRay". With `--localscene` too
  (the scene in the hit groups' and miss's records as well), all 7 refused.
- **The variant.** Every shader that can trace gets the shim scene's root
  descriptor appended to its local root signature: a raygen, and at depth
  above 1 a miss, and a closest-hit together with its hit group; a
  closest-hit whose hit group a parent object defines is followed up to it.
  The table shader already wrote the address into any remapped record, so hit
  and miss records now grow to carry it.
- **The scene in the records.** At depth above 1 the raygen record, every miss
  record and every hit group record are read, each through its own local root
  signature (`gidx::Gather`, the association rules at every level, through
  renamed collections, hit groups taking their shaders' signature), and the
  scenes they name are the dispatch's. A register a record's signatures do
  not declare is skipped, not refused: creating the pipeline fails for a
  register a shader uses and no signature declares. Records in GPU memory are
  copied before the dispatch; with GPU-written arguments all three ranges are
  read at submit behind ONE extra wait.
- **Two defects found on the way.** The normaliser added a SECOND entry label
  to a module it had already normalised, which the variant does to a library
  the shim rewrote: "expected instruction opcode" at `bb0:`. Fixed in both
  implementations, byte-identical, with a check that fails without the fix.
  And the shim's own extended local root signatures did not carry their
  serialized form, so a hit group that reads `GeometryIndex()` AND traces
  could not be extended again.
- **WARP removes its device when a closest-hit or miss traces a scene taken
  from `ResourceDescriptorHeap`** (the raygen alone works, the debug layer is
  silent; isolated by making either shader stop tracing). So for
  `--recurse --bindless` the ground truth binds the scene globally
  (`gitest --warpglobal`), which changes nothing the shaders write, and which
  agrees with WARP's own where WARP works.
- **Measured:** `tools/run_gitest_matrix.ps1` 227 of 227; it now keeps a
  failure's output and log. ONE unexplained failure earlier, of
  `--grow --localscene --gpuinst --sm66`, output lost, not reproduced in 36
  further runs. Poisoning the variant's geometry index diverges `--recurse`'s
  variant layouts. Dispatch suite 47 of 47 and every gate; rewriter suite
  passes.
- **Still refused, by name:** the variant traces ONE scene copy, so a pipeline
  whose records name different scenes and whose records several geometries
  share is not drawn.

## 0.55.0

**The scene a `GeometryIndex()` dispatch traces is resolved through the
RAYGEN's local root signature** (Tier 1.1 item a, "a scene through a local
root signature").

- **The gap.** The shim found the scene only through the global root
  signature. One bound in the raygen's shader record was not resolved, so the
  dispatch was judged over every live scene: right with one, refused when two
  disagree, and never served by the variant, which needs the exact scene.
- **Measured on 0.54.0 first**, with the new `gitest --localscene` (a root SRV
  at t0 space2 in the raygen's record) and `--localscenetable` (a descriptor
  table there), a conflicting decoy in the global root SRV: all 7 layouts
  refused, "hit group record 2 is reached by two different geometries".
- **The fix.** When a TraceRay's register is not in the global signature, the
  raygen being dispatched is found by the identifier its record starts with,
  its local root signature by the spec's association rules (lifted out of the
  variant's rebuild into `Assoc`, followed into renamed collections), and the
  scene's address or descriptor table read from the record, as is a heap index
  in its root constants or root CBV. Where the record is read, by cost:
  - in CPU-visible memory, at record time, no wait;
  - in GPU memory, a copy of the record by address (`proxy/shim_copy.hlsl`)
    recorded before the dispatch, which waits for submit and joins the one
    wait a deferred dispatch already costs;
  - in GPU memory with GPU-written arguments, whose record address is known
    only at submit: one extra copy and wait there, logged once.
  A build of the scene recorded after the dispatch but before its submit is
  NOT DRAWN, by name.
- **Only at recursion depth 1**, where only the raygen traces. Deeper, a
  closest-hit's or miss's own local root signature could name another scene,
  so that stays judged over every live scene, by name; it belongs to the next
  gap, TraceRay in a closest-hit or miss.
- **Measured:** the local scene cases match WARP in both forms, with the
  shader table and the arguments in CPU or GPU memory, instances GPU-written
  or stale, through collections and AddToStateObject, at 6.5 and 6.6. The
  matrix, now `tools/run_gitest_matrix.ps1`, 122 of 122 (46 before). Dispatch
  suite 47 of 47 and every gate.

## 0.54.0

**A `GeometryIndex()` dispatch on a scene not read from its latest build is
deferred to submit, and the variant no longer serves such a scene blind. It
drew a deserialized bottom-level structure WRONG, silently** (Tier 1.1 item a,
the gap named in 0.53.0).

- **The gap.** Since 0.51.0 a dispatch whose scene was unread or stale went to
  the variant, which builds its table on the GPU from the saved instances and
  never learns which bottom-level structures they point at. Its layout gives
  each instance `gmax` records per trace, the most geometries of any structure
  the shim knows. A deserialized structure's count is unknown, so one holding
  more spilled into the next instance's records.
- **Measured on 0.53.1 first**, with the new `gitest --deserialize`: every A
  instance on a deserialized copy of A (4 geometries), and A's own address
  rebuilt with 2, as a streaming engine reuses memory. With CPU-visible
  instances refused by name, as intended. With GPU-written instances, **all 7
  layouts drawn wrong, 8192 to 16384 pixels each, nothing logged**.
- **The fix.** A dispatch whose scene resolves exactly and is not read from its
  latest build waits for submit, as a RayQuery dispatch has since 0.52.0, direct
  and CPU-visible indirect alike (`QueueStaleRays`); an indirect one from GPU
  memory already did, and now also records its build. At the split the build
  has run and is read exactly (`astrack::BringToBuild`), so an unknown structure
  is refused by name before the variant is considered. The variant now serves
  only records several geometries share, on a read of the latest build, where
  every instance's structure is known and `gmax` covers it. A scene built again
  after the dispatch was recorded but before it was submitted is NOT DRAWN, by
  name. An unresolved scene that is stale is not drawn either; the variant
  never served one.
- **Measured:** `--deserialize` refused by name with either instance kind;
  `--gpuinst` and `--stale` 7 of 7 through the deferral; the gitest matrix 46
  of 46; dispatch suite 47 of 47 and every gate, with a new gate for the
  deserialize case, checked to fail on 0.53.1.
- **Cost:** a `GeometryIndex()` dispatch on a GPU-built scene now waits at
  submit for its segment to run. In Unreal that is the ray tracing debug view.

## 0.53.1

**An instance with a NULL bottom-level structure is inactive, not unknown.
0.53.0 refused the scene for one, 30 dispatches in Escher.**

- **In the game (0.53.0, 3 min 12 s):** clean end marker, 162 RayQuery
  shaders lowered, every `CreateStateObject` hr=0, 11663 lowered dispatches
  drawn, and 30 REFUSED, all "unknown bottom-level structure", one instance,
  from 2 minutes in.
- **Read from Unreal's source:** `RayTracingInstanceBufferUtil.usf` writes a
  culled instance, and one with an invalid transform, with a structure address
  of 0. **Read from the spec** ("Inactive primitives and instances"): an
  instance with a NULL bottom-level pointer is legal but inactive, discarded at
  build. The shim counted it as a structure it had never seen, which 0.53.0
  turned into a refusal. Before that it was counted silently. INFERRED, not
  proven, that this was the game's instance: the log did not say which one.
- **The fix:** an instance whose structure address is 0 reaches no record and
  is skipped. A refusal for a structure of unknown geometry now NAMES it and
  why: never seen, deserialized, a copy of something unknown, built with no
  readable geometry, or its first build recorded after the top-level build
  that uses it.
- **Measured:** `raytest --nullinst` adds an instance with a null structure
  and contribution 7. 0.53.0 refuses it. WARP access-violates on one
  (`d3d10warp.dll`), as it divides by zero on an empty scene, so the oracle is
  the definition: the scene WITHOUT that instance, on WARP. 0.53.1 matches it,
  13872 hits, with CPU-visible and GPU-written instances. New suite gate; 47
  of 47 and every gate.

## 0.53.0

**Structures made by `CopyRaytracingAccelerationStructure` are followed
(Tier 1.1 item a, the gap listed as a copied top-level structure). And it was
worse than listed: a copied BOTTOM-level structure was drawn WRONG,
silently.**

- **Why it matters for Unreal.** It COMPACTs bottom-level structures
  (`D3D12RayTracing.cpp:5176`) and loads offline ones by DESERIALIZE
  (`:4339`). The shim learns a structure only from its build, so a copy was
  unknown: an instance on one counted one geometry of unknown kind and was
  left out of the table, and a copy over a known address kept the old
  answer. Escher's runs so far showed no instance on an unseen structure.
- **Measured on 0.52.3 first**, with new `raytest` modes: `--blasclone`
  (the instance on a CLONE of the bottom-level structure) **drawn with 0
  hits of 13872, nothing logged**, with CPU-visible or GPU-written instances;
  `--deserialize` (serialized, then deserialized) the same; `--tlasclone`
  (the dispatch traces a CLONE of the top-level structure) refused.
- **The fix.** CLONE and COMPACT make the same structure: a bottom-level
  copy keeps the source's geometry, a top-level copy the source's instances
  as of its latest build, a read still pending there followed at the split
  (an alias in `astrack::BringToBuild`), and the source's saved instances
  and scene copy stand for it in `shimscene`. Any other copy into an address
  leaves nothing known there.
- **Refused by name:** an instance on a bottom-level structure of unknown
  geometry, a deserialized one above all (its geometry is in a driver-opaque
  blob), in the RayQuery path and the `GeometryIndex()` table path. The
  `stats:` line counts it ("unknown bottom-level structure"). Not refused:
  the `GeometryIndex()` VARIANT, used when the read is stale, cannot see the
  instances on the CPU, so an unknown structure there is a named gap.
- **Measured:** the three copy cases match on the 1070 and deserialize is
  refused with its reason. Suite cases `blasclone`, `blasclonegpu`,
  `tlasclonegpu` and a gate for the deserialize refusal: 47 of 47 and every
  gate. gitest 46 of 46.

## 0.52.3

**FIXED: a lowered RayQuery dispatch drawn WRONG, silently, when a
bottom-level address was reused after it.** Found from the 0.52.2 Escher run.

- **In the game at 0.52.2 (2026-09-25, 5 min 18 s):** clean end marker,
  13689 lowered dispatches drawn, 0 "scene not read yet" (0.52.2's fix
  held). But **1190 refused in about 40 s** (09:32:11 to 09:32:52) as "one
  structure disagrees": two instances with different (contribution,
  geometry) pairs on hit group record 1090. Unreal assigns contributions as
  a running sum of geometry counts, so its instances should not collide.
- **The cause, reproduced offline before any change.** A top-level build's
  instances say which bottom-level structure each points at, by ADDRESS;
  the shim takes that structure's geometry count from its build. Since
  0.52.0 GPU-written instances are parsed at submit, and it took the LATEST
  build recorded at that address. An engine streaming geometry records the
  next frame ahead of the GPU and reuses addresses, so the count could come
  from a structure the dispatch never traced. `raytest --blasreuse` (new)
  rebuilds the structure at the same address with 1 geometry instead of 4,
  after the dispatch, in a list submitted after it: 0.52.2 drew it from a
  3-record table where 6 are reached, 4624 hits against 13872, **9248
  mismatches, nothing logged.** Too FEW geometries draws wrong; too many
  makes false collisions like record 1090. (That the Escher refusals were
  this is inferred, not shown: the log names only the record.)
- **The fix.** Every structure build gets a serial in recorded order; each
  bottom-level address keeps the builds it has had, pruned only past what a
  not-yet-parsed top-level build could need; a top-level build's instances
  are parsed against the bottom-level structures as of that build, which is
  what the CPU-visible path always saw. The `GeometryIndex()` variant's
  record blocks likewise never use fewer geometries than the largest known
  when the build was recorded.
- **The refusal now names who collides:** the pair on the record, the
  instance bringing the other, its structure and geometry count.
- Suite case `blasreuse`: 44 of 44 and every gate. gitest 46 of 46; the
  Phase 4 probe matches in every mode. Not covered by its own test: the
  variant's geometry floor.

## 0.52.2

**IN THE GAME at 0.52.1 (2026-09-25, 2 min 21 s, debug layer forced on):**
clean end marker, 1680 lowered dispatches drawn (all indirect), every scene
resolved, and the two debug layer errors 0.52.1 fixed are gone (only
Unreal's 24 native 16-bit shaders remain). ONE dispatch refused at submit,
and it found two gaps, both fixed here:

- **An EMPTY scene was never read, so a dispatch on it drew nothing.** The
  first frame of Escher's open world builds its top-level structure with 0
  instances, which has nothing to copy and so no read; the dispatch was
  refused. The right answer needs no read: every ray misses. Such a build is
  now known at once (`astrack::NoteEmpty`). This was so with CPU-visible
  instances too, and was the one "scene not read yet" refusal of every
  Escher run since 0.49.0. **WARP crashes tracing an empty scene** (divide
  by zero, RayQuery and TraceRay alike), so the check is the definition:
  `raytest --empty` (new) with `--prefill`, on the 1070, must give 0 hits.
  0.52.1 gave 49154, the prefill left behind; 0.52.2 gives 0.
- **A build in one list and the dispatch in another, submitted in ONE
  ExecuteCommandLists call.** The build list's read was stamped only after
  the whole call, so at the dispatch's split it could not be known to have
  run, and the dispatch was refused. Each list's reads are stamped as it is
  submitted now. `raytest --sameecl` (new) records the in-place rebuild into
  a second list submitted with the dispatch: 9248 mismatches on 0.52.1,
  direct and indirect, a match on 0.52.2. Not hit in Escher.
- Suite cases `sameecl` and `sameeclind`, and a gate for the empty scene
  with both kinds of instances: 43 of 43 and every gate. gitest 46 of 46;
  the Phase 4 probe matches in every mode.

## 0.52.1

Two D3D12 debug layer errors the shim caused, found in an Escher run
(2026-09-25, 2 min 31 s, the layer forced on; that run was still shim
0.49.0, the newer DLL not copied in). Neither changed what was drawn.

- **#1161, every lowered RayQuery dispatch that reads record data:** the
  miss table was declared at the HIT records' stride, 64 bytes, around a
  32-byte record. Invalid per the API; the 1070 ran it correctly because
  the lowered raygen only ever uses miss index 0. 1731 errors, one per
  dispatch drawn. The miss table now has its own 32-byte stride. Reproduced
  offline first with `DXR_TIER11_DEBUGLAYER=1 raytest ... --geom --contrib`,
  and gone after.
- **#901, 5 times:** the resource tracker asked every new buffer for its
  heap, reserved ones included, where D3D12 does not allow the question.
  Reserved buffers are now recorded as GPU-only without asking.
- Everything else the layer said in that run is Unreal's own: duplicate
  barrier descriptors (the shim records only single ones), overlapping
  resources at one address, zero-group dispatches, and the 24 native 16-bit
  compute shaders known since 0.36.
- Dispatch suite 41 of 41; gitest `--indirectgpu` and `--stale --sm66` match.

## 0.52.0

**FIXED: a lowered RayQuery dispatch after the scene changed was drawn from
the OLDER build's table, silently.** The gap 0.51.0 found in the
`GeometryIndex()` table, in the RayQuery path, which is what Escher draws.

- **Measured first.** `raytest --gpuinst` (new) puts every top-level build's
  instances in GPU memory, copied there on the GPU, as Unreal writes them.
  `--geom --contrib --rebuild --gpuinst` rebuilds the scene in place with a
  new layout: 0.51.0 drew the second dispatch from the first build's table,
  **9248 hit/miss and 4624 value mismatches, no refusal logged.** The same
  case with upload-heap instances matches. `--multi --contrib --rebuild
  --gpuinst` also drew from the older table (1 record where 2 are reached)
  and matched only because that shader never reads the contribution.
- **Why.** GPU-written instances were copied out every 8 builds of a
  structure and parsed a submission late, so at a dispatch what the shim knew
  was usually an older build's scene. For a scene that never changes the two
  agree, which is why nothing showed.
- **The fix.** Every such build's instances are read now, by the 0.51.0 save
  pass plus a copy into a readback buffer, and each read carries its build.
  A dispatch remembers which build of its scene it traces. A direct one
  whose scene is not read from that build is deferred to submit like an
  indirect one; at the split the build has run, and its instances are read
  there and then (`astrack::BringToBuild`). An older read never overwrites a
  newer one. This also ends the refusal of the FIRST dispatch on a
  GPU-written scene ("scene not read yet", 1 in the 0.49.0 Escher run): it
  is drawn now.
- **Measured:** the stale case and the first dispatch match, and so do, with
  GPU-written instances, the indirect and upload-indirect forms, the moved
  scene, decoy, bindless, mixed geometry and churn (12 layouts in one list,
  each deferred dispatch needing its own build). New dispatch suite cases
  `stalegpu`, `churngpu`, `indirectgpuinst`: all 41 cases pass, the gates
  behave. The gitest matrix 46 of 46; the Phase 4 probe matches with
  `-gpuinst`, `-gpuinst -debug`, `-openlist`, `-gfxsplit`, `-batchsplit`.
- **Cost.** Per top-level build with GPU-written instances: the save pass, a
  copy of 64 bytes per instance to a new readback buffer. A DIRECT lowered
  dispatch recorded after such a build, before its read arrives, costs a
  split and one CPU wait at submit (shared by consecutive dispatches), where
  it used to draw from the older read. Escher's lowered dispatches were all
  indirect, which already wait.
- **Refused by name:** a dispatch whose scene is not resolved while a live
  scene is not read from its latest build (0 unresolved in Escher).
- **Left unused:** `groupcount::RecordRawCopy` and `instance_copy.hlsl`, the
  old every-8-builds copy.
- A log line claimed an instance buffer outside the tracked resources made
  "the table assume zero". Untrue since 0.39.2 (the copy is by address);
  reworded.

## 0.51.0

**FIXED: a `GeometryIndex()` table built from an OLDER build of the scene was
drawn WRONG, silently.** Found while building the next item a gap, "the first
dispatch before a GPU-built scene's copy exists", which turned out larger than
listed.

- **The stale read.** GPU-written instances (Unreal's kind) are read back
  only every 8 builds of a structure, and always a submission late. The
  table copy wrote each record's geometry index from that read with no check
  that it came from the structure's LATEST build. `gitest.exe --stale` builds
  the scene with every instance's structure swapped, submits, then builds it
  again in place with the real ones: on 0.50.0, **5 of 7 layouts drawn wrong
  with nothing logged** (mult, slots, shared, anyhit, mixrs), and zero1 not
  drawn.
- **The missing copy.** The variant (the shim's own record layout) traces a
  copy of the scene, made only at a top-level build while switched on, or
  from a CPU snapshot. A pipeline created after a scene whose instances the
  GPU wrote got no copy: refused until the next build, and for a scene built
  once, never drawn. `gitest.exe --gpuinst` on 0.50.0: zero1 not drawn.
- **The fix.** The tracker now records which build each read came from
  (`astrack`, `*stale` from `GeometryLabels`). A scene not read yet, or read
  from an older build, goes to the variant, which needs no CPU read: its
  table is filled on the GPU from the copy's own contributions. And every
  top-level build with GPU-written instances gets them SAVED, copied verbatim
  into a buffer of the shim's by one small pass (`shim_scene.hlsl`'s new
  `verbatim` mode), so a dispatch can build the copy of exactly that build
  in its own list (`shimscene::Ensure`). That also serves a pipeline tracing
  with more argument pairs than the copy was built for, refused until now.
- **A copy built at a dispatch belongs to that list.** The one built from a
  CPU snapshot used to be registered for every list, so another list
  submitted first could trace it before it existed. Copies are kept per
  list now and dropped at its Reset.
- **Measured:** `--gpuinst` and `--stale`, 7 of 7 at 6.5 and 6.6, and each
  layout alone in its own process (28 of 28), where the log shows the copy
  built from the saved instances. The gitest matrix, 46 configurations,
  all match; the dispatch suite passes; the Phase 4 probe matches with
  `-gpuinst`, `-gpuinst -debug` and `-openlist`.
- **Cost:** one pass copying 64 bytes per instance after each top-level build
  whose instances are in GPU memory, for every application, whether or not a
  `GeometryIndex()` pipeline exists. Cheaper than being late: gating it on
  such a pipeline existing would leave a scene built before the pipeline
  undrawable.
- **The same stale read feeds the RayQuery path's table** (record kinds and
  the geometry index and contribution pairs, `rq_pipeline.cpp`), with no
  check either. Read from the code, not yet measured; not changed here.

## 0.50.0

**FIXED: an indirect DispatchRays of a `GeometryIndex()` pipeline was drawn
WRONG, silently.** The brief listed indirect DispatchRays as "not built,
refused by name". It was not refused. Both indirect paths bypassed the
shim's `DispatchRays`: with CPU-visible arguments the dispatch was forwarded
straight to the real list, and with GPU-written ones the split issued a plain
`DispatchRays` at submit. Either way the hit shaders ran against the
APPLICATION's table, without the geometry index the shim writes into its
copy, and nothing was logged.

- The `GeometryIndex()` dispatch is now one function taking the list, the
  bindings, the resolved scene and how to restore them, used by
  `DispatchRays`, by the CPU-visible indirect path (which now calls the
  shim's own `DispatchRays` for every pipeline) and by the split at submit,
  whose scene is resolved when the dispatch is recorded.
- **Measured:** `gitest.exe --indirect` (arguments in upload memory) and
  `--indirectgpu` (in GPU memory, so the split): 7 of 7 layouts bit-exact in
  all three construction modes at 6.5 and 6.6, and with the bindless scene.
  The whole matrix, 33 configurations, all match. With the old paths put
  back, both modes diverge in 7 of 7 layouts. Dispatch suite all pass; the
  Phase 4 probe through the proxy still matches WARP on indirect
  DispatchRays with both argument shapes.
- The lesson, same as ever: **a gap listed as refused has to be shown
  refused.** This one was never checked, and it drew wrong.

**Also: subobjects a library declares itself** (HLSL `LocalRootSignature`,
`SubobjectToExportsAssociation`, hit groups, configs), the last "associations
from inside a library" gap, checked the same way first: with them,
`CreateStateObject` FAILED on the 1070 (loud, not wrong; the debug layer:
`ClosestHitOther` "not fully bound"). Two causes:

- **A disassembly carries a library's subobjects only as comments**, so every
  library the shim rewrites lost all of them. Now each is declared again at
  state object scope (`CarryLibrarySubobjects`), read from the RDAT subobject
  table (part 6; layouts of every kind read off a DXC 1.10 compile), a root
  signature's bare RTS0 part decoded and serialized again by D3D12. Its
  associations follow the spec's "Subobject association behavior", read from
  the spec itself: anything the state object associates, explicit or
  default, overrides a directly included library's association, so none is
  carried there; a default declared in a library reaches that library's
  exports only, so it is spelled out as them; an associable subobject is
  declared only when an association needs it, since an unassociated one at
  state object scope would become a default that reaches everything.
- **The extended local root signature of a hit group whose signature comes
  from a library** is now built from that signature, in the spec's order:
  the state object's explicit association, its default, the library's
  explicit association, the library's default.
- **Measured:** `gitest.exe --libassoc` (both local root signatures, their
  associations and all the rest declared in HLSL): 7 of 7 bit-exact at 6.5
  and 6.6, also with the indirect split. The matrix, 34 configurations, all
  match.
- **Refused by name:** a rewritten library with its own subobjects included
  through an EXPORT LIST (the spec does not say which subobjects an export
  list includes; this is `gitest --libassoc --collections`), and a library
  association to a subobject declared in another library.
- **Known noise, predates this:** building the variant asks D3D12 for the
  identifier of every export, hit shaders included, and the debug layer
  warns for each ("not a shader type that supports producing shader
  identifiers"). Harmless; the answer is skipped.

## 0.49.0

**The lowered RayQuery path judges a dispatch against the ONE scene it
traces.** Until now `rq_pipeline` built its table, its record constants and
its refusal from every live top-level structure together, so two live scenes
that disagree about a record refused the dispatch: the 0.40.0 Escher runs'
"two live structures disagree", which drew nothing for that pass. It now uses
the resolution 0.47.0 and 0.48.0 built for `GeometryIndex()`.

- **At creation** the lowered library's scenes are read off its text
  (`gidx::ScanScenes`, the same scan, now shared: the scene fields moved into
  `gidx::Scenes`). Checked on the 64 lowered Unreal libraries from the Escher
  dumps: every one traces `ResourceDescriptorHeap[i]` with `i` read from the
  cbuffer at b0 space0, the shape the scan recognises.
- **At `Dispatch`** the scene is resolved through the bound compute root
  signature, and `TableWouldBeWrong`, `RecordKinds` and `RecordConstantsTable`
  take that scene alone (`only`). An indirect dispatch is resolved when
  recorded and judged at submit. Not resolved: every live scene, as before.
- **A resolved scene whose instances are not read yet is REFUSED**, as the
  `GeometryIndex()` path already does, rather than drawn from other scenes'
  data. Transient: GPU-written instance descriptions arrive a submission late.
- **Counted**, in the `stats:` line: scene resolved, not resolved, and
  refused because the scene is not read yet. The next Escher run says whether
  Unreal's b0 really is a CPU-readable root CBV, which is INFERRED from its
  source (`LooseParameterCBVIndex = 0`), not measured in the game.
- **Measured:** two new dispatch cases, `decoy` (a second live structure with
  a conflicting layout, scene through the root SRV) and `bindlessrq` (the
  scene from the heap, index in the root CBV, the decoy in the neighbouring
  slots and at t0): both bit-exact against WARP. With resolution switched off
  both are refused, 13872 hits missing; with the heap slot read one off,
  `bindlessrq` diverges by 4624. Dispatch suite all pass, 38 cases.
  `raytest` takes `--decoy` and `--bindless`.

## 0.48.0

Tier 1.1 item a, part 3 of the remaining list: **a scene reached through the
descriptor heap, Unreal's bindless form.** Read off the Escher dumps first:
all 64 of Unreal's scene handles are `ResourceDescriptorHeap[i]`, with `i` a
dword of the cbuffer at b0 space0 at a constant row (seven different
offsets), and Unreal binds b0 as a root CBV in upload memory
(`D3D12RayTracing.cpp`, `LooseParameterCBVIndex = 0`).

- **The scan** follows a TraceRay's handle through `createHandleFromHeap` to
  `extractvalue` of `cbufferLoadLegacy` at a constant row, and back to the
  cbuffer's resource record: (space, register, byte offset). Shape read off
  DXC at lib_6_6.
- **At the dispatch** the index is read from the bound root constants, or
  from the root CBV's memory when the CPU can read it (upload or readback
  heap, at record time, as the shim already reads upload-heap instance
  descriptions), and the heap slot is looked up in the bound shader-visible
  heap (`scenebind::LookupSlot`).
- **The root SRV rule is gone.** Since 0.44.0 a bound root SRV that was a
  known scene counted as THE scene whenever resolution failed. That is wrong
  when the shader traces another scene, a heap-indexed one say, and the
  application binds a different structure as a root SRV beside it. An
  unresolved scene is now judged over every live scene, which can refuse but
  never draws wrong.
- **Measured:** `gitest.exe --bindless` (index in a root CBV in upload
  memory, Unreal's way) and `--bindlessrc` (index in root constants), with
  the conflicting decoy scene in the neighbouring heap slots AND bound as a
  root SRV: 7 of 7 layouts bit-exact in all three construction modes, and the
  root SRV, table and 6.5 runs unchanged: 126 of 126. Reading the slot one
  off draws the decoy and diverges in all 7, both modes. Six cold-cache
  trials clean. Dispatch suite all pass.
- **Open, not explained:** one `--bindlessrc` run reported FAILED, the first
  run of that mode after the build, with its output cut off, so which layout
  and why are not known. 56 runs since, 6 of them with NVIDIA's shader cache
  cleared first, are all clean.
- **Still not resolved, and then judged over every live scene:** the index in
  a cbuffer in GPU-only memory, in a descriptor table CBV or a local root
  signature, or computed by arithmetic rather than read.
- **Not yet used by the RayQuery path:** the 64 dumped Unreal compute shaders
  lower through `rq_pipeline`, which still judges their layout over every live
  scene (the 0.40.0 "two live structures disagree" refusals).

## 0.47.0

Tier 1.1 item a, part 2 of the remaining list: **a scene bound through a
DESCRIPTOR TABLE, with several scenes live.** Until now a dispatch knew its
scene only from a root SRV; otherwise it judged the layout over every live
scene, which refused layouts that were fine (NOT DRAWN) and never found the
scene copy the shim's own layout needs. Now the shim resolves exactly which
scene each dispatch traces:

- **Which register each TraceRay traces** (`SceneRegs` in
  `proxy/geom_index_so.cpp`): its handle followed back through
  `annotateHandle` and `createHandleForLib` to the load of a resource global,
  through a getelementptr for an array element (constant or dynamic), and
  that global's `!dx.resources` record. Shapes read off DXC at lib_6_5 and
  lib_6_6.
- **Which descriptors hold a scene** (`proxy/scene_bind`): every SRV of
  RAYTRACING_ACCELERATION_STRUCTURE written through the wrapped device is
  recorded, any other view written over it forgets it, CopyDescriptors and
  CopyDescriptorsSimple carry it along, a new heap forgets its slots.
- **At the dispatch** (`gidx::ResolveScenes`): the register through the bound
  global root signature, a root SRV or a descriptor table range (explicit
  offsets and APPEND), to the descriptor, to the structure. When every
  register resolves, only those scenes count, and the variant takes that
  scene's copy.
- **Found on the 1070, not on WARP: CPU descriptor handles are not
  addresses.** NVIDIA's are small encoded numbers, interleaved between heaps
  (one heap's slots 0x1, 0x21, 0x41, another's 0x2, 0x22), so a byte range of
  one heap contains another heap's descriptors. The first version erased by
  range and lost them. Everything now works on exact handles, start plus slot
  times the increment.
- **Measured:** `gitest.exe --table` binds the scene through a table whose t0
  is its third descriptor, with a second scene live whose layout conflicts,
  its descriptor on both sides of the real one, and the real descriptor
  copied from a staging heap over a decoy. All 7 layouts bit-exact against
  WARP in all three construction modes at 6.5 and 6.6, 42 of 42, and the root
  SRV runs still 42 of 42. Resolving one slot off draws the decoy scene's
  geometry indices and diverges in all 7. Dispatch suite all pass.
- **Costs:** a hash lookup per CBV, SRV or UAV descriptor written, and per
  descriptor copied, only once any scene descriptor has been seen.
- **Still not resolved, and then the old rule applies (bound root SRVs, else
  every live scene; refuses, never draws wrong):** a scene reached through a
  descriptor HEAP index (SM 6.6 bindless, which Unreal's bindless ray tracing
  uses), through a local root signature, or through an unbounded array.
  Descriptors written through a device the shim did not hand out are not
  followed. And the shim's own layout still refuses a pipeline whose TraceRay
  calls trace different scenes, since it has one scene copy.

## 0.46.0

Tier 1.1 item a, third part: **`GeometryIndex()` when one hit group record is
reached by SEVERAL geometries**, a TraceRay multiplier of 0 for instance.
No record can say which geometry was hit, so the shim gives the dispatch a
record layout of its own, where every (instance, geometry, TraceRay argument
pair) has a record: `q + k * geometry + instance * block`. The hardware
computes that only from the TraceRay arguments and the instances'
contributions, so:

- **A variant pipeline.** Every TraceRay in it traces the shim's copy of the
  scene with (q, k), q the index of the call's original (R, M) pair and k the
  number of pairs (`phase5/rewriter/shimtrace.py`, C++ port in
  `proxy/rewriter/geom_index.cpp`, byte-identical; shapes read off DXC in
  `phase5/cases/reference/lib_shimtlas_ref.hlsl`). The copy is bound through a
  root descriptor at `t0, space 0x7FFF0000` appended to each raygen's local
  root signature. The association logic is now one helper (`Rebuild`), used
  for the geometry index constant and for this descriptor alike. Collections
  are handled: a collection that traces is kept, and a pipeline's variant
  links a variant of it; the rest are linked as they are. Built at pipeline
  creation when a multiplier is 0, otherwise at the first dispatch that needs
  it.
- **The shim's copy of the scene** (`proxy/shim_scene`). Once a variant
  exists, every application top-level build is followed, in the same list,
  by a small pass (`proxy/shim_scene.hlsl`) that copies the instance
  descriptions from the application's buffer with each contribution replaced
  by `instance * block`, and a build of the shim's own structure from them:
  so the copy is always exactly the scene just built. For a pipeline created
  after its scene was built, the copy is made from a snapshot of that build's
  instance descriptions when they were CPU-visible
  (`astrack::InstanceSnapshot`, dropped at every rebuild).
- **The variant's tables** (`proxy/shim_table.hlsl`): the hit group table in
  the shim's layout, each record filled from the application's record for
  that hit (`R[q] + M[q] * g + contribution`) with its geometry index
  written in; raygen, miss and callable tables copied with every identifier
  the variant changed swapped, and the scene copy's address written into the
  raygen record. The dispatch binds the variant, dispatches, and binds the
  application's pipeline again.
- **Measured:** `gitest.exe`, all 7 layouts bit-exact against WARP as one
  state object, as collections, and as collections grown by AddToStateObject,
  at lib_6_5 and lib_6_6: 42 of 42. With `DXR_TIER11_GI_POISON=1` the two
  shared-record layouts diverge in all three modes. Dispatch suite 36 of 36;
  rewriter checks pass with the new byte-identity check.
- **Costs, stated:** once a variant exists, one extra top-level build and one
  small pass per application top-level build, a second compiled pipeline, and
  per dispatch four small table passes. Unreal's layout never needs it.
- **Still not built, refused by name:** a scene bound through a descriptor
  table (item 2), and in the shim's layout also a closest-hit or miss that
  calls TraceRay (recursion above 1), more than 15 TraceRay argument pairs,
  and TraceRay arguments computed at run time. A variant first needed at a
  dispatch whose scene was built on the GPU before the variant existed is NOT
  DRAWN until that scene's next build, which engines do every frame.

## 0.45.0

Tier 1.1 item a, second part: **`GeometryIndex()` through COLLECTIONS, the way
Unreal builds its ray tracing pipelines.** Read from
`D3D12RayTracing.cpp`: every shader is compiled into its own
`D3D12_STATE_OBJECT_TYPE_COLLECTION`, exports RENAMED, one local root
signature associated to each shader export by name (never to the hit group),
and the pipeline is only `EXISTING_COLLECTION` subobjects, often grown by
`AddToStateObject`, with the shader identifiers taken from the collections.

- A collection whose library reads `GeometryIndex()` is transformed like a
  pipeline, and the extended hit groups are remembered on it. A pipeline
  linking it merges them under the names its `EXISTING_COLLECTION` gives them
  (a subset, renamed).
- A collection holding a shader that can call TraceRay records its TraceRay
  arguments for the pipelines that will link it. Which shaders can is read
  from the container's `RDAT` function table (layout checked on a DXC 1.10
  library: kind in word 4, 7 raygen, 10 closest-hit, 11 miss), so only a
  raygen, or with a recursion depth above 1 a closest-hit or miss, is ever
  disassembled. Unreal's depth is 1: only its raygen collections pay.
- The AddToStateObject emulation's rebuild goes through the same path, so a
  pipeline grown by collections is served.
- **Measured:** `gitest.exe --collections` (raygen and hit collections,
  renamed exports, per-shader associations) and `--grow` (the hit collection
  linked by AddToStateObject) each give the same 5 of 7 layouts bit-exact
  against WARP as one state object does, at lib_6_5 and lib_6_6; the poison
  check diverges in both. Dispatch suite 36 of 36.
- **Still not built, refused by name:** records several geometries reach, a
  top-level structure bound through a descriptor table while several are
  live, TraceRay arguments computed at run time, indirect DispatchRays of such
  a pipeline, the first dispatch before instance data is read, associations
  from inside a library. Escher's debug view has not been run.

## 0.44.0

Tier 1.1 completion, item a, first part: **`GeometryIndex()` in an
application's OWN DXR 1.0 hit shaders.** Tier 1.1: the GTX 1070's driver
rejected the whole `CreateStateObject`. In Unreal it is one shader, the ray
tracing debug view's closest-hit (`RayTracingDebugMainCHS`), and a failed
pipeline there is fatal once used, so opening that view was inferred to crash.

- **Found on the way:** `GeometryIndex()` sets SFI0 bit 20, the SAME bit as
  RayQuery, so the shim logged such a library as "RayQuery". The message now
  names both.
- **How:** a DXR 1.0 hit shader can only tell geometries apart by WHICH RECORD
  it runs from. So each `GeometryIndex()` read becomes one 32-bit constant at
  `b0, space 0x7FFF0000` (`phase5/rewriter/geomidx.py`, C++ port
  `proxy/rewriter/geom_index.cpp`, byte-identical, shapes read off DXC in
  `phase5/cases/reference/lib_shimgeom_ref.hlsl`). At `CreateStateObject` the
  shim appends that constant to the local root signature of every hit group
  whose shaders read it, re-associated to exactly those exports, so the
  application's own local arguments keep their offsets (`proxy/geom_index_so`).
  At `DispatchRays` a small compute pass (`proxy/geom_table.hlsl`) copies the
  application's hit group table into the shim's own buffer and writes each
  record's geometry index into it, worked out from the instances and the
  TraceRay arguments read from the libraries. The application's table is
  never written. Root signature blobs are now kept on every root signature
  object, so a local one can be extended.
- **When the dispatch binds its top-level structure as a root SRV, only that
  structure counts**; otherwise every live one does, which can only find more
  collisions.
- **Measured:** `tier11\gitest.exe` (`build_tier11.bat`) is a small DXR 1.0
  application with seven shader table layouts, run on WARP and through the
  shim on the 1070. Five match WARP bit for bit at lib_6_5 and lib_6_6:
  one record per geometry (Unreal's layout), two interleaved ray types, two
  instances sharing a structure, an any-hit that reads it and changes which
  surface is hit, and two local root signature layouts in one table. The
  application's own record data arrives intact in all. With
  `DXR_TIER11_GI_POISON=1` all five DIVERGE. Dispatch suite 36 of 36,
  rewriter checks 45 of 45 plus the new byte-identity check.
- **Not built yet, each logged as NOT DRAWN or REFUSED with the reason, never
  drawn wrong:** a layout where one record is reached by several geometries
  (the two remaining test layouts, a TraceRay multiplier of 0), hit groups in
  an `EXISTING_COLLECTION` (how Unreal builds pipelines, so Escher's debug
  view still does not work), a top-level structure bound through a descriptor
  table while several are live, TraceRay arguments computed at run time, an
  indirect DispatchRays of such a pipeline, the first dispatch before the
  scene's instance data has been read, and local root signatures associated
  from inside a library.

## 0.43.0

- **Several RayQuery objects in one entry point lower.** 33 of Escher's
  shaders got do-nothing pipelines for "2 concurrent RayQuery objects":
  `LumenScreenProbeGatherHardwareRayTracingCS` (16),
  `LumenRadiosityHardwareRayTracingCS` (8),
  `LumenSceneDirectLightingHardwareRayTracingCS` (8) and
  `NiagaraCollisionRayTraceCS` (1). The check counted allocations. Profiled
  from the dump: every one is two queries one after the other, each with its
  own Proceed loop and one triangle commit.
- **How:** each query becomes its own `TraceRay`, with its own payload and
  raygen names (`%rq.q1.pl`, `%rq.q1.flags`; the first query keeps `%rq.`, so
  one-query output is byte-identical to before). ONE generated any-hit holds
  every loop body and branches on a query id the raygen stores in payload
  field 11 before each trace; carried values move to field 12 on. The shader
  table does not change: one hit group serves every trace. Record data, the
  closest-hit's matrix fetch and the declarations are the union over queries,
  and the shim builds the any-hit whenever ANY query needs one.
- **Refused by name:** a query traced inside another's Proceed loop (that loop
  becomes an any-hit, which cannot call `TraceRay`), and a multi-query shader
  in which a query commits procedural hits (an intersection shader has no
  payload to read the query id from). The multi-query checks run before the
  per-query ones, so a nested query is refused for being nested.
- Measured: every shader in the 0.40.3 and 0.41.1 dumps now lowers, 246 of
  246, Python and C++ byte-identical, all validate and sign. The 33 build 99 of
  99 cold on the 1070 with the NVAPI slot registered. Case `twoq`
  (`rayquery_twoq_sm66.hlsl`): the two loop bodies commit opposite triangle
  halves and the second carries a prefilled UAV value; bit-exact against WARP
  on two seeds, and on WARP itself swapping the bodies changes 11536 rays, so
  a wrong dispatch cannot pass. Dispatch suite 36 of 36 plus gates, rewriter
  checks 45 of 45.
- Not hit yet, recorded: the CFG model does not follow `switch` edges, and 55
  of the 125 dumped shaders contain one.

## 0.42.0

- **The 24 MegaLights light-sampling shaders lower.** In the 0.41.1 run they
  got do-nothing pipelines, "Proceed loop body reads values defined outside
  it": `HardwareRayTraceLightSamplesCS` (16) and
  `VolumeHardwareRayTraceLightSamplesCS` (8). Each reads its light sample
  before the trace, `RWLightSamples[SampleCoord]` and
  `RWLightSampleRays[SampleCoord]` (UAVs) plus a structured and a typed buffer
  (SRVs), and uses what it read in the shadow test inside the loop.
- **A value read from a READ-ONLY resource is read again** in the hit shader:
  `textureLoad`, `bufferLoad` and `rawBufferLoad` on an SRV join the values the
  hit shader may rebuild. Exact, since a dispatch cannot write what it reads as
  an SRV, and an out-of-range load returns zero rather than trapping.
- **Any other value the hit shader cannot rebuild travels in the PAYLOAD.** The
  raygen stores it just before `TraceRay`, the any-hit loads it at entry under
  its original name, so the loop body is transplanted unchanged. Fields go
  after the fixed ones, so nothing else moves: the payload is 92 bytes plus 4
  per value, and the shim sets `MaxPayloadSizeInBytes` per pipeline. MegaLights
  needs one. Up to 16 `i32`, `float` or `i1` values; refused by name: more
  than that, a value computed after `TraceRayInline`, and a loop body that
  becomes an intersection shader, which has no payload.
- **A UAV is not re-read, and the first version did.** It re-read a UAV when
  nothing in the shader wrote before the trace. The old `refuse_uav_in_loop`
  test failed on it, rightly: that shader reads another thread's slot, so two
  re-reads during one ray can differ, which the original, reading once, never
  does. The test is flipped to check the value comes from the payload.
- Measured: Python and C++ byte-identical on all 246 shaders of the 0.40.3 and
  0.41.1 dumps, the loop-isolation refusal gone from both; the 24 validate and
  build 72 of 72 cold on the 1070 with the NVAPI slot registered. Case
  `preload` (`rayquery_preload_sm66.hlsl`, `raytest --prefill N`) reads its own
  prefilled output slot and a read-only buffer before the loop: bit-exact
  against WARP with two seeds, and seed 1 against seed 2 diverges on 14450
  rays, a gate in the suite. Dispatch suite 35 of 35 plus gates, rewriter
  checks 39 of 39.
- `sotest` reads `payload=N` from the shape line the shim now writes.
- Scope, set by the user: nothing is given up; see the brief.

## 0.41.1

- **0.41.0 crashed Escher 3 runs of 3, and the fix is to what 0.41.0 got
  wrong.** Each run lost the device, `DXGI_ERROR_DRIVER_INTERNAL_ERROR`,
  inside the shim's `CreateStateObject`, on exactly the libraries that carried
  the newly lowered "append". It was never an append. It is NVIDIA's HLSL
  extension encoding (`nvHLSLExtnsInternal.h`): a counter increment on a
  `RWStructuredBuffer<NvShaderExtnStruct>` at u0 space1001, the opcode stored
  at offset 0, `rq.RayFlags()` at offset 76 to name the query, and a second
  increment whose result is the answer. Op 94 is
  `NV_EXTN_OP_RT_GET_CANDIDATE_CLUSTER_ID`, in the Proceed loop; op 95, the
  committed form, sits after it. The "constant 94" and "RayFlags at offset 76"
  that 0.41.0 and the brief read as a debug record were the opcode and the
  query handle.
- **Why only in the game.** Unreal calls
  `NvAPI_D3D12_SetNvShaderExtnSlotSpaceLocalThread(u0, space1001)` around
  every compute pipeline it creates with a vendor extension
  (`WindowsD3D12PipelineState.cpp`), and the shim's `CreateStateObject` runs
  inside that call, on that thread. The driver then compiles a RayQuery
  intrinsic into a hit shader with no RayQuery, and dies. Every offline replay
  lacked the registration. `sotest` now has it, `SOTEST_NVEXT="0,1001"`:
  the two Escher libraries fail 10 of 10 with the game's exact error, and
  build 24 of 24 cold without it; a library with no extension buffer builds 5
  of 5 with it.
- **The fix, in both rewriters, byte-identical:** a pre-pass on the normalised
  text, `phase5/rewriter/nvapi.py` and `proxy/rewriter/nvapi_fold.cpp`, finds
  the extension buffer by its type, replaces each op 94 and 95 call with
  0xFFFFFFFF and removes its stores and counters, and refuses any other use of
  that buffer. 0xFFFFFFFF is "not a cluster", the value Unreal itself uses
  when cluster operations are off; measured on the 1070,
  `NvAPI_D3D12_GetRaytracingCaps(CLUSTER_OPERATIONS)` is 0x0, `CAP_NONE`, so
  no geometry can be a cluster. A module without the buffer passes through
  unchanged.
- Measured: the 125 shaders dumped from the 0.40.3 run, Python and C++
  identical on every one; 40 carry the extension buffer and 18 of those now
  lower (the rest hit the concurrent-query and loop-isolation refusals); every
  lowered output validates and none keeps a counter update. On the 1070, cold
  cache, slot registered: those 18 build 90 of 90; the same 18 lowered the
  0.41.0 way fail 5 of 5, and the Escher library 3 of 3, in the same harness.
- `phase5/cases/rayquery_nvapi_sm66.hlsl` writes both calls the NVAPI way.
  Three new checks in `test_reject.py`: the calls fold and nothing is left, an
  op other than 94 or 95 is refused, and a call without its result is refused,
  each also checked in the C++; with the fold off, all three fail. The
  rewriter suite gains a driver check: the folded library builds with the slot
  registered, and the same case lowered without the fold
  (`phase5/rewriter/nofold.py`) must kill the driver, which it does.
- **Probably also the 0.36 crash that never reproduced offline.** That was
  `RayTracingDebugMainCS`, 13132 bytes, which is one of the two Escher
  libraries here, and it carries the same calls. Not re-run: that dump is
  gone.
- Unchanged: a genuine append still lowers, and
  `NO_DUPLICATE_ANYHIT_INVOCATION` is still set on every bottom-level
  geometry. No Escher shader lowered so far appends for real.

## 0.41.0

- **A Proceed loop that APPENDS is lowered, not refused.** 47 of Escher's
  refusals, MegaLights light sampling and the Lumen translucency, direct
  lighting and debug passes, were one construct from Unreal's shared
  TraceRayInline wrapper: under a runtime flag, a counter increment and
  stores at the index it returned, a debug record per candidate. The rule,
  in both rewriters: a loop body may keep `bufferUpdateCounter` and
  `bufferStore`/`rawBufferStore` whose index is a counter result from the same
  body. Anything else that writes is still refused, and so is an append next
  to `Abort()` (the lowering lets traversal continue after it) or in a body
  that becomes an intersection shader (which the spec lets run more than once
  per primitive whatever the flags say).
- **Why it is the same append:** its result does not depend on the order of
  candidates, which is undefined for RayQuery and any-hit alike, only on how
  many there are. The spec lets an any-hit run more than once per
  intersection unless the geometry carries
  `D3D12_RAYTRACING_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION`, and lists
  no such exception for `Proceed()`; so the proxy sets that flag on every
  bottom-level geometry, in `BuildRaytracingAccelerationStructure` and in
  `GetRaytracingAccelerationStructurePrebuildInfo` alike, so the sizes the
  application allocated are the build's. Legal for the application's own
  any-hit shaders, possibly slower. Read from the spec, Raytracing.md, the
  geometry flags and "observable duplication"; that `Proceed()` yields each
  candidate once is the reading of that list, not a sentence.
- **A parser bug it uncovered, the next refusal behind this one:** a call with
  a metadata attachment, `, !dx.precise !20`, did not match the call pattern
  in either model, so a RayQuery accessor carrying one was never rewritten and
  kept naming the deleted query handle: "use of undefined value" from the
  assembler, 17 of the 18 dumped shaders. Probably the one assembler failure
  the brief listed as unexplained. A test in `test_reject.py` adds the
  attachment to `CommittedRayT` and fails against either old parser.
- Measured: all 18 side-effect refusals dumped from the 0.40.3 run now lower,
  validate and sign, byte-identical between the Python and the C++. On the
  1070, each built with a root signature borrowed from the same dump plus the
  bindings the debug layer named missing (the debug append buffer at u0,
  space1001): 54 of 54 cold compiles clean, where the vendored crash library
  crashed 7 of 8 under the same procedure.
- `raytest --append` binds a counter-backed UAV at u1 and writes the appended
  records, sorted, to `<out>.append`. Case `append`
  (`rayquery_append_sm66.hlsl`, `--multi`): 18496 records, sorted sets
  identical to WARP's, image bit-exact; a variant storing each record plus one
  differs, so the comparison can fail. Dispatch suite 34 of 34 plus 5 gates;
  rewriter suite 28 of 28 checks, each new verdict also checked in the C++.
  The Tier 1.1 probe through the proxy still matches WARP with the flag on.
- `sotest`: `DXR_TIER11_DEBUGLAYER=1` prints what the debug layer says about
  `CreateStateObject`, and `SOTEST_ADD_RANGES="u0:1001,b4:0"` appends a table
  of those ranges to a borrowed root signature. Test only.
- NOT verified: that the flag changes anything observable on this driver.
  With one candidate per ray no duplicate any-hit was ever seen, flag or not.


- **Spare shader tables are reused in the open world too.** 0.40.2 in Escher
  freed the leak (7105 tables built, 5859 freed), but reuse stopped at 1169
  once the open world loaded: the idle-spare trim kept the OLDEST four, which
  were the menu's smaller tables and never fit, and freed the newer ones that
  did. It now keeps the newest idle spares of the size just built and frees
  the rest. `raytest --churnflush` jumps to a bigger table halfway through to
  show it: at 40 layouts, 0.40.2 put 13 of 41 tables into a spare and freed
  17, 0.40.3 puts 24 and frees 9.
- **A structure the scene moved away from stops counting.** Unreal moves its
  top-level structure to a new buffer when it outgrows the old one; the old
  one stayed live for 64 builds, the two disagreed about records, and every
  lowered dispatch was refused meanwhile (59 and 178 in the last two Escher
  runs). Now a structure is SUPERSEDED once another one, first built after its
  last build and with read instance data, has been built 4 times without it.
  Two structures an engine keeps alive together are both rebuilt and neither
  supersedes the other. The cost: a structure built once and traced forever
  stops counting after 4 builds of a newer one, not 64.
- `raytest --move`, with `--geom --contrib`: dispatch, then build the scene
  at a new address with the contribution one higher, 4 times, and dispatch
  again. Case `move`: 0.40.2 refuses and diverges by 9248 hit/miss
  mismatches, 0.40.3 matches. Dispatch suite 33 of 33 plus 5 gates.


- **Old shader tables are freed.** A lowered pipeline builds a new table
  whenever the scene's record layout changes, which in Escher's open world is
  almost every frame, and kept every evicted one until the pipeline died:
  10137 tables in 7 minutes at 0.40.1, about 3 GB of upload heap by the end,
  by the code's arithmetic. New `proxy/gpu_hold.{h,cpp}` records which command
  list uses which table, stamps the use with a per-queue fence when the list
  is submitted, and ends it only when the list can never run again (Reset or
  destroyed) AND the fence has passed. An evicted table is reused for the next
  layout of the same size once idle, and idle spares beyond four are released.
  Table sizes are rounded up to a multiple of 4096 records so that nearby
  layouts share a size.
- `raytest --churn N`, with `--geom`: after the real dispatch, in the same
  unsubmitted list, N more layouts and dispatches into a decoy, so the real
  dispatch's table is evicted before anything has run. `--churnflush` submits
  after each layout so the reuse path runs. Cases `churn` and `churnflush`,
  both bit-exact against WARP; 13 of 21 tables went into reused buffers in
  `churnflush`. A new gate runs `churn` with `DXR_TIER11_NOHOLD=1`, a test-only
  switch that makes every table look idle, and requires DIVERGE: it gives
  13872 hit/miss mismatches, every hit.
- **A crash at process exit, found and fixed before it shipped.** The first
  build kept its per-queue fences in a static map, released when the DLL
  unloaded, by which time D3D12 may already have been unloaded: `raytest`
  exited with 0xC0000409 on 4 of 6 runs, which the suite reported as 15 to 19
  failed hardware runs, a different set each time. The state is now allocated
  once and never destroyed; 8 of 8 clean, suite 32 of 32. `as_tracker` keeps
  its own fences and readbacks the same way and has not been seen to crash,
  but it is the same pattern.
- Stats line: `tables built N (into a spare R), reused C, buffers freed F`.


- **Counters for lowered dispatches.** One `stats:` line every 10 seconds
  while a count moves, and one `stats at exit:` line: dispatches DRAWN (and
  how many indirect), REFUSED by reason, tables built and reused, top-level
  reads new, changed and unchanged, and the live top-level structures with
  how many builds ago each was rebuilt. Each distinct pair of live structures
  that disagree about a record gets one `conflict:` line naming both.
- Why: the 0.40.0 Escher run refused a lowered dispatch in the open world for
  two live top-level structures (271 and 270 instances) disagreeing about
  record 2068, and could not say how often. The refusal logs once, the table
  line stops at 32 and the re-read line at 8, and all three were spent before
  the open world loaded. A counter cannot be spent.
- No behaviour change: dispatch suite 30 of 30 plus gates. The `conflict:`
  line is not exercised offline; no harness scene has two live structures
  that disagree.

---

## 0.40.0

- **THE DRIVER CRASH'S REAL CAUSE: AN UNANNOTATED HANDLE, NOT A CBUFFER.**
  Since 0.36.x this project has held that a hit shader READING a cbuffer
  through the local root signature crashes the Pascal driver inside
  `CreateStateObject`, and 0.37.0 to 0.39.x baked the record values into
  copies of the hit shaders to avoid the read. It was the handle. At Shader
  Model 6.6 DXC follows every `createHandleForLib` with an `annotateHandle`;
  the lowering did not, for the record resource it adds. Measured one
  variable at a time on the vendored Unreal shader, cache cleared every
  trial: cbuffer record unannotated 9 of 15, annotated 0 of 15; raw buffer
  record unannotated 10 of 15, annotated 0 of 15. The local binding is part
  of the condition: the old `globalrec` control kept the bare handle, bound it
  globally, and was clean.
- **How the wrong answer was reached.** Every earlier variant changed how the
  record was delivered and none changed how its handle was formed. The first
  local root SRV variant was then copied from DXC's 6.6 output, which
  annotates, and read as "a root SRV is safe" at 0 of 30, when it had changed
  two things. The rewriter's own unannotated SRV output crashing 7 of 15 is
  what exposed it. See `phase5/cases/driver-crash/README.md`, corrected.
- **So the bake is gone and each record carries its pair again.** A hit group
  record is now its identifier plus an 8-byte GPU address, its local root
  signature ROOT SRV at t0, space1, pointing at its own (geometry,
  contribution) pair in the same buffer. The hit shader reads it with
  `rawBufferLoad` through an annotated handle at 6.6, and through DXC's 6.5
  form, which has no `annotateHandle`, at 6.5. No hit shader copies, no rebake
  at dispatch, no 256-pair cap: Escher's open world, 383 pairs, was skipped
  entirely at 0.39.x. The records' pairs, conflicts and live-structure rules
  are unchanged.
- Measured: the vendored crash shader through the 0.40.0 rewriter, 0 of 15
  cold; all 60 record-reading Unreal libraries from the last Escher run,
  lowered fresh, one cold compile each, 0 of 60. Dispatch suite 30 of 30; the
  record cases pointed at pair 0 on purpose diverge by the same 4624, 4624
  and 7396 as the bake's check did. Rewriter suite byte-identical between the
  Python and the C++, and the 6.6 record read is checked to be annotated.
- **A harness gap closed: nothing here had ever run a 6.6 shader through the
  proxy.** `raytest` compiled every `--cs` shader at `cs_6_5`, so the dispatch
  suite's `sm66` case tested 6.5 under a 6.6 name. A file named `*sm66*` is
  now compiled at `cs_6_6`, and `geomsm66` is the record case at 6.6.
- Removed: `phase5/rewriter/bake.py`, `proxy/rewriter/rq_bake.{h,cpp}`, the
  `bake` subcommands and the rebake path. `sotest` reads `recordsrv=1` from a
  shape file and builds the local root SRV itself.


- **0.39.1 got through the open world; the GPU hang is gone.** Escher, three
  runs: the open world loaded and ran, which it never did at 0.39.0, so the
  out-of-range table was the hang. The log shows the re-reads and the skip:
  the open world's cutscene scene needs 383 to 392 baked pairs.
- **Then the cutscene crashed, 3 of 3, on Unreal's command list `Close`
  returning `E_INVALIDARG`** (D3D12CommandList.cpp:244, RHI thread), 68 to
  110 seconds in, not a device removal.
- **Likely cause, INFERRED: the instance data copy.** 0.39.1 made it
  repeat, every 8 builds instead of once, and it worked by looking Unreal's
  instance buffer up BY ADDRESS in the resource tracker, which holds no
  references, then recording a barrier and a copy on whatever it found.
  During streaming that can be a resource Unreal already freed, and a list
  referencing a deleted resource fails `Close` with exactly this error: the
  0.38.0 crash was the same symptom from a freed buffer of the shim's own.
- **Now the copy never names Unreal's resource.** A ROOT SRV takes a bare
  GPU address, so a small shader of the shim's, `proxy/instance_copy.hlsl`,
  reads the instance descriptions from the very address the build was given,
  into buffers the shim owns. Nothing is looked up and nothing is
  transitioned: DXR requires the instance buffer in
  `NON_PIXEL_SHADER_RESOURCE` at the build, which is the state a shader read
  needs. The same principle as the group count capture in 0.39.0. The
  compute bindings are restored afterwards, the pipeline the application
  bound LAST last, since a state object and a pipeline state replace each
  other.
- The resource tracker records each buffer's heap type at creation, so
  choosing the upload-heap path no longer calls into a resource that may
  have been freed.
- **Fixed: shader tables rebuilt on every frame.** One of Escher's
  structures alternates between two layouts every frame (max contribution 14
  and 30), and 0.39.1 built a new table on each flip and freed none: 1095 in
  one run. Tables are now cached per layout, eight per pipeline, and a rebake
  retires the cache.
- Verified: dispatch suite 29 of 29; the Phase 4 probe with GPU-only
  instances reads the right answer through the new copy (2 instances,
  contribution 1, both kinds), clean under the debug layer apart from the
  probe's own creation warnings.


- **The first game run with lowered shaders dispatching hung the GPU in the
  open world, every time.** Escher at 0.39.0, `rqphase = 4`: the main menu ran;
  loading the open world gave `DXGI_ERROR_DEVICE_HUNG` (0x887A0006) 41 to 48
  seconds in, four runs of four. Two reports read "Shader compilation failures
  are Fatal", but that came after: the device was gone, the next
  `CreateStateObject` failed with 0x887A0005, and that shader was forwarded.
- **Verified from the log: the dispatches used a table far too small.** The
  only scene data the shim ever read was the menu's, 6 instances reaching
  record 26 or 10, so the open world's lowered dispatches used 27 and 19
  record tables. An earlier run read the open world: 270 instances,
  contribution up to 1998. An index past the table is undefined in DXR.
  INFERRED, not proven: that this is what hung the GPU. The alternative is a
  dispatch simply taking over two seconds in a dense forest on Pascal.
- **Fixed four ways.**
  - Instance data is re-read when a structure may have changed. It used to be
    read once per destination address, so a structure rebuilt in place when a
    level loads kept its first answer forever. CPU-visible descriptions are now
    read on every build (free); GPU ones when the instance count changes, every
    8 builds of that structure, and never while a copy of it is in flight.
  - Only LIVE structures count, ones rebuilt within the last 64 top-level
    builds, so the menu's stops counting. Two live structures disagreeing
    about a record is refused as a conflict, where it used to be merged
    first-read-wins, which would have baked one of them wrongly and silently.
  - The hit group table is PADDED to 4096 records or twice what is known. A
    padded record produces no hit: missing for a frame, never undefined. A
    triangle-only shader with no record data pads with its own record, which
    is still the right answer. With baked record data, a record no known
    instance reaches gets the no-hit record rather than copy 0's answer.
  - A scene needing more than 256 (geometry, contribution) pairs SKIPS the
    dispatch, said once, rather than baking hundreds of hit shader copies at
    about 34 ms each. **This means most lowered passes draw nothing in the
    open world**: 59 of the 63 shaders that lowered bake record data, and the
    open world has about 2000 records. Bringing them back needs the
    contribution read another way, see the brief.
- **Fixed: a list created open had no allocator recorded**, only `Reset`
  recorded it, so splitting such a list failed and 0.39.0 skipped some of
  Unreal's indirect dispatches ("split: no device or allocator").
- **New case `rebuild`**: `raytest --multi --contrib --rebuild` dispatches
  against a structure with every contribution 0, rebuilds it IN PLACE with 0
  and 1, and dispatches again. 0.39.0 gives 9248 of 18496 hits. 0.39.1
  matches, and the log shows the re-read. With the re-read poisoned it still
  matches, through the padding alone. Dispatch suite 29 of 29.


- **Indirect compute dispatch of a lowered RayQuery pipeline is emulated.**
  Unreal issues most of its Lumen and MegaLights inline passes with
  `DispatchIndirect`, read from the engine source: `ExecuteIndirect` with a
  signature of one `DISPATCH` argument, stride 12, no root signature, count 1,
  no count buffer, into a sub-allocated argument buffer. Until now the shim
  forwarded it, the GPU ran the do-nothing carrier, and the pass drew nothing
  with nothing in the log. Measured: the 0.38.1 DLL draws 0 hits where WARP
  draws 8117.
- **The group counts are read without touching the application's argument
  buffer.** Its state is whatever the application's barriers left it in, often
  `INDIRECT_ARGUMENT` combined with other read states, and a transition with a
  guessed `StateBefore` corrupts the application's own tracking. So the shim
  replays the application's own `ExecuteIndirect`, same signature, buffer and
  offset, with a tiny compute shader of its own bound, `proxy/group_count.hlsl`,
  where each group records `SV_GroupID + 1` with an atomic max. The buffer is
  already in the state `ExecuteIndirect` needs, because the application was
  about to make exactly that call. Everything the capture writes is the
  shim's. The compute bindings and the pipeline state are then restored.
- The rest is the indirect `DispatchRays` machinery: the recording is split,
  the counts are read after the segment runs, and `DispatchRays` with groups
  times numthreads goes out on a pooled list at submit time. A rebake for new
  record pairs can happen there too, inside the queue hook.
- Command signatures holding a `DISPATCH` argument are tagged at creation with
  private data, so a reused pointer never carries a stale answer. A count
  buffer, or a signature with other arguments or a root signature, is logged
  as `NOT EMULATED` and nothing is drawn for it.
- **A pipeline state given to `Reset`, `ClearState` or `CreateCommandList` is
  now tracked**, so a split's continuation and the capture can restore it.
  Before, only `SetPipelineState` was, and a continuation after a split lost a
  pipeline bound through `Reset`.
- **`rqphase = 4`** is the full path, dispatch included, with refused shaders
  still given a do-nothing pipeline, so the shaders that lower can run in an
  Unreal game while the refusal list is still long. It worked before by
  accident of the numbering; it is now documented and says so in the log.
- **Three new dispatch cases, 28 of 28 bit-exact.** `raytest --indirect` puts
  the arguments in a GPU-written buffer, in a COMBINED read state, at byte 36
  among decoy counts of 3; `--indirectup` in an upload buffer, read at record
  time; `indirectgeom` rebakes at submit. Sensitivity, both measured: the old
  DLL gives 0 hits against 8117; capturing at offset 0 reads the decoy, 3x3x3
  groups, and diverges. The debug layer reports nothing from the shim.


- **Fixed: a command list could fail to `Close` with `E_INVALIDARG`, which
  Unreal makes fatal.** One Escher run in five died on "hr failed at
  D3D12CommandList.cpp:244 with error E_INVALIDARG", which is
  `FD3D12CommandList::Close`, on the RHI thread, 18 seconds in.
- The cause was this shim. When a top-level build reads GPU-written instance
  data, the shim records a copy into a readback buffer it owns, then reads the
  copy once a fence it signals after a submission has passed, and drops the
  buffer. It stamped EVERY pending copy on EVERY submission, on the stated
  assumption that anything recorded had gone out by then. With several
  threads recording, that is false: another thread's submission passed the
  fence, the shim parsed a buffer the GPU had not written yet, and released
  a resource that a still-open list referenced.
- It also parsed garbage. Reproduced offline, the old DLL read "max
  contribution 0, geometry reached: none" for a scene whose truth is
  contribution 1 with both kinds, then the device was removed.
- Now a copy is stamped only by the submission that carries the list that
  recorded it, a list that is reset or destroyed unsubmitted drops its copies,
  and each queue has its own fence, because one fence signalled on several
  queues is not ordered.
- Almost certainly also the `#921 resource deleted prior to closing the
  command list` and `DEVICE_HUNG` of the 0.36.6 run, which named a resource
  in the middle of Unreal's acceleration structure builds. Inferred, not
  re-run.
- **New test: `tier11probe hw -openlist`.** It keeps the list holding the
  top-level build open while two other submissions run to completion, then
  closes it. The 0.38.0 DLL is killed by it (0xC0000409; under `-debug` the
  device is removed), 0.38.1 passes, clean under the debug layer, and reads
  the right instance data. Implies `-gpuinst`.
- The DLL deployed as 0.38.0 logged itself as 0.37.0: it was built before the
  version number was bumped. Its code was 0.38.0. Deployment now checks the
  version resource of the copied files, not only that their hashes match the
  build.

## 0.38.0

- **`SV_GroupID`, `SV_GroupThreadID` and `SV_GroupIndex` now lower.** 24 of
  the 129 refusals from the 0.37.0 Escher run were the validator rejecting
  `dx.op.groupId` (94) and `dx.op.flattenedThreadIdInGroup` (96) in the
  raygen, where no compute thread-index op is legal. Read from the engine
  source first: `LumenRadianceCacheHardwareRayTracingCS` takes `SV_GroupID`
  and `SV_GroupIndex`, unwraps them into a linear trace index, and has no
  groupshared memory or barrier in that entry point.
- The shim launches exactly groups times numthreads rays, one per thread, so
  `DispatchRaysIndex` IS each thread's `SV_DispatchThreadID`, and the group
  values follow exactly: `SV_GroupID.c = DRI.c / numthreads.c`,
  `SV_GroupThreadID.c = DRI.c % numthreads.c`, and `SV_GroupIndex` is those
  flattened, `(z * ny + y) * nx + x`. Emitted in the raygen and, when the
  Proceed loop reads them, rebuilt in the generated hit shaders the same way
  `threadId` already was. What a group SHARES, groupshared and barriers, is
  still refused. The divisors are constants of at least 1, so recomputing
  cannot divide by zero.
- Python and C++, byte-identical, including on the real 115 KB Unreal shader
  from the dump, which now validates and signs. `lower.py` gains a numthreads
  reader matching `rq::NumThreads`, and a shader that has none refuses with
  one message in both.
- New case `group`, in both suites: `numthreads(16, 8, 1)` so the axes
  differ, the pixel computed ONLY from the group values, and `SV_GroupIndex`
  gating the commit inside the loop so the any-hit rebuilds it too. Bit-exact
  against WARP, 9031 hits.
- **The first version of that test could not fail, and was caught.** Swapping
  the axes' group sizes diverged by 5999, but a wrong row stride in the
  flattening matched WARP exactly: the gate read bit 2 of `SV_GroupIndex`,
  which comes only from x whatever the stride. It now reads bit 4 XOR bit 2,
  and the same poisoned build diverges by 5398.
- NOT yet run in the game, and NOT yet able to render anything there: see the
  indirect dispatch note in CLAUDE.md. This pass reaches Unreal through a
  compute `DispatchIndirect`, which the shim does not emulate yet.

---

## 0.37.0

- **The GPU crash is fixed, at its cause.** A hit shader READING a cbuffer bound
  by a local root signature makes the Pascal driver access-violate inside
  `CreateStateObject`, intermittently, on a cold compile. That read was how
  the shim delivered `GeometryIndex` and `InstanceContributionToHitGroupIndex`
  to the hit shaders. It is gone.
- **New pass: baking.** `phase5/rewriter/bake.py` and
  `proxy/rewriter/rq_bake.cpp`, byte-identical, take the lowered text and a
  list of (geometryIndex, instanceContribution) pairs, replace every record
  read with an immediate, and emit one copy of every hit shader per pair
  (`AnyHit_k`, `ClosestHit_k`, `Isect_k`, `ClosestHitProc_k`). The record
  type, its global, its resource record and any declaration left unused go
  with it, and the pass refuses its own output if a record read survives.
  `lower()` is unchanged, so nothing that reads no record moves by a byte.
- **The pipeline bakes twice.** The pairs belong to the scene and the scene
  does not exist when the pipeline is created, so the shim bakes `(0, 0)`
  there, which is what the old table held before the first dispatch too. The
  first dispatch that needs a pair it lacks lowers the shader again from the
  original bytes, builds a new state object with one hit group per pair, and
  retires the old one. The pair set only grows, like the table.
- **No local root signature, and hit records are 32 bytes again.** Each record
  points at the hit group copy carrying its own pair.
- Dispatch is now serialised per pipeline under a lock, because a dispatch can
  rebuild both the table and the state object and command lists are recorded
  on several threads.
- `dxrw rewrite` bakes as the proxy does, `0:0` by default or a given list;
  `dxrw bake` and `dxrewrite.py bake` expose the pass. The shape file the
  shim dumps gains `baked=N`, and `sotest` builds a baked library the way the
  shim does.
- Measured, NVIDIA cache cleared before every trial: the fifteen Unreal
  libraries from an Escher run that read record constants crashed at 30 to 80
  percent before, and are **0 of 225** baked. The vendored crasher is 10 of 15
  as it was and 0 of 15 baked, side by side. A real Unreal shader baked with
  27 pairs, what Escher's scene asked for, is 0 of 15.
- New dispatch case `bothgeom`: both kinds, every commit gated on the
  contribution the record reports, so all four hit shaders are copied and
  the pipeline builds a triangle and a procedural group per pair. With every
  record forced onto copy 0 it diverges by 7396, exactly the procedural hit
  count; `geom` and `geomcontrib` diverge by 4624 under the same forcing. The
  per-record copy choice carries the result.
- The rewriter suite gains a bake section: Python and C++ byte-identical, the
  result validates, and no record read survives, on three pair lists.
- The driver-crash repro can now be run from a clone. `*.bin` was ignored, so
  none of the `.rs.bin` root signatures beside the vendored libraries were
  ever committed, and a DXR state object does not build without one.
- Documentation brought up to date:
  - README: the status says plainly that a full Unreal run does not work yet
    and why, the side-effect refusal from 0.36.6 is listed, and the accessor
    paragraph describes the baking instead of the local root signature.
  - docs/usage.md: the five diagnostics are acknowledged instead of "exactly
    six settings, there are no others", `dump` is described as writing lowered
    shaders too, there is a troubleshooting entry for the device being removed
    during pipeline creation, and the Unreal notes state where a real game
    stands, including that a refused shader is fatal to it.
  - dxr-tier-11.example.ini: `rqstub`, `rqphase` and `rqonly` were missing,
    `rqlimit` was described as it worked before 0.36.2, and the whole block had
    been appended to the end of the `dxgi.dll` section. They now have their
    own section, with the Unreal caveat stated once at the top.
  - The Versioning section above no longer says 0.x means the tier flip is
    opt-in, which stopped being true at 0.10.0, and it records which versions
    have tags.
- Tagged `v0.37.0`.

---

## 0.36.7

- **`createHandleFromHeap` (218) joins the recomputable list**, which closes the
  single largest refusal a real game produces. The 0.25.0 note said a heap
  handle used inside the Proceed loop is refused because 218 is not on that
  list, and filed it as correct. It was measured on a shader that kept all 16
  of its heap handles in the raygen, so nothing ever counted the in-loop case.
  Counted from one Escher run: 58 of 157 refusals are exactly this.
- It is recomputable for the reason the other handles are, one step further
  out. The descriptor heap is set on the command list and is the same heap in
  the any-hit as in the raygen, and the index reaches it from a cbuffer, which
  holds the same bytes for the whole dispatch. The fixpoint enforces the "from
  a cbuffer" half by itself: 218 is admitted only when its index is ALREADY
  recomputable, so an index built from a UAV read or a phi still refuses. It
  needs no conversion, unlike 57 and 217, because a heap handle means the same
  thing in a library, so it is emitted verbatim.
- **Measured on the real corpus, not on the suite.** Replaying the 58 dumped
  Unreal shaders: 18 now lower and go container in to signed container out; 16
  turn out to do a UAV append inside the loop as well and hit the side-effect
  refusal from 0.36.6 instead; 24 still refuse because their chain runs
  through a `rawBufferLoad` or a `textureLoad`. All 18 are byte-identical
  between the Python and the C++, and the two agree on every one of the 58
  outcomes.
- All thirteen render cases are byte-identical to before, 23 dispatch cases
  and four gates pass, 17 of 17 refusal checks.
- **GAP, stated rather than hidden: no RENDER test covers a heap handle inside
  the Proceed loop.** The suite has no case that indexes
  `ResourceDescriptorHeap` there, so what is proven is that 18 real engine
  shaders lower, validate, sign and agree across two implementations, not that
  the result draws the right pixels. A case for that is the next thing to
  build.

## 0.36.6

- **A Proceed loop body that WRITES is now refused.** The loop isolation check
  guards what the body READS, and nothing guarded what it writes. The two are
  not the same question: the any-hit shader the body becomes runs a different
  number of times than the loop does, by design. With
  `RAY_FLAG_FORCE_OPAQUE` no candidate is yielded so it never runs at all, and
  with `FORCE_NON_OPAQUE` it runs once per candidate in an
  implementation-defined order. A store, an append or an atomic there means
  something different after lowering, silently.
- Found on `RayTracingDebugMainCS`, a real UE 5.8.2 shader that appends a
  debug record per candidate. It lowered, validated, signed, and then killed
  the device inside `CreateStateObject`. **Whether the write is also what the
  driver choked on is NOT established and this refusal does not rest on it.**
- The rule comes from the module rather than a hand-kept list of store
  opcodes, which would be incomplete the day DXIL grows another one: DXC marks
  every `dx.op` declaration with an attribute group, and a bare `nounwind`
  writes memory where `readnone` and `readonly` do not. The group numbering is
  resolved per module, not assumed, which is the bug 0.26.0 had to fix once
  already. The `rayQuery_*` ops are exempt because they are rewritten rather
  than transplanted, and the analysis already refuses one it does not know.
- Both implementations, byte-identical, and all thirteen render cases still
  produce identical output, so nothing existing moved.
- `test_reject.py` provokes it by adding a counter update to a known-good
  loop, on the handle that loop already reads through, so the isolation check
  exempts it and the new refusal is what fires. Pointing it at a UAV handle
  instead makes `refuse_uav_in_loop` fire first, which is how the two were
  told apart.
- LIMIT: the check reads `dx.op` calls. A plain `store` reaches only an alloca
  or groupshared in practice, and groupshared around a query is already
  refused.

## 0.36.5

- Video memory is logged immediately before a RayQuery state object is built,
  from `IDXGIAdapter3::QueryVideoMemoryInfo`, local and system segments. The
  one library that kills the device inside `CreateStateObject` in a shipping
  game builds perfectly on the same card offline: alone, sixty times over, and
  with 261 other state objects already held. Every input is therefore
  exonerated and the difference is what else the device has been asked to do.
  Memory is the first thing about a loaded game an empty probe cannot
  reproduce. A measurement, not an argument: if usage is nowhere near budget
  the idea dies in one run.
- `sotest`'s directory walk capped at 64 libraries, so a 261-library test
  silently became a 64-library one and still reported "device still alive".
  Raised to 1024.

## 0.36.4

- The D3D12 debug layer is relayed into the proxy log as it speaks, through
  `ID3D12InfoQueue1::RegisterMessageCallback`. The layer reports through
  `OutputDebugString`, so reading it meant running DbgView beside the game and
  correlating two clocks by eye. That is useless for a device removal: the call
  that kills the device never returns, so nothing can drain an `ID3D12InfoQueue`
  afterwards. A registered callback is delivered synchronously, while the call
  is still inside the runtime, so a message produced inside a call that never
  returns still gets written. INFO and MESSAGE are dropped. Present only when
  the debug layer is running, which for a shipping game means `dxcpl.exe`.
- `CreateStateObject` is announced in the log BEFORE it is called, so the last
  line of a dead log names the call rather than leaving it to be inferred from
  an absence.
- Neither changes behaviour. 23 dispatch cases and all four gates pass.

## 0.36.3

- `rqonly = N` builds ONLY the N-th RayQuery shader that lowers, counting from
  0, and refuses every other one even though it lowered. `rqlimit` can only ask
  "how many", and the bisect it produced ended on a question that is not a
  number: the seventh shader kills the device inside the game and builds
  perfectly offline, with its own root signature, alongside the other six. So
  the next thing to separate is whether that shader alone does it or whether it
  needs the other six present. `rqonly` takes precedence over `rqlimit`.
  A bisect knob, not a setting.

## 0.36.2 (2026-09-22)

### rqlimit counted the wrong thing, and burned two runs doing it

`rqlimit = N` was meant to cap how many state objects exist, so the crash
could be bisected by count. It counted every shader that REACHED `TryCreate`
instead. Those are not the same set, because the first shader Unreal creates
is not the first one that lowers. With `rqlimit = 1` the entire budget went to
a shader the rewriter then refused for loop isolation, so **zero** state
objects were built and the run measured nothing. That happened twice, and only
became visible once 0.36.1 made the phase path log at all.

The gate now sits after the rewrite and before anything is built, so a refused
shader does not spend the budget and `rqlimit = N` means what it says.

**The shape of this mistake is the one the brief keeps recording**: a knob that
looks like it measures the thing, measures something adjacent, and the test
passes without failing. A run that built nothing is indistinguishable from a
run that built something harmless, unless the log says which.

### What the readable log showed

163 RayQuery shaders in Escher's frontend alone. Of the ones actually
attempted, exactly one refusal, and it was loop isolation reading `%v119`. The
real refusal rate is still unknown, because `rqlimit` forwarded the other 162
before the rewriter saw them.

---

## 0.36.1 (2026-09-22)

### A phase made every outcome silent, and it cost a run

0.36.0 gave a REFUSED shader a do-nothing pipeline so the phases would be
comparable. It did that by returning before the log line and before
`shdump::Refused`, so under any `rqphase` the log said nothing per shader at
all. A run with `rqlimit = 1` then could not answer the only question it was
asked: did that one shader lower and build a state object, or was it refused.
The crash/no-crash bit is worthless without it.

Every outcome under a phase is now counted and logged, and a refusal is dumped
as it would be normally:

    rqphase: RayQuery shader N lowered, state object BUILT
    rqphase: RayQuery shader N REFUSED, do-nothing pipeline substituted: <why>

**The rule this breaks is one the brief already states.** When you change what
the product does, re-ask what each test is still measuring. Making the phases
comparable quietly removed the instrument that made them readable.

### The pipeline library wrapper was guarded the wrong way round

`CreatePipelineLibrary` wrapped only when `m_tier11`, which is true when the
REAL hardware already reports Tier 1.1. On such hardware this shim never
produces a stand-in pipeline, so there is nothing to decline; on Pascal, where
stand-ins exist, the library was never wrapped. The whole of
`d3d12_pipeline_library.cpp` was dead code on the only cards it was written
for. Every other guard in that file reads `!m_tier11`.

Found by reading the call site while chasing something else, not by a test,
because no test covers a PSO cache.

---

## 0.36.0 (2026-09-22)

### rqphase = 1 did not exonerate anything, and the experiment was at fault

That run ended with

    LowLevelFatalError [PipelineStateCache.cpp:730]
    Shader compilation failures are Fatal.

rather than a GPU crash, which looks like the DXIL rewrite being cleared. It is
not. A forwarded RayQuery shader is fatal in Unreal, so the run ended early, at
a point that has nothing to do with the crash being bisected. **`rqlimit = 0`
had the identical flaw and it was written down at the time.** Making the same
mistake twice in one investigation is worth recording more than the fix is.

While a phase is set, a REFUSED shader now gets a do-nothing pipeline as well.
Every phase then runs the game equally far, and the only variable is how much
of the lowering happened.

### The second executable is a launcher, not a second renderer

`C:\DW\Escher\Escher.exe` is 176 KB of `BootstrapPackagedGame`: it
`CreateProcess`es `Escher\Binaries\Win64\UE5_Frontend_UI-Win64-Shipping.exe`
and imports neither d3d12 nor dxgi. The shim is beside the right binary.
Checked rather than assumed, because "the other exe" would have invalidated
every run so far.

### The game's own D3D12 runtime makes no difference either

Every offline test used the OS runtime, 10.0.26100; the game loads
`D3D12Core.dll 1.618.5.0` from its own `Binaries\Win64\D3D12\x64`. `sotest` now
exports `D3D12SDKVersion` and `D3D12SDKPath`, loads that exact DLL and prints
which one it got.

All seven libraries still build and are held with the device alive. So the
state object is not the cause on any runtime, at any count, on any number of
threads.

---

## 0.35.0 (2026-09-22)

### DRED says the GPU was executing nothing

`-gpucrashdebugging` reached the game, `RHI.DRED` is `true`, and the report has
**no breadcrumbs and no page fault data**. Aftermath was on and wrote no dump.

That is a result, not a blank. DRED breadcrumbs record command list progress;
none means the GPU was not running tracked work when the device went. No page
fault means nothing touched bad memory. `DXGI_ERROR_DRIVER_INTERNAL_ERROR` with
neither is a **CPU-side driver failure**.

Found by reading the engine source, which had been sitting on this machine
unread for a day: `UE::RHI::ShouldEnableGPUCrashFeature` makes one command line
switch force every GPU crash feature on. Every earlier report said
`RHI.DRED false`, which is why eight runs said the GPU died and none said what
it was doing.

### Also from the source, and tested because of it

`FD3D12PipelineState::CreateAsync` starts an
`FAsyncTask<FD3D12PipelineStateWorker>`, so Unreal creates compute PSOs on
worker threads and this shim's `CreateStateObject` calls are concurrent. Every
test here was single-threaded.

`sotest --threads 8 --repeat 3`: **168 state objects created concurrently on
the 1070, none failed, device alive.** Together with 210 created in sequence,
that rules out one bad library, cumulative creation, resource limits and
concurrency. None of it is worth testing again.

### rqphase, bisecting the middle instead of guessing at it

`rqstub = 1` runs and full lowering crashes, so the cause is between them.
Everything in between has been replayed offline and none of it reproduces. So
stop part-way through instead:

    rqphase = 0   nothing (the same as rqstub)
    rqphase = 1   rewrite the DXIL, throw it away
    rqphase = 2   rewrite, then create the state object
    rqphase = 3   rewrite, state object, then build the shader table
    absent        all of it

A stopped phase keeps everything it built alive and attached to the carrier, so
driver objects and memory match a real run. It simply never registers the
carrier, so no dispatch is substituted and the pipeline does nothing.

Two runs locate it. Measured both ways: `rqphase = 2` gives DIVERGE on every
case in the dispatch suite, which is what "built but never run" looks like, and
unset all 23 pass.

---

## 0.34.0 (2026-09-22)

### Stop handing the application an object D3D12 never made

Unreal never created a pipeline library, so 0.33.0's `StorePipeline` guard was
not the crash either. It is kept, because it is correct, but it was the fourth
consecutive fix of the same shape and the shape is the problem.

`Dxr11RayQueryPso` was an `ID3D12PipelineState` this shim implemented itself
and gave to the application. Every call that can carry one back to the runtime
then has to be found and trapped, and they were found one crash at a time:

    0.x     SetPipelineState
    0.31.0  Reset, ClearState, CreateCommandList
    0.33.0  StorePipeline

Each fix was right and none was the last one, **because there is no list of
every place a pipeline state can go.** An engine can name it, cache it,
serialise it, hand it to an interface this shim does not wrap, or do something
nobody here has thought of.

So the application now gets a **real** pipeline state: its own root signature,
and the do-nothing compute shader 0.32.0 already ships for `rqstub`. The
lowered query is attached to it with `SetPrivateDataInterface`, the same
mechanism the AddToStateObject emulation has used since Phase 4.

The carrier's shader is never executed. `Dispatch` is still intercepted and
still replaced by `SetPipelineState1` plus `DispatchRays`, so what the carrier
contains has never mattered. What matters is that **D3D12 made it**, so every
call the application makes on it is D3D12 handling its own object.

Two things fall out of that, and both are simplifications:

- `Reset`, `ClearState` and `CreateCommandList` forward the pointer again.
  They only look it up now, to know which query the list is bound to.
- Recognising one is a pointer lookup in a small map rather than a private
  `QueryInterface`. The carrier owns the query object, so the entry is removed
  in the query's own destructor and can never outlive it.

### Still not claimed

That this is the crash. But it is a different kind of change from the four
before it: those closed one door each, this removes the corridor.

---

## 0.33.0 (2026-09-22)

### rqstub RUNS the game, so the cause is ours

With every RayQuery shader replaced by a do-nothing compute pipeline, and
everything else unchanged, **the game runs.** Tier 1.1 still claimed, ray
tracing still enabled, Unreal's own DXR 1.0 pipelines and acceleration
structure builds still happening. No GPU crash.

So it is not Unreal driving ray tracing on Pascal. It is something this shim
produces or hands over.

The lighting going white and the hues shifting under `rqstub = 1` is the stub
working: the RayQuery passes write nothing, so the lighting reads empty
buffers. Not a rendering bug, and not evidence of one.

### StorePipeline was the last unguarded door

`Dxr11RayQueryPso` is an `ID3D12PipelineState` that is not a real D3D12 object.
0.31.0 closed `Reset`, `ClearState` and `CreateCommandList`. One more call can
carry one to the runtime, and it does not look like a pipeline call at all:

    ID3D12PipelineLibrary::StorePipeline(name, pPipelineState)

An engine with a PSO cache asks the runtime to SERIALIZE a pipeline state so it
can be reloaded next launch. Unreal has exactly that machinery, in
`PipelineStateCache.cpp`, **which is the file its fatal error named from the
very first engine run.** Handing it an object D3D12 did not create means
reading a vtable and fields that are not there.

`CreatePipelineLibrary` was forwarded untouched, so the application held a real
library and could store anything in it. It is now wrapped, for this one method.
Everything else forwards; nothing is cached, rewritten or inspected here.

A declined store returns S_OK. The application believes it cached the pipeline,
the next launch misses on that name, and it creates it again, which is the
ordinary cache-miss path and one this shim already serves.

### Not claimed

That this IS the crash. It is the last place a stand-in can reach the runtime,
and the coincidence with the named file is suggestive, but the run decides.
What IS established, and was not before: the cause is on this side of the line.

---

## 0.32.0 (2026-09-22)

### nowrap = 1 runs the game, and that narrows it without settling it

Six versions and four real defects into chasing the GPU crash, the control this
brief documents was finally run. **`nowrap = 1` runs normally: no GPU crash.**

So nothing the driver does on its own account is killing it. But that is less
than it looks like, and saying so matters more than the result. `nowrap = 1`
hands over the real device, so Unreal sees Tier 1.0 and switches ray tracing
off entirely. "No crash" is therefore consistent with two different stories:

- this shim's translation is at fault, or
- ray tracing simply did not happen.

`rqlimit = 0` cannot separate them either: a forwarded RayQuery shader is a
fatal error in Unreal, so that run ends before the interesting part.

### rqstub, which separates them

    rqstub = 1

Every RayQuery shader becomes a REAL compute pipeline state that does nothing.
The application is satisfied and carries on, Tier 1.1 is still claimed, ray
tracing stays enabled, **Unreal's own DXR 1.0 pipelines and acceleration
structure builds still run**, and this shim lowers not one shader.

- **Still crashes** the cause is Unreal driving ray tracing on Pascal, not
  anything translated here, and this project cannot fix it.
- **Runs** the cause is in what the lowering produces or in how it is
  dispatched, with everything else held constant.

It is applied on BOTH pipeline creation paths. The stream form is the one that
matters, because that is the only one Unreal uses; a diagnostic that covered
only the struct form would not have touched a single shader in the game.

`proxy/rq_stub_cs.h` is a signed container for
`[numthreads(1,1,1)] void main() {}`, generated once with dxc and checked in,
because the proxy has an assembler and a signer but no HLSL compiler and adding
one for four instructions is not worth it. A shader with no resources is
compatible with any root signature, so it stands in for whatever was being
created.

Measured: with `rqstub = 1` the dispatch suite reports DIVERGE on every case,
which is what "a pipeline that does nothing" should look like, and with it off
all 23 pass.

---

## 0.31.0 (2026-09-22)

### The stand-in PSO was reaching the driver through three other doors

`Dxr11RayQueryPso` is an `ID3D12PipelineState` the application holds and never
inspects. It is not a real D3D12 object, and the driver must never see it.
`SetPipelineState` has always trapped it. **Three other calls take a pipeline
state and none of them did:**

    Dxr11CommandList::Reset(allocator, pInitialState)
    Dxr11CommandList::ClearState(pPipelineState)
    Dxr11Device::CreateCommandList(..., pInitialState, ...)

All three forwarded the pointer straight through, so the driver was handed an
object it did not make and asked to treat it as a pipeline state.

**Resetting a command list with a PSO is the ordinary way to reuse one**, and
it is what Unreal does. This project's harness has always reset with `nullptr`,
which is why every test passed while a real engine hit it on the first frame.

All three now recognise the stand-in, pass `nullptr` to the real call, and
remember it, so a list created or reset with one still dispatches correctly.

### The harness now resets the way an engine does

`raytest` closes and re-resets its list WITH the pipeline state before
dispatching. Put the bug back and the first case fails with
`cmdlist Close (hr=0x80070057)`: the runtime rejecting a list reset with an
object that is not a pipeline state. Without that change the suite passes
either way, which is exactly what it did through five versions of chasing this.

### What this does NOT claim

It is not established that this was the GPU crash. What is established:

- **The generated libraries are fine.** All seven dumped from a crashing run
  build on the 1070 individually, and all seven build and are held at once in
  one process, with the device still alive afterwards. `sotest --dir` does it
  in about a second.
- **They are fine on WARP too**, so they are valid DXR 1.0 rather than merely
  tolerated.
- So the driver dying is not "this library cannot be compiled", which is where
  0.30.0 left it.

Handing the driver a bogus pipeline state is a real defect with a real
mechanism for `DXGI_ERROR_DRIVER_INTERNAL_ERROR`, found by looking at what else
the shim gives the driver rather than at the shaders. Whether it is THE cause
is a question for the next run.

### A measurement that was not clean

The first `sotest` results were taken with a stale 0.16.0 proxy sitting in
`phase5out`, so the probe ran against a wrapped device claiming Tier 1.1
instead of the real driver. The numbers did not change when it was moved aside,
but they were not evidence until they were taken again without it.

---

## 0.30.0 (2026-09-22)

### rqdispatch answered nothing, and the reason IS the answer

`rqdispatch = 0` crashed the GPU exactly as before. But **the log never printed
the `rqdispatch = 0` line**, and that setting is read inside the dispatch path.
Its absence means `DispatchAsRays` was never called.

So no lowered dispatch has ever executed, in that run or any earlier one. The
bisect was a no-op on a code path that never runs, which is why it changed
nothing. Reading the log for what is MISSING was worth more than the
experiment.

That settles the split anyway: **the device dies while state objects are being
created, before a single generated ray is traced.** Six libraries compile, then
the device is gone.

### Capturing the root signature, because a library alone cannot be replayed

`sotest lowered_006.out.dxil` on WARP returns `E_INVALIDARG`: the library
declares bindings and `CreateStateObject` needs a global root signature that
provides them. D3D12 offers no way to get a blob back out of an
`ID3D12RootSignature`, so there was nothing on disk to rebuild one from.

Every root signature an application creates goes through the wrapped device, so
the blob is kept on the way past, keyed by the object that came back. Same
trick `res_tracker` uses for buffers and the same lifetime rule: no reference
is held. The dump now writes `lowered_NNN.rs.bin` beside the pair.

### sotest: one question, one second, no game

`phase5/sotest.cpp`, built by `build_sotest.bat`. It takes the dumped set and
builds the SAME state object `rq_pipeline.cpp` builds, on hardware or on WARP.

The dump writes four files now, because a library and a root signature are not
enough: the hit group TYPES depend on what the lowering produced, and the first
version of sotest inferred those by searching the container for export names.
`lowered_NNN.shape.txt` records what the shim actually decided, and sotest
refuses to run without it rather than guessing and reporting a state object
nobody built.

    sotest lowered_006.out.dxil lowered_006.rs.bin
    sotest lowered_006.out.dxil lowered_006.rs.bin warp

Three runs of a real game have been spent on this and each answered one
question. A driver that falls over falls over here instead, on one shader, with
nothing else running, and `GetDeviceRemovedReason` is asked directly rather
than read out of a crash report afterwards.

WARP first is the useful order: if WARP accepts a library the fault is likely
NVIDIA's, and if WARP refuses it the message says what is actually wrong.

---

## 0.29.0 (2026-09-22)

### The GPU crash is ours, and rqlimit was the wrong instrument

`rqlimit = 0` changed the failure from `Fatal error!` with a GPU crash dump to

    LowLevelFatalError [PipelineStateCache.cpp:730]
    Shader compilation failures are Fatal.

which is Unreal reacting to the driver rejecting a forwarded RayQuery shader.
**No GPU crash.** So the device removal is caused by this shim's substitution,
not by something the game does on its own.

But that is nearly all it establishes, and rqlimit cannot establish more.
Unreal dies at the FIRST forwarded shader, long before the point where the
driver had been dying, so every setting between 0 and "all" ends the run early
for a reason that has nothing to do with the crash being chased.

**This project had already written that down**: "In Unreal, a refusal is a
crash." A bisect built on refusing was never going to work, and the note
explaining why was in CLAUDE.md before the bisect was written.

### rqdispatch, which is the bisect rqlimit should have been

    rqdispatch = 0    build every lowered pipeline, dispatch NONE of them
    rqdispatch = 3    dispatch only the first three, counted in creation order
    absent            dispatch all of them, the normal behaviour

Every state object is still created and every pipeline still handed to the
application, so nothing is refused and the game runs. What changes is only
whether the GPU is asked to execute the lowered work.

That splits the crash in two, and it is the split nothing so far has tested:

- crash survives `rqdispatch = 0`  the driver cannot COMPILE one of the
                                   libraries, and the dump already has all
                                   seven of them
- crash disappears                 the driver cannot EXECUTE one of the
                                   dispatches, and the index narrows it

Rendering is wrong while it is set, which is the point, and it says so.

Measured both ways: with `rqdispatch = 0` the dispatch suite reports DIVERGE
rather than failing, which is what "built but never run" should look like, and
unset all 23 cases pass.

---

## 0.28.0 (2026-09-22)

### rqlimit, a bisect for the driver crash

0.26.0 and 0.27.0 both ended the same way: the shim lowers shaders, the driver
compiles their state objects, and then the device dies with
`DXGI_ERROR_DRIVER_INTERNAL_ERROR`. 0.27.0 got further, six shaders lowered
instead of four, and crashed in the same place.

Nothing in the log says WHICH of them the driver could not survive, and
reasoning about it has produced two plausible stories and no evidence. So:

    rqlimit = 0    substitute nothing, forward every RayQuery shader
    rqlimit = 3    substitute the first three, forward the rest
    (unset)        substitute all of them, the normal behaviour

Shaders are counted in creation order, which is stable enough across runs of
the same scene to bisect with. A forwarded one is logged with its index and the
reason, so the log says exactly what was skipped and why.

This is a diagnostic, not a setting, and it says so when it is on.

Measured both ways rather than assumed: with `rqlimit = 0` the dispatch suite's
first case fails with `CreateComputePipelineState (hr=0x80070057)`, which is
the driver rejecting a RayQuery shader on Tier 1.0, exactly what forwarding is
supposed to produce. Unset, all 23 cases pass again.

### What the dump established

`lowered_006.in.dxil` is 13132 bytes, which is `RayTracingDebugMainCS`, the
same shader dumped as `refused_010.dxil` two versions ago. Dumps are written
before `CreateStateObject`, so 000 through 005 are the six that succeeded and
006 is the one that reported device-removed.

That does NOT make 006 the culprit. Device-removed on a creation call usually
means the device was already gone, so 006 is as likely to be the first call
after the crash as the cause of it.

All seven use `createHandleFromHeap`, so bindless is not what separates them.

---

## 0.27.0 (2026-09-22)

### Dump the shaders that LOWER, not only the ones that do not

A real Unreal session lowered four shaders, built their state objects, and then
the driver died with `DXGI_ERROR_DRIVER_INTERNAL_ERROR`. Those four were the
prime suspects and **none of them existed anywhere on disk**, because `dump`
only ever wrote refusals. There was nothing to replay through
`CreateStateObject` short of launching the game again.

`lowered_NNN.in.dxil` is the application's container, `lowered_NNN.out.dxil` is
the library this shim generated and handed to the driver. The input is what
`dxrw rewrite` needs to reproduce the lowering; the output is what the driver
actually saw, which is the one that matters when the driver is the thing that
crashed.

Written **before** `CreateStateObject`, deliberately. A library that lowers
cleanly and then kills the driver is exactly the case worth having, and dumping
after the call would miss it.

Same `dump` setting and same cap, but its own counter, so a run that lowers a
lot and refuses a little does not lose its refusals to the limit.

Checked rather than assumed: `dxrw rewrite` on a dumped `.in.dxil` reproduces
the dumped `.out.dxil` byte for byte, so what lands on disk is genuinely
replayable.

### The 0.26.0 fixes had not been installed

The run that reported them still failing was `shim 0.25.0`, which the log said
on its first line. The version was bumped and `dxrw.exe` rebuilt, but the proxy
DLL itself was not, so nothing new ran. The `dxgi.dll` beside the game was
older still, at 0.24.0.

Nothing in the tooling catches this. The log prints the version on every run
and that is the evidence, but it takes somebody reading it.

---

## 0.26.0 (2026-09-22)

### Attribute group numbers are the module's, not a constant

The lowering wrote `#1` for nounwind, `#2` for nounwind readonly and `#3` for
noreturn nounwind, because that is how DXC numbered every shader this project
had written. A real Unreal module numbers them differently:

    ours     #0 readnone  #1 nounwind           #2 nounwind readonly  #3 added
    Unreal   #0 readnone  #1 nounwind readonly  #2 nounwind           #3 ABSENT

`#3` was appended by replacing the literal line
`attributes #2 = { nounwind readonly }`, which that module does not contain, so
it was never added. `AnyHitNull` was then marked `#3`, which resolved to
nothing, so `IgnoreHit` was not noreturn and the `unreachable` after it was
illegal:

    error: Instructions must be of an allowed type.
    note: at 'unreachable' in block '#0' of function 'AnyHitNull'.

The message names the instruction and not the attribute that made it illegal,
which is a long way from the cause. Three of six refusals in one real session.

The generated text now writes placeholders that are resolved against the input
module, reusing a group that exists and appending one that does not. Ours still
resolve to 1, 2 and 3, so every existing output is byte-identical.

### An unused declare is a validation error, including ours

`dx.op.dispatchRaysIndex` was declared unconditionally. It only replaces
`threadId`, so a shader that never read `SV_DispatchThreadID` never calls it.
**Every shader in this suite reads it**, which is exactly why this was
unconditional and why nothing here could find it.

### The test that would have caught it did not exist

Every input in the suite agrees with the hardcoded numbering, so no case could
expose it. `test_reject.py` now rewrites a known-good module to the other
numbering before lowering it, and checks that each generated function carries
the id its module actually uses. Put the bug back and that check fails, which
is the only evidence that it is a check at all.

### Measured, on the six shaders a real Unreal session refused

    refused_000  assembler, use of undefined value          still refused
    refused_001  2 RayQuery objects (they are sequential)    still refused
    refused_002  attribute numbering                         NOW LOWERS
    refused_003  loop body reads a caller local              still refused
    refused_004  attribute numbering + unused declare        NOW LOWERS
    refused_005  attribute numbering                         NOW LOWERS

### Not fixed, and not yet explained: the GPU crash

That session ended in a **GPU crash**, not a shader compile failure.
`CrashType GPUCrash`, and `D3DDeviceRemovedReason` is `0x887A0020`,
`DXGI_ERROR_DRIVER_INTERNAL_ERROR`. Four shaders had lowered and built state
objects successfully before it.

Two candidates and no evidence separating them: the refused shaders, which are
forwarded unchanged so a RayQuery DXIL reaches a Tier 1.0 driver, or the
libraries this shim generated. Fewer refusals means less of the first, so this
release reduces exposure without establishing a cause.

The next build is the diagnostic, not a guess: dumping the shaders that LOWER
as well as the ones that do not, so the four can be replayed through
`CreateStateObject` offline on the 1070 without the game.

---

## 0.25.0 (2026-09-22)

### Shader Model 6.6 resource binding

Unreal compiles its RayQuery shaders at cs_6_6, and 6.6 does not reach a
resource the way 6.5 does:

    cs_6_5   createHandle (57, class, rangeId, index)
    cs_6_6   createHandleFromBinding (217, ResBind, index) -> annotateHandle (216)

The rewriter was built against 6.5 and knew nothing about 217, so every Unreal
RayQuery shader failed the loop isolation check: the handles were invisible to
it, which made them look like caller state the any-hit could not see. That one
gap accounted for 124 of the 157 refusals a real Unreal run produced.

The conversion is 217 -> `createHandleForLib` (160), the same target the 6.5
path already uses, and the `annotateHandle` that follows is left exactly as it
stands. What is genuinely different, and could not be guessed from the 6.5
path, is the global: in the binding form it holds a **handle**, not the
resource, so the overload is named after the handle type and the resource
record bitcasts the global back to the resource type. Read off DXC, see
`phase5/cases/reference/lib_sm66_binding_ref.hlsl`.

**A real Unreal shader now lowers, validates and signs.** `RayTracingDebugMainCS`,
dumped from a running game by 0.23.0's shader dump, goes container in and
signed container out through `dxrw rewrite`, and the Python and the C++ produce
byte-identical text for it.

### The module flags were hardcoded, and happened to be right

The lowering wrote `i64 16` as the module's shader flags. Every shader this
project had ever seen declared `0x2000010`, and the one bit the lowering
removes is the tier 1.1 flag `0x2000000`, so 16 was correct by coincidence.

Unreal's shader declares `0x42000010`. The validator said "Flags must match
usage. Flags declared=16, actual=1073741840", which names the symptom and not
the cause.

The flags are now carried through from the entry point's properties with the
tier 1.1 bit cleared. That reproduces `16` exactly for every existing case, so
nothing else moved by a byte.

### Two divergences the port comparison caught

Both were in the C++ and both were invisible until a shader needed record
constants AND ray flags at once, which nothing did before:

- `@rq_record` was declared after the resource globals rather than before;
- the closest-hit read the record before the index fields rather than after,
  and the `rayFlags` declare came after the world-to-object trio rather than
  before.

Neither changes behaviour. Both would have made every later diff noisy, which
is exactly what byte-identity exists to prevent.

### The independent case earned its keep again

`phase5/cases/rayquery_sm66.hlsl` is the `indep` shader at cs_6_6, so it
converts a handle in the raygen AND recreates one in the generated any-hit. It
failed on its first run, in a way the Unreal shader never could: LLVM prints an
all-zero `ResBind` as `zeroinitializer` instead of writing the fields out, and
nothing Unreal bound sat at SRV t0 space0. Fixed in both implementations.

### Still refused, and now named honestly

A resource array reached through a 6.6 binding and indexed dynamically. The
6.5 path supports exactly that, through a getelementptr on the array global.
The 6.6 form is refused only because the shape of an ARRAY global in the
binding form has not been measured off DXC, and guessing it is how a lowering
goes silently wrong.

### Tests

23 render cases and 4 gates in `run_dispatch_test.ps1`, 13 render cases and 15
refusal checks in `run_rewriter_test.ps1`. All bit-exact against WARP, all
byte-identical between the Python and the C++.

---
## 0.24.0 (2026-09-22)

### The dump needed a checkbox

0.23.0 added shader dumping, and the next run had it off, because turning it on
meant hand-editing a line into an `.ini`. A diagnostic that needs a manual step
is a diagnostic that does not run.

It is now a checkbox in the setup tool's Debug options, beside the nowrap
switch: **Save shaders the shim could not translate**. It writes
`dump = refused-shaders`, a relative path, so the folder lands beside the game
whatever the `.ini` is later copied to.

### Where the remaining refusals stand

Two of the four assembler causes are gone. What 0.23.0 measured on Unreal:

| count | reason |
|---|---|
| 118 | loop body reads values defined outside it |
| 33 | 2 concurrent RayQuery objects |
| 6 | unused `rq_cbv0` |
| 1 | assembler, undefined value |

The isolation ones now list real values rather than block labels, so they are
genuine caller locals, not the phi-predecessor bug 0.21.0 fixed.

**Two attempts to reproduce the unused-`rq_cbv0` refusal locally both failed.**
A cbuffer read only inside the Proceed loop lowers and signs, because the
generated hit shader rebuilds the handle and keeps it used. A cbuffer declared
and never read is eliminated by DXC before the rewriter sees it. Recorded
because a failed reproduction is a result: whatever produces it is not either of
the obvious shapes, and guessing further without the actual IR would be
guessing.

### Verified

22 render cases and 4 gates on the dispatch path, 12 render cases and 15
analysis and lowering checks on the rewriter path.

---

## 0.23.0 (2026-09-22)

### Stop guessing at the last refusal

`dump` in the `.ini`, or `DXR_TIER11_DUMP`, writes every refused shader to a
folder as a `.dxil` container with a `.txt` beside it saying why. Off by
default, capped at 64 files.

The point is the round trip: `dxrw rewrite` takes one of those containers and
**reproduces the same refusal offline**, where it can be disassembled and read.
Verified end to end on a known refusal, message for message.

This exists because the last refusal of any size cannot be settled from a log
line. "2 concurrent RayQuery objects in LumenScreenProbeGatherHardwareRayTracingCS"
says what the check decided, not whether it was right, and the check counts
`allocateRayQuery` CALLS rather than whether two queries are ever live at once.
Two queries used one after the other are refused identically. Deciding that
needs the actual DXIL, and the only place it exists is inside the game's
process.

It is the same reasoning as every measurement in this project: prefer the
artefact to the hypothesis. Thirty-three shaders refused for a reason nobody
has read is thirty-three guesses.

### Verified

22 render cases and 4 gates on the dispatch path, 12 render cases and 15
analysis and lowering checks on the rewriter path, the C++ byte-identical to the
Python on every one.

---

## 0.22.0 (2026-09-22)

### The entry block has no label, and a phi can still name it

The last of the assembler failures, and the oldest known defect in the project:

    use of undefined value '%bb0'

An `if` with no `else`, straight out of the entry block, makes the merge
block's phi name the entry as an incoming predecessor:

    %11 = phi float [ 5.000000e-01, %9 ], [ 0.000000e+00, %0 ]

DXC gives the entry block no label, because nothing can branch to it, so
normalisation had nothing to rename. `%0` became `%bb0`, nothing defined it,
and the assembler said so.

The normaliser now adds a label for the entry block **when, and only when, the
function turns out to reference it**. That is legal: an entry block may be
named, it just cannot be branched to. Emitting it only on demand keeps every
module that never needed one byte-for-byte unchanged.

Fixing that exposed a second, smaller thing: both module parsers always created
an implicit entry block, so a labelled first block became a *second* block and
the entry came out empty. A labelled first block is now taken as the entry.

### Why it survived the whole of Phase 5

**Every case in this project opened with `if (tid.x >= width) return;`.** That
guard puts a block between the entry and everything else, so the entry is never
a phi predecessor. One shared habit across every test, hiding one bug, for
about as long as the project has existed.

It is the same shape as the assumption the independent shader found earlier:
a suite made only of cases written to demonstrate a lowering shares whatever
its author took for granted.

`rayquery_entryphi.hlsl` has no such guard and an `if` with no `else`. 8128
hits, bit-exact against WARP.

### Verified

22 render cases and 4 gates on the dispatch path, 12 render cases and 15
analysis and lowering checks on the rewriter path, the C++ byte-identical to the
Python on every one, and the Phase 4 probe unchanged.

---

## 0.21.0 (2026-09-22)

### Two bugs that only a real engine's control flow exposes

0.20.0 closed the runtime ray flags, and the next Unreal run brought loop
isolation straight back, 118 of them, reporting this:

    Proceed loop body reads values defined outside it (%bb1, %bb2, %v33, %v35)

`%bb1` is a **block label**, not a value. A phi writes its predecessors as
`[ %val, %bb12 ]`, with no `label` keyword to mark them, so the operand scan
counted the predecessor BLOCKS as value reads. Unreal's loop bodies are full of
phis, so the check refused them for reading their own blocks.

The bug was invisible for a version, because those same shaders were being
refused earlier for computing their ray flags at runtime. **Closing one refusal
is what exposed the next**, which has now happened four versions running.

The second bug was underneath it. With the phi handling fixed, the shader
lowered and the assembler said:

    Metadata id is already used
    !17 = !{i32 1, !16, !16}

A `[branch]` or `[loop]` hint makes DXC emit
`!16 = distinct !{!16, "dx.controlflow.hints", i32 1}`, and the metadata scan
matched `!N = !{...}` but **not** `= distinct !{...}`. So that id was invisible,
`max(md)+1` started too low, and the fresh-id counter handed out an id the
module already used. Unreal uses those hints constantly.

Both fixed in both implementations, byte-identical.

### The test

`rayquery_phi.hlsl` has real control flow in the loop body, with `[branch]` to
stop DXC flattening it into a `select` Ã¢â‚¬â€ which would produce no phi and test
nothing. That one shader carries both bugs: the phi and the `distinct` node
beside it. 10618 hits, bit-exact against WARP.

### Verified

21 render cases and 4 gates on the dispatch path, 12 render cases and 15
analysis and lowering checks on the rewriter path, the C++ byte-identical to the
Python on every one, and the Phase 4 probe unchanged.

---

## 0.20.0 (2026-09-22)

### Ray flags computed at runtime

0.19.0 closed loop isolation and RayFlags, and the next Unreal run refused 118
shaders on a refusal **this project had added one version earlier**:

    TraceRayInline is given ray flags computed at runtime

That refusal was the right answer to a real bug. `_imm` returns None for a
non-immediate and `(dyn_flags or 0)` had been folding it to 0, so a shader
computing its flags at runtime traced with the WRONG flags and nothing said so.
Refusing beat rendering wrong.

But it was the wrong answer to the question. **`dx.op.traceRay` takes RayFlags
as an ordinary `i32` operand, not an immediate.** Measured, not assumed:
`phase5/cases/reference/lib_dynflags_ref.hlsl` passes a cbuffer value to
`TraceRay` and DXC emits `i32 %7` and signs the container. There was never
anything to fold.

The operand is now passed through, OR'd with the template's flags because
`RayQuery<FLAGS>` means both apply and `TraceRay` takes only one operand:

    %rq.flags = or i32 %v34, 2
    call void @dx.op.traceRay...(i32 157, %dx.types.Handle %v2, i32 %rq.flags, ...)

**What deliberately did NOT change is the classification.** `RayFlags()` on the
query still reports only the statically known bits, which is the honest answer
for deciding whether traversal is provably fixed-function. A query with no
Proceed loop and no `FORCE_OPAQUE` template is still refused, because a runtime
value cannot prove it.

`rayquery_dynflags.hlsl` is the static case with the flags made runtime.
Identical expected answer, 0x202, reached differently: dropping the operand
loses the runtime half and reports 0x002. Bit-exact against WARP, 14450 hits.

### Verified

20 render cases and 4 gates on the dispatch path, 12 render cases and 15
analysis and lowering checks on the rewriter path, the C++ byte-identical to the
Python on every one.

---

## 0.19.0 (2026-09-22)

### Loop isolation, and the primitive underneath it that was wrong

Unreal refused 59 shaders with "Proceed loop body reads values defined outside
it". That is the ordinary shape of a real alpha test: read the thresholds once,
compare against them per candidate.

The refusal was right in principle and wrong here, the same way it was once
wrong about resource handles. The any-hit shader cannot see the raygen's
LOCALS, but some values are not caller state at all, they are facts it can work
out for itself:

    a cbuffer read      bound by the GLOBAL root signature, same bytes for
                        every invocation of the dispatch
    the ray index       DispatchRaysIndex() in the any-hit is the SAME ray
    arithmetic on those pure, so recomputing gives the same answer

So the generated hit shader rebuilds the chain at its top rather than refusing.
`_recomputable` is a fixpoint over a short whitelist, and **what is not on it is
the point**: no loads, because a UAV the raygen wrote would read back
differently; no phis, because a phi depends on which path the raygen took; no
integer division, because recomputing hoists it and division by zero is
undefined; no other `dx.op`, the same rule the opcode whitelist follows.

### The primitive

`Instr.uses()` decodes **call arguments and phi incomings only**. A value
reaching the loop body through ordinary arithmetic, `fcmp float %bary,
%thresh`, was invisible to it. So the isolation check never saw those values,
the generated hit shader referenced ones it never defined, and the ASSEMBLER
reported it as "use of undefined value" Ã¢â‚¬â€ loud, but nowhere near the cause.

That is almost certainly what the 6 assembler failures in Unreal's log were.

There is now a complete operand scan. Types are told from values by asking the
module rather than guessing: a name is a type exactly when the module declares
`%name = type`. Guessing on the shape of the name does not work, because
`%rq.pl` and `%dx.types.Handle` look alike.

### Three things the work caught

- **The scan found values the old one missed, and the check then refused them
  correctly.** The new test slipped past the old check and failed at the
  assembler, which is how the primitive's gap surfaced at all.
- **The chain walked back into the loop.** A value used in the body and also
  defined there was rebuilt in the prologue as well, a duplicate definition.
  The closure now skips what the body defines for itself.
- **Two regexes were silently mangled to nonsense.** `` became a literal
  backspace and the typedef scan matched nothing, so every type looked like a
  value and the whole exemption came back empty. It reported as a plain
  refusal, with no hint that the detector was broken.

### The boundary is tested, not just the feature

`param` in the dispatch suite proves the exemption works, with a cbuffer
threshold and a ray-index value crossing into the loop, 4064 hits bit-exact
against WARP. `refuse_uav_in_loop` in the refusal suite proves it **stops**: a
UAV read used inside the loop is still refused, message for message in both
implementations. An exemption is exactly the kind of thing that widens quietly.

### Verified

19 render cases and 4 gates on the dispatch path, 12 render cases and 15
analysis and lowering checks on the rewriter path, the C++ byte-identical to the
Python on every one, and the Phase 4 probe unchanged.

---

## 0.18.0 (2026-09-22)

### RayFlags, and a silent wrongness it exposed

With GeometryIndex closed, Unreal's next run refused 59 shaders on opcode
**195, `RayFlags`** alone. It had been 1 refusal before; those shaders now get
past GeometryIndex and hit this instead. Largest single remaining bucket, and
the cheapest to close.

**Two places, two different routes**, which is why the test reads it twice:

    inside the loop    dx.op.rayFlags (144), legal in an any-hit and an
                       intersection shader
    outside the loop   the raygen, where that intrinsic is NOT legal. The value
                       is exactly what the lowering hands TraceRay, so it folds
                       to a constant

A lowering that used the constant in both places would pass a test that read it
in only one.

`phase5/cases/rayquery_flags.hlsl` makes the flags a **union** of the template
argument and the `TraceRayInline` argument, `0x002 | 0x200 = 0x202`, so dropping
either half is visible, and the loop read gates the commit so a wrong value
there empties the image. Measured on the 1070: `RayFlags = 514 (0x202)` on
14450 hits, bit-exact against WARP.

**The first version of that test could not have failed.** It used
`CULL_BACK_FACING_TRIANGLES`, which culled the only triangle in the scene, and
both sides reported 0 hits.

### And the bug underneath it

Reading the flags turned up that the lowering had been **silently trusting them
to be a compile-time constant**. `_imm` returns `None` for anything else and
`(dyn_flags or 0)` turned that into 0, so a shader computing its ray flags at
runtime would have traced with the WRONG flags and nothing would have said so.

That is precisely the failure this project refuses to ship, and Unreal is
exactly where it would bite. It is now a refusal with the offending operand in
the message, in both implementations.

### Verified

18 render cases and 4 gates on the dispatch path, 12 render cases plus 14
analysis and lowering checks on the rewriter path with the C++ byte-identical to
the Python on every one.

---

## 0.17.0 (2026-09-22)

### GeometryIndex, the accessor this project called impossible

A real Unreal 5.8 run refused 158 shaders, and 120 of them were four accessors:

| opcode | accessor | refusals |
|---|---|---|
| 203 | `CandidateGeometryIndex` | 105 |
| 214 | `CandidateInstanceContributionToHitGroupIndex` | 12 |
| 209 | `CommittedGeometryIndex` | 3 |
| 215 | `CommittedInstanceContributionToHitGroupIndex` | 0 here |

All four now work, bit-exact against WARP on the GTX 1070.

**The reason they were impossible was true and is now obsolete.**
`GeometryIndex()` in a DXR 1.0 hit shader is ITSELF a Tier 1.1 feature: such a
library sets shader flag 0x2000000 and `CreateStateObject` on the 1070 returns
`E_INVALIDARG`. HLSL exposes no hit-shader intrinsic for the contribution at
all. Both reasons only hold **while the application owns the shader table**.
The shim builds it, so each hit group record carries the two numbers as local
root signature root constants and the hit shader reads them back.

With `MultiplierForGeometryContributionToShaderIndex` at 1 a hit lands on record
`InstanceContribution + GeometryIndex`, and the shim knows both numbers for
every record it writes.

**The gate, measured before any of it was built: SFI0 = 0x0.**
`phase5/cases/reference/lib_localroot_ref.hlsl` reads both values from
`cbuffer ... : register(b0, space1)` and the container carries no feature flag.
That is the whole difference from the intrinsic. Not optional to check: this
project has already been caught once by an accessor that looked ordinary and
was Tier 1.1.

The IR shape turned out to be machinery the rewriter already had: a global of a
named type, `createHandleForLib` (160), then `cbufferLoadLegacy` (59), which is
the same synthesis it does for `@rq_uav0`.

`NO_LOWERING` in `rayquery.py` is now **empty**. Its comment stays, because the
next opcode with no lowering will want somewhere to say so.

### The test had to be built before the feature

Every scene in this project had one geometry per structure, so every correct
answer for `GeometryIndex` was 0 and a lowering that dropped it entirely would
have passed. `--geom` builds one BLAS with four geometries, a quad per
quadrant. On WARP each value appears 4624 times.

**The candidate values gate the commit rather than escaping the loop.** The
first shape tried kept the candidate index in a local and read it after the
`Proceed` loop, and the rewriter refused it, correctly: that is caller state the
any-hit cannot return. Making it decide something inside the loop is both legal
and far stronger. `geometry + contribution != 3` commits, so the missing
quadrant is geometry 3 without `--contrib` and geometry 1 with it. **The gap
moves**, so neither accessor can be a constant. Measured on hardware: 0,1,2
present in one run and 0,2,3 in the other, and the committed contribution reads
0 and 2 across 13872 hits.

### Three bugs the work caught, all by testing rather than reading

- **The `needsRecordConstants` flag was set on one branch only.** Candidate ops
  and committed ops are collected separately, so a check inside either sees half
  of them. It silently missed every `CandidateGeometryIndex` in the file.
- **The payload field list stopped at 9**, so the raygen read `%rq.pl10` with
  nothing defining it. The assembler named it exactly.
- **A refusal test's premise stopped being true.** `test_reject.py` asserted
  that `CommittedGeometryIndex` must be refused, and the suite failed the moment
  it started lowering. That is the third time here a test encoded a fact about
  the world and the fact moved. The case is kept and flipped to an acceptance,
  so the refusal cannot creep back.

### Also

- **The pipeline stream form is covered end to end.** `--stream` creates the
  same shader through `CreatePipelineState`, root signature first, as an engine
  lays it out.
- **Per-record constants come from the instance data**, with the table sized by
  `max(contribution + geometryCount)` rather than `maxContribution + 1`. Two
  instances putting different `(contribution, geometry)` pairs on one record are
  **refused**, because one record answers once. It does not arise in the usual
  layout, where contributions are a running sum of geometry counts precisely so
  records do not collide.
- The payload grew 88 to 92 bytes. `kPayloadBytes` moves together in
  `lower.py`, `rq_lower.cpp`, `rq_pipeline.cpp` and the harness, or
  `CreateStateObject` fails.

### A note about the transparency check

`run_proxy_test.ps1` reported 14381 of 14400 pixels differing, twice, which
looked like a regression in a path the change could not reach. It was the
capture: both bad runs had grabbed 2 and 5 frames instead of 8, and three
consecutive runs at 8 frames all reported 0. **The frame count is the
reliability signal for that oracle**, and a run that captured fewer than 8
should not be believed either way.

### Verified

17 render cases and 4 gates on the dispatch path, 12 render cases plus 14
analysis and lowering checks on the rewriter path with the C++ still
byte-identical to the Python on every one, the Phase 4 probe at
14450 + 2312 + 48774 = 65536, and `D3D12RaytracingHelloWorld` 0 of 14400 pixels
different.

---

## 0.16.0 (2026-09-22)

### Unreal was refusing Pascal by device id, after accepting the tier

The first Unreal Engine 5.8 run that reached the shim produced a clean log and
nothing else: the tier was reported, Unreal read it, and then in sixteen
minutes across two sessions not one acceleration structure was built, no state
object was created and no RayQuery shader arrived.

The reason is five lines of stock engine code, verified in UE 5.7.4 at
`Engine/Source/Runtime/D3D12RHI/Private/Windows/WindowsD3D12Device.cpp`:

```cpp
static bool IsRayTracingEmulated(uint32 DeviceId)
{ ... 0x1B81, // "NVIDIA GeForce GTX 1070" ... }

if (GRHISupportsRayTracing && IsRayTracingEmulated(AdapterDesc.DeviceId))
{
    DisableRayTracingSupport();
    UE_LOG(..., TEXT("Ray tracing is disabled for NVIDIA cards with the Pascal architecture."));
}
```

**A hardcoded PCI device id denylist, and it runs after the tier check.** So
the shim reports Tier 1.1, Unreal sets `GRHISupportsRayTracing`, and two
function calls later reads the device id and turns everything back off. There
is no cvar, no command line flag and no config that guards it: the
`GAllowEmulatedRayTracing` escape hatch older engine versions had was removed.

Everything else was ruled out first, and each of those is worth keeping:

- **The 1070 passes every hardware gate Unreal has**, measured on the real
  device: feature level 12_1, shader model 6.8, resource binding tier 3, wave
  ops, and 64-bit typed atomics. Atomic64 was the expected blocker and is not
  one.
- **The game ran on the SM6 shader platform.** `Escher_PCD3D_SM6.upipelinecache`
  was written during the run.
- **The one positive signal in the log proved less than it looked.** The
  `CreateCommandSignature(DISPATCH_RAYS)` line is keyed off
  `GRHISupportsRayTracingDispatchIndirect`, which comes from the tier alone. It
  showed the tier was believed, not that ray tracing was on.

### The answer is a second proxy, and it lies about exactly one field

`dxgi.dll`, built by `build_dxgi.bat`. The device id arrives through DXGI, not
D3D12, and Unreal calls `IDXGIAdapter::GetDesc` BEFORE its first
`D3D12CreateDevice`, so there is no moment inside the existing shim early
enough to get in front of it.

**Four patched vtable slots, no wrapper.** Measured first, because this project
has been wrong about vtables before: command queues share an image vtable and
command lists get per-object heap ones. DXGI adapters share, and the vtable
lives in `dxgi.dll`'s image, and `IDXGIAdapter4` is the same object with the
same table, so `GetDesc`, `GetDesc1`, `GetDesc2` and `GetDesc3` are four slots
in one place and cover every adapter from every factory. Nothing is ever
wrapped, so `D3D12CreateDevice` keeps receiving the real object and there is no
unwrapping problem to get wrong.

**What is changed:** `DeviceId`, and only on the cards on Unreal's own list.
Default 0x1F08, an RTX 2060: the lowest-end part with ray tracing hardware, so
nothing assumes more performance than exists, and Turing rather than Ampere
because Unreal carries a separate list of Ampere ids.

**What is not changed, and why each one matters:**

- **The vendor id**, so NVAPI still runs.
- **The description string**, because Windows' own driver lookup keys on it.
  `FWindowsPlatformMisc::GetGPUDriverInfo` takes the description and matches it
  against `EnumDisplayDevices`, so lying there breaks a real lookup and gains
  nothing. The card is still called a GTX 1070 everywhere a person can see it.
- **Every capability answer.** Unreal asks NVAPI for shader execution
  reordering, cluster operations, 64-bit atomics and the driver version, and
  every one of those goes to the real device. Shader execution reordering
  correctly reports unsupported.

That last point is the whole design. Unreal never asks the hardware what it is,
only what it can do, and those two questions have different answers here. This
removes a gate keyed on a name; it claims no capability. Same principle as the
rest of the project, which never implements ray tracing and only translates
API shapes.

**Self-tested on install, and rolled back as a unit if the test fails.** The
four slot indices are written out as an enum rather than as magic numbers, but
what makes them safe is that all four are called on a real denied adapter and
checked, along with the fields that must NOT have moved. Any failure restores
every slot and logs that nothing was changed.

`spoof = 0` or `DXR_TIER11_SPOOF=0` turns it off; `spoofid` picks a different
id. **Sensitivity checked both ways**: with the spoof off the adapter reports
0x1B81 again, and with `spoofid = 0x1E04` it reports that instead.

### And then Unreal turned ray tracing on, and found the real gap

With the spoof in, the first run got much further and crashed:

    LowLevelFatalError [PipelineStateCache.cpp] [Line: 730] Shader compilation failures are Fatal.

The shim log for that run is the result, not the crash. Unreal built **8
bottom-level acceleration structures**, created **208 DXR state objects**, all
`hr=0x00000000`, and one `AddToStateObject` was emulated successfully, 201 + 13
into 213 subobjects. A real shipping Unreal 5.8 title doing hardware ray
tracing on a GTX 1070.

And not one line saying a RayQuery shader had arrived.

**`CreatePipelineState`, the pipeline stream form, was not merely failing to
substitute. It was not even detecting.** The walker read a subobject, and if it
was not a shader it gave up:

```cpp
} else {
    // Not a shader, and its size is not knowable from here.
    return;
}
```

A real engine's compute stream puts `ROOT_SIGNATURE` first. So the walk ended
before it ever reached the `CS`, every single time, and every RayQuery compute
shader in a real game went to the Tier 1.0 driver unmodified. The driver
rejected them, and Unreal treats a failed compute PSO as fatal. Line 730 in 5.8
is the compute site; 5.7.4 has the same two `UE_LOG(Fatal)` calls at 584 and
602, a consistent +128 drift.

`proxy/pso_stream.{h,cpp}` walks the whole stream properly and
`CreatePipelineState` now gets the same substitution `CreateComputePipelineState`
has always had. The size of a subobject IS knowable: it is fixed per type.

**The walker was wrong on its first run, and the test caught it.** A subobject
is `alignas(void*) { TYPE tag; Inner payload; }`, so the payload sits at the
natural alignment of `Inner`, not at a fixed offset:

    Inner = ID3D12RootSignature*   tag(4) pad(4) ptr(8)   payload at 8, 16 bytes
    Inner = UINT                   tag(4) uint(4)         payload at 4,  8 bytes

A fixed offset of 8 desynchronises on the first `NODE_MASK` and reads every
byte after it as something it is not. It reported stopping at subobject type
919831536, which is a fragment of a pointer. The sizes now come from
`alignof(T)` and `sizeof(T)` so the compiler owns the answer rather than a
hand-kept table.

**A new suite case, `stream`**, runs the same shader through
`CreatePipelineState` with the root signature first, exactly as an engine lays
it out. 14450 hits, bit-exact against WARP. Without it this substitution would
have been written, shipped and never executed once, which is how the original
defect survived in the first place: the struct form was the only thing the
suite had ever used.

### A bug this found, which would have hidden the whole feature

`dxgi.dll` was demonstrably loaded, from the right directory, and logged
nothing at all. **`fopen_s` and `_wfopen_s` open EXCLUSIVELY.** `d3d12.dll`
opened the log first, so the second DLL's open failed, its fallback failed for
the same reason, and it went silent. A component that is silent looks exactly
like a component that never ran. Both now use `_wfsopen` with `_SH_DENYNO`, and
the logging moved into `proxy/proxy_log.cpp`, shared by both DLLs, which is
what made one log readable as one run.

### Also

The shim's own `d3d12.dll` and the new `dxgi.dll` both carry version resources
now, the setup tool installs and removes `dxgi.dll` alongside the shim and
lists it in the versions panel, and the release zip carries both.

### Verified

Full regression with BOTH proxies in the folder: **15** render cases and 4
gates on the dispatch path, the Phase 4 probe at 14450 + 2312 + 48774 = 65536,
and `D3D12RaytracingHelloWorld` 0 of 14400 pixels different, which is the case
that exercises DXGI and a real swapchain.

---

## 0.15.0 (2026-09-22)

### A log that can be read by whoever it happened to

Version 0.14.0 was diagnosed from a log somebody sent in, and doing that
exposed how little the log said about its own circumstances. It did not say
when anything happened, where one run ended and the next began, or which copies
of anybody else's DLLs were in play. Three changes, all of them about the
report rather than about the shim.

**Every line is timestamped**, in local time, because the person reading it
knows when their game stuttered in local time and not in UTC.

**Each run is bracketed by a marker** naming the executable and its process id:

    2026-09-22 10:20:00.499 [dxr-tier-11-proxy-log] ======== start: UnrealEditor.exe (pid 4872), shim 0.15.0 ========
    ...
    2026-09-22 10:24:31.002 [dxr-tier-11-proxy-log] ========= end: UnrealEditor.exe (pid 4872) =========

The log is appended to across runs on purpose, so a crash leaves its evidence
rather than being overwritten by the next launch. That only works if the
boundary is visible. **A MISSING end marker is itself the finding**: it means
the process never unloaded us, which is what a crash looks like from in here.

**The versions of the four DLLs that are not ours** are reported once, from the
first device creation:

    DXC:     dxcompiler 1.10.2605.37, dxil 1.10.2605.37
    runtime: D3D12Core.dll 1.619.5.0 (C:\Game\Binaries\Win64\D3D12\D3D12Core.dll)
    runtime: d3d12SDKLayers.dll not loaded, so the debug layer is off, which is normal
    runtime: the real d3d12.dll 6.2.26100.9278 (C:\WINDOWS\system32\d3d12.dll)

Three details that are not incidental:

- **The path is the more useful half.** The same file name arrives from
  System32, from beside the exe, or from an Agility subdirectory, and which one
  it was is exactly the question a differing result raises.
- **Asked by handle, not by name, for the real d3d12.dll.**
  `GetModuleHandleW(L"d3d12.dll")` inside a proxy called `d3d12.dll` answers
  with the proxy.
- **Reported after `D3D12CreateDevice`, not from `DllMain`.** The runtime loads
  `D3D12Core.dll` during device creation, so asking earlier would report "not
  loaded" for an Agility SDK that is about to be used. It also means DXC is
  probed on every run rather than only on runs that reach a RayQuery shader, so
  the log answers "is the rewriter usable at all" either way.

Nothing loads anything to answer the question: `GetModuleHandleW`, never
`LoadLibraryW`. Asking whether `D3D12Core.dll` is present must not be what
causes it to be present.

### The shim now has a version resource

It was the ONE file in the game folder with no version at all, sitting next to
four Microsoft DLLs that all have one, which is exactly backwards: the others
are stable releases and this is the part likely to be an old copy somebody
forgot they installed. `proxy/d3d12_proxy.rc` carries it, generated from the
same `version.h` the log uses, so the file and the log cannot disagree.

The strings deliberately do not imitate Microsoft's `d3d12.dll`. A file
claiming to be the real runtime is the wrong thing to find in a support thread
or an anti-cheat report, so it says what it is, including a `Comments` field
that says what it is not.

### The log can go somewhere else

`log` in the `.ini`, or `DXR_TIER11_LOG` in the environment, with `%TEMP%`
still the default. A folder is accepted as well as a file name and gets the
usual name put inside it.

Three decisions worth stating, because each is a way this could have been
quietly useless:

- **A relative path resolves against the shim's own directory**, not the
  process working directory. A game started from Steam does not run where the
  person setting the path thinks it does.
- **A path that cannot be opened falls back to `%TEMP%` and says so** on the
  log's first line. A silent fallback puts the log somewhere nobody is looking,
  which is worse than not moving it at all.
- **It is read from `DllMain`**, which is the one place this project's own
  config rule says not to read files from. The start marker is the first line
  written and it comes from there, so the destination has to be known by then.
  It is a read of one small text file, the same class of call as the `fopen`
  the log already made from the same place, and nothing else resolves that
  early. The rule and its exception are both written down in `proxy/config.h`.

`.ini` values stopped being lowercased, since a path is not a keyword, and the
file is now written and read as UTF-8 so a user name with an accent in it
survives the trip. A hand-edited ANSI file still works: the decode falls back.

### The setup tool reports the same five

A **Versions in the game folder** panel, read off the files before anything is
launched, which the log cannot do. It looks for the Agility SDK in the `D3D12`
subfolder as well as beside the exe, because `D3D12SDKPath` is how applications
normally ship it.

The two halves answer different questions and both are worth having: the panel
says what is installed, and the log says what the process actually loaded.

**The first version of that panel got the Agility SDK wrong**, and it was wrong
in the way that looks like an answer. It guessed a list of subfolder names,
`D3D12` and `D3D12Core`, and reported "none, the game uses the Windows D3D12"
for a game that ships one in `Binaries\Win64\D3D12\x64`. `D3D12SDKPath` is a
relative path the application chooses, so there is no list to guess. It now
searches three levels down and reports where it found the file, which is the
half that turned out to matter.

The log side was never affected: it asks the loader what is loaded, which is
independent of where it came from.

The panel also carries the log location, with `Browse...` and a `Default`
button, and `Open the log` follows whatever is set there.

### Verified

Full regression unchanged: 14 render cases and 4 gates on the dispatch path, 12
render cases plus 9 refusals on the rewriter path with the C++ still
byte-identical to the Python, the probe at 14450 + 2312 + 48774 = 65536, and
`D3D12RaytracingHelloWorld` 0 of 14400 pixels different at 2137 against a 2152
baseline.

The log redirection was checked on all four of its paths: a folder, an explicit
file name, a relative name, and an unopenable one, which fell back to `%TEMP%`
and complained on the first line. The Agility search was checked against the
real game folder that exposed the bug, which now reports 1.618.5.0 found in
`.\D3D12\x64`.

---

## 0.14.0 (2026-09-22)

### The wrapper covered ID3D12Device7. Unreal asks for Device12.

The first test against a real engine, Unreal Engine 5.8, and the shim was
bypassed almost entirely. Not a RayQuery problem: nothing in the lowering ran,
because nothing ever reached it.

| Implemented | Unreal asked for | What happened |
|---|---|---|
| `ID3D12Device7` | Device8 to Device12 | handed over **unwrapped** |
| `ID3D12GraphicsCommandList6` | CommandList7 to CommandList10 | handed over **unwrapped** |

Once an application holds an unwrapped `ID3D12Device8`, every call on that
pointer goes straight to the driver: `CreateComputePipelineState`,
`CreateStateObject`, `CreateCommandList`, and `CheckFeatureSupport`. The tier
was reported once, to the wrapper, and then the application upgraded its
interface and never asked us anything again. Toggling ray tracing in the editor
did nothing because Unreal was reading the real Tier 1.0 off the real device.

Not one `USES RAYQUERY` line appeared in a whole session, despite detection
being hooked on all three pipeline creation paths.

Both wrappers now go to the SDK ceiling, `ID3D12Device15` and
`ID3D12GraphicsCommandList10`, keeping the existing rule that a level the real
device lacks is refused with `E_NOINTERFACE` rather than answered with a vtable
it cannot honour. `Barrier` and `DispatchGraph` close a queued indirect
dispatch first, as the other work-recording methods do.

**This was a known hole that was measured as harmless and was not.** The
project had already caught `D3D12RaytracingSimpleLighting` asking for
`ID3D12GraphicsCommandList5` and noted that nothing else in the test apps did
that. Everything else in the test apps was a Microsoft sample from 2018.

So the startup log now names the ceiling on every run:

    highest device interface available: ID3D12Device15 (this shim implements up to 15)

A GTX 1070 on a current driver offers Device15, so the gap was eight interface
versions wide.

### Verified

Full regression unchanged: 14 render cases, 4 gates, the probe at
14450 + 2312 + 48774 = 65536, and `D3D12RaytracingHelloWorld` 0 of 14400 pixels
different. The raytest run now logs no passed-through interfaces at all, where
before it was silent only because the harness never asked for one.

---

## 0.13.0 (2026-09-22)

### Renamed everything that read as DirectX 11

`dxr11` parses as "DirectX 11" on sight, which is the opposite of what this
does. The repository was renamed to `pascal-dxr-tier-1.1` for that reason and
the rest had not caught up.

| Was | Is |
|---|---|
| `dxr11.ini` | `dxr-tier-11.ini` |
| `dxr11.example.ini` | `dxr-tier-11.example.ini` |
| `DXR11_TIER11` | `DXR_TIER11` |
| `DXR11_NO_WRAP` | `DXR_TIER11_NOWRAP` |
| `DXR11_DEBUGLAYER` | `DXR_TIER11_DEBUGLAYER` (test harness only) |
| `%TEMP%\dxr11_proxy.log` | `%TEMP%\dxr-tier-11-proxy.log` |

**A clean break, with no compatibility shims for the old names.** None of these
were ever in a published release, so nothing exists to be compatible with.
Accepting both would be carrying a name this project renamed on purpose.

Internal C++ identifiers are deliberately untouched. `Dxr11Device`,
`Dxr11CommandList` and the rest are not user-visible, and renaming them would
be a very large diff for no reader's benefit.

Earlier entries in this file were also left alone. Those releases really did
use the old names, and rewriting the history would make it describe things that
never happened.

### Verified

Three behaviours re-checked by name after the sweep, since a rename that
silently stops reading a setting looks exactly like a working default:
`dxr-tier-11-proxy.log` is written, `DXR_TIER11=0` turns the tier off, and
`tier11 = 0` in `dxr-tier-11.ini` does too.

Full regression unchanged: 14 render cases, 4 gates, 12 rewriter cases
byte-identical on both paths, 14 analysis checks, the probe at
14450 + 2312 + 48774 = 65536, and `D3D12RaytracingHelloWorld` 0 of 14400 pixels
different with the wrapper running.

---

## 0.12.0 (2026-09-22)

### Without DXC the shim now stands aside completely

0.11.0 stopped claiming Tier 1.1 when `dxcompiler.dll` and `dxil.dll` are
missing. This goes further: it stops wrapping the device at all.

Everything the wrapper still handles is a Tier 1.1 feature, `AddToStateObject`,
indirect `DispatchRays`, and the command list and acceleration structure
machinery those need. Reporting Tier 1.0 means an application that reads the
tier it was given never calls any of them, so the wrapper would sit in the path
of every device and command list call waiting for work that cannot arrive.

That is risk with no benefit, and the risk is not theoretical: the wrapper
hooks a queue vtable and wraps every command list.

    standing aside entirely: dxcompiler.dll is not next to the shim ... The
    application gets the real device untouched, which is what it would have had
    with no shim installed at all.

The log survives, because the lines that say what happened come from the proxy
layer rather than from the wrapper.

**The cost:** DXC is now loaded at device creation rather than at the first
RayQuery shader. The lazy loading noted in earlier work is gone when DXC is
present. Two `LoadLibrary` calls at startup, in exchange for doing nothing at
all when it is absent.

### A test had quietly stopped testing anything

`run_proxy_test.ps1` compares a Microsoft sample with and without the shim and
asserts the frames are pixel identical. Its whole purpose is to show the
WRAPPER is transparent.

The sample folders contain no DXC, so after the change above the shim stood
aside there and the comparison became the unmodified path against itself. It
would have passed forever while proving nothing.

The script now copies DXC beside the proxy, and warns loudly if it cannot. Both
samples are verified again with the wrapper actually running.

That is the fourth time in this project a test was found measuring nothing, and
the first where a correct change to the product caused it.

### Renamed

The log prefix is `[dxr-tier-11-proxy-log]`, since `dxr11` reads as DirectX 11.

---

## 0.11.0 (2026-09-22)

### Tier 1.1 is no longer claimed without DXC

Claiming Tier 1.1 is a promise to translate RayQuery, and that promise cannot
be kept without `dxcompiler.dll` and `dxil.dll`. The shim now checks, and
reports the real tier when they are absent.

This was the exact failure the project refuses to ship, and 0.10.0 had
introduced it by making the tier claim the default: copy the DLL on its own,
forget the other two files, and an application is told it may emit RayQuery,
does so, and the driver rejects a shader nobody could rewrite. The application
crashes and the cause is only in a log, after the fact.

Verified both directions in a directory containing nothing but the executable
and `d3d12.dll`:

    [dxr-tier-11-proxy-log] NOT reporting Tier 1.1: dxcompiler.dll is not next to the
    shim ... Tier 1.0 is reported instead, which is honest

then with the two DXC files added, the claim returns. NOT in the automated
suite: it needs a directory without DXC and the test harness compiles its own
shaders with DXC. Verified by hand, and said plainly here rather than implied.

The cost is that DXC now loads at the first feature query rather than at the
first shader. That is the point: better to find out early.

### Renamed

`tools/dxr11-setup.*` is now `tools/dxr-tier-11-setup.*`. "dxr11" reads as
DirectX 11 at a glance, which is the opposite of what this does.

---

## 0.10.0 (2026-09-22)

Makes the thing usable without a terminal. No change to any translation, and
the whole regression is unchanged.

### Tier 1.1 is now ON by default

The opt-in already happened. A proxy DLL only sits beside an executable
because somebody deliberately put it there, and that is the consent. Requiring
a second one, through an environment variable that a launcher never passes on,
mostly produced reports that the shim does nothing.

Turning it off is still one step: delete the DLL, or `tier11 = 0`.

The gate this replaces was worth having during development, where the risk was
a test run silently flipping. It is the wrong default for a release.

### Settings live in a file now

`dxr11.ini`, beside the DLL. A game started from Steam or the Epic launcher
never sees an environment variable you set in a console, so a file is the only
mechanism that works regardless of how something is launched. See
`dxr11.example.ini`.

Environment variables of the same name still work and **take priority**, so a
stray `.ini` can never change what the test scripts measure.

### The log says which DXC produced a shader

    [dxr-tier-11-proxy-log] rewriter using dxcompiler 1.10.2605.37, dxil 1.10.2605.37

The first question about any signing or validation failure is which compiler
was involved, and the log could not answer it. Read from the file version
resource rather than `IDxcVersionInfo`, which reports only major and minor,
because a bug report needs the build number to name a release.

### Verified

The default flip is the part that could have broken something, so the case
that matters is a DXR 1.0 application now being told Tier 1.1 with no
configuration at all. `D3D12RaytracingHelloWorld` still renders 0 of 14400
pixels different at unchanged fps, with the log confirming Tier 1.1 was
reported.

Everything else unchanged: 14 render cases, 12 rewriter cases byte-identical
on both paths, 14 analysis and lowering checks, the probe at
14450 + 2312 + 48774 = 65536.

The gate tests were rewritten rather than deleted. They used to assert the
flip could not happen by accident. They now assert the off switch works, by
environment variable and by file, which is what a bug report will be asked to
try first.

---

## 0.9.0 (2026-09-21)

First tagged release. A `RayQuery` compute shader, unmodified, runs on a GTX
1070 and produces bit-exact output against WARP.

This is a snapshot taken deliberately **before** pointing the shim at a real
engine, so that whatever the engine turns up can be measured against a fixed
point.

### Tier 1.1 features

- **Ray flags** (`SKIP_TRIANGLES`, `SKIP_PROCEDURAL_PRIMITIVES`) need no shim.
  Measured against WARP: the Tier 1.0 driver already honours them.
- **`AddToStateObject`** emulated by stripping `ALLOW_STATE_OBJECT_ADDITIONS`,
  caching the subobjects and rebuilding a whole new state object.
- **Indirect `DispatchRays`** emulated by splitting the command list at the
  dispatch, reading back the argument buffer and issuing real `DispatchRays`
  calls. Binding state survives the split.
- **Inline ray tracing** by rewriting the DXIL into a DXR 1.0 library with
  generated any-hit, intersection, closest-hit and miss shaders.

### Inline ray tracing coverage

- Opaque closest hit, alpha-tested closest hit, shadow/visibility, procedural
  primitives, and a query committing both triangle and procedural hits from one
  `Proceed` loop
- `Abort()`, carried as a payload flag
- 21 of the 25 `RayQuery` accessors Unreal Engine 5.7 uses. The other four have
  no DXR 1.0 equivalent
- Resource arrays at constant, dynamic and non-uniform indices
- Acceleration structure interception, so the shader table is sized and typed
  from the application's own geometry layout rather than assumed

### Verification

All on a GTX 1070, with WARP as the oracle on every run rather than a stored
baseline:

- 14 end-to-end render cases, all bit-exact, plus 2 refusal gates
- 12 rewriter cases, each byte-identical between the Python reference and the
  C++ port, on both the `.ll` and DXIL container paths
- 9 refusals provoked by tests
- Two Microsoft DXR 1.0 samples unchanged through the proxy, one of them
  pixel-identical to its no-proxy baseline

### Known issues

Recorded because they are known, not because they are acceptable:

- **A `RayQuery` shader with no early-out bounds check fails to lower.** The
  entry block becomes a phi predecessor and normalization leaves a dangling
  label reference. It fails at the assembler with a message that names nothing
  relevant. Every shader in the test suite happens to open with a bounds check,
  which is why this was not caught earlier.
- **`CreatePipelineState`** (the pipeline stream form) detects `RayQuery` but
  forwards it instead of lowering it. Only `CreateComputePipelineState` gets
  the substitution.
- **`createHandleFromHeap`** is documented as refused and is not. A bindless
  SM 6.6 shader is accepted and fails later for the reason above.
- **More than one `RayQuery` object per entry point is refused**, including
  plainly sequential ones. Primary plus shadow in a single compute shader is a
  common real shape.
- **No real application has run through this yet.** Unreal Engine coverage is a
  source survey, not an execution test, and the survey found Epic using all
  four of the accessors that cannot be lowered.

### Notes

The tier flip stays opt-in behind `DXR11_TIER11=1`. Reporting Tier 1.1
entitles an application to emit `RayQuery`, and a shim that claims 1.1 and then
fails is worse than one that claims 1.0.
