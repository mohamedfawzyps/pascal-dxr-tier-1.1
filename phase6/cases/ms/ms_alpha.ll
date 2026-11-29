;
; Note: shader requires additional functionality:
;       Raytracing tier 1.1 features
;
;
; Input signature:
;
; Name                 Index   Mask Register SysValue  Format   Used
; -------------------- ----- ------ -------- -------- ------- ------
; no parameters
;
; Output signature:
;
; Name                 Index   Mask Register SysValue  Format   Used
; -------------------- ----- ------ -------- -------- ------- ------
; SV_Position              0   xyzw        0      POS   float   xyzw
; TEXCOORD                 0   xyzw        1     NONE   float   xyzw
;
; shader hash: 408eb343efecee1fa5402be37dc2bc1c
;
; Pipeline Runtime Information: 
;
;PSVRuntimeInfo:
; Mesh Shader
; MeshOutputTopology=triangle
; NumThreads=(4,1,1)
; NumBytesGroupSharedMemory: 0
; MinimumExpectedWaveLaneCount: 0
; MaximumExpectedWaveLaneCount: 4294967295
; UsesViewID: false
; SigInputElements: 0
; SigOutputElements: 2
; SigPatchConstOrPrimElements: 0
; SigInputVectors: 0
; SigOutputVectors[0]: 2
; SigOutputVectors[1]: 0
; SigOutputVectors[2]: 0
; SigOutputVectors[3]: 0
; EntryFunctionName: main
;
;
; Vertex Output signature:
;
; Name                 Index             InterpMode DynIdx
; -------------------- ----- ---------------------- ------
; SV_Position              0          noperspective       
; TEXCOORD                 0                 linear       
;
; Buffer Definitions:
;
;
; Resource Bindings:
;
; Name                                 Type  Format         Dim      ID      HLSL Bind  Count
; ------------------------------ ---------- ------- ----------- ------- -------------- ------
; scene                             texture     i32         ras      T0             t0     1
;
;
; ViewId state:
;
; Number of inputs: 0, outputs: 8, primitive outputs: 0
; Outputs dependent on ViewId: {  }
; Primitive Outputs dependent on ViewId: {  }
; Inputs contributing to computation of Outputs:
; Inputs contributing to computation of Primitive Outputs:
;
target datalayout = "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64"
target triple = "dxil-ms-dx"

%dx.types.Handle = type { i8* }
%struct.RaytracingAccelerationStructure = type { i32 }

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 0, i32 0, i32 0, i1 false)  ; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)
  %2 = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)
  %3 = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)
  %4 = call i32 @dx.op.threadIdInGroup.i32(i32 95, i32 0)  ; ThreadIdInGroup(component)
  call void @dx.op.setMeshOutputCounts(i32 168, i32 4, i32 2)  ; SetMeshOutputCounts(numVertices,numPrimitives)
  %5 = and i32 %4, 1
  %6 = add i32 %5, %2
  %7 = uitofp i32 %6 to float
  %8 = lshr i32 %4, 1
  %9 = add i32 %8, %3
  %10 = uitofp i32 %9 to float
  %11 = fmul fast float %7, 0x3FBCCCCCC0000000
  %12 = fmul fast float %10, 0x3FBCCCCCC0000000
  %13 = fadd fast float %11, 0xBFECCCCCC0000000
  %14 = fadd fast float %12, 0xBFECCCCCC0000000
  %15 = fmul fast float %7, 0x3FC70A3D60000000
  %16 = uitofp i32 %4 to float
  %17 = fmul fast float %16, 0x3FA99999A0000000
  %18 = fadd fast float %17, 0xBFF70A3D60000000
  %19 = fadd fast float %18, %15
  %20 = fmul fast float %10, 0x3FC70A3D60000000
  %21 = fadd fast float %20, 0xBFF70A3D60000000
  %22 = call i32 @dx.op.allocateRayQuery(i32 178, i32 2)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %22, %dx.types.Handle %1, i32 0, i32 255, float %19, float %21, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %23 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %22)  ; RayQuery_Proceed(rayQueryHandle)
  br i1 %23, label %24, label %36

; <label>:24                                      ; preds = %0
  br label %25

; <label>:25                                      ; preds = %33, %24
  %26 = call float @dx.op.rayQuery_StateVector.f32(i32 193, i32 %22, i8 0)  ; RayQuery_CandidateTriangleBarycentrics(rayQueryHandle,component)
  %27 = and i32 %2, 3
  %28 = uitofp i32 %27 to float
  %29 = fmul fast float %28, 0x3FB99999A0000000
  %30 = fadd fast float %29, 0x3FC99999A0000000
  %31 = fcmp fast ogt float %26, %30
  br i1 %31, label %32, label %33

; <label>:32                                      ; preds = %25
  call void @dx.op.rayQuery_CommitNonOpaqueTriangleHit(i32 182, i32 %22)  ; RayQuery_CommitNonOpaqueTriangleHit(rayQueryHandle)
  br label %33

; <label>:33                                      ; preds = %32, %25
  %34 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %22)  ; RayQuery_Proceed(rayQueryHandle)
  br i1 %34, label %25, label %35

; <label>:35                                      ; preds = %33
  br label %36

; <label>:36                                      ; preds = %35, %0
  %37 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %22)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %38 = icmp eq i32 %37, 1
  br i1 %38, label %39, label %41

; <label>:39                                      ; preds = %36
  %40 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %22)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %41

; <label>:41                                      ; preds = %39, %36
  %42 = phi float [ %40, %39 ], [ -1.000000e+00, %36 ]
  br i1 %38, label %43, label %45

; <label>:43                                      ; preds = %41
  %44 = call float @dx.op.rayQuery_StateVector.f32(i32 194, i32 %22, i8 0)  ; RayQuery_CommittedTriangleBarycentrics(rayQueryHandle,component)
  br label %45

; <label>:45                                      ; preds = %43, %41
  %46 = phi float [ %44, %43 ], [ 0.000000e+00, %41 ]
  br i1 %38, label %47, label %49

; <label>:47                                      ; preds = %45
  %48 = call float @dx.op.rayQuery_StateVector.f32(i32 194, i32 %22, i8 1)  ; RayQuery_CommittedTriangleBarycentrics(rayQueryHandle,component)
  br label %49

; <label>:49                                      ; preds = %47, %45
  %50 = phi float [ %48, %47 ], [ 0.000000e+00, %45 ]
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %13, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %14, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float 5.000000e-01, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %42, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %46, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %50, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %16, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %51 = icmp ult i32 %4, 2
  br i1 %51, label %52, label %57

; <label>:52                                      ; preds = %49
  %53 = icmp eq i32 %4, 0
  %54 = zext i1 %53 to i32
  %55 = xor i32 %54, 1
  %56 = select i1 %53, i32 1, i32 3
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %55, i32 %56, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  br label %57

; <label>:57                                      ; preds = %52, %49
  ret void
}

; Function Attrs: nounwind
declare void @dx.op.emitIndices(i32, i32, i32, i32, i32) #0

; Function Attrs: nounwind readnone
declare i32 @dx.op.threadIdInGroup.i32(i32, i32) #1

; Function Attrs: nounwind readnone
declare i32 @dx.op.groupId.i32(i32, i32) #1

; Function Attrs: nounwind
declare void @dx.op.storeVertexOutput.f32(i32, i32, i32, i8, float, i32) #0

; Function Attrs: nounwind
declare void @dx.op.setMeshOutputCounts(i32, i32, i32) #0

; Function Attrs: nounwind
declare i32 @dx.op.allocateRayQuery(i32, i32) #0

; Function Attrs: nounwind
declare void @dx.op.rayQuery_TraceRayInline(i32, i32, %dx.types.Handle, i32, i32, float, float, float, float, float, float, float, float) #0

; Function Attrs: nounwind readonly
declare float @dx.op.rayQuery_StateVector.f32(i32, i32, i8) #2

; Function Attrs: nounwind readonly
declare float @dx.op.rayQuery_StateScalar.f32(i32, i32) #2

; Function Attrs: nounwind readonly
declare i32 @dx.op.rayQuery_StateScalar.i32(i32, i32) #2

; Function Attrs: nounwind
declare void @dx.op.rayQuery_CommitNonOpaqueTriangleHit(i32, i32) #0

; Function Attrs: nounwind
declare i1 @dx.op.rayQuery_Proceed.i1(i32, i32) #0

; Function Attrs: nounwind readonly
declare %dx.types.Handle @dx.op.createHandle(i32, i8, i32, i32, i1) #2

attributes #0 = { nounwind }
attributes #1 = { nounwind readnone }
attributes #2 = { nounwind readonly }

!llvm.ident = !{!0}
!dx.version = !{!1}
!dx.valver = !{!2}
!dx.shaderModel = !{!3}
!dx.resources = !{!4}
!dx.viewIdState = !{!8}
!dx.entryPoints = !{!9}

!0 = !{!"dxcoob 1.10.2605.37 (c4d8f4f99)"}
!1 = !{i32 1, i32 5}
!2 = !{i32 1, i32 10}
!3 = !{!"ms", i32 6, i32 5}
!4 = !{!5, null, null, null}
!5 = !{!6}
!6 = !{i32 0, %struct.RaytracingAccelerationStructure* undef, !"", i32 0, i32 0, i32 1, i32 16, i32 0, !7}
!7 = !{i32 0, i32 4}
!8 = !{[3 x i32] [i32 0, i32 8, i32 0]}
!9 = !{void ()* @main, !"main", !10, !4, !16}
!10 = !{null, !11, null}
!11 = !{!12, !15}
!12 = !{i32 0, !"SV_Position", i8 9, i8 3, !13, i8 4, i32 1, i8 4, i32 0, i8 0, !14}
!13 = !{i32 0}
!14 = !{i32 3, i32 15}
!15 = !{i32 1, !"TEXCOORD", i8 9, i8 0, !13, i8 2, i32 1, i8 4, i32 1, i8 0, !14}
!16 = !{i32 0, i64 33554432, i32 9, !17}
!17 = !{!18, i32 4, i32 2, i32 2, i32 0}
!18 = !{i32 4, i32 1, i32 1}
