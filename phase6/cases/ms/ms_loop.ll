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
; shader hash: bcb1bcea2097845d7ab69d09268ca3ed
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
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %13, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %14, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float 5.000000e-01, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %15 = add i32 %3, %2
  %16 = add i32 %15, %4
  %17 = urem i32 %16, 3
  %18 = add nuw nsw i32 %17, 1
  br label %19

; <label>:19                                      ; preds = %46, %0
  %20 = phi float [ 0.000000e+00, %0 ], [ %51, %46 ]
  %21 = phi float [ 0.000000e+00, %0 ], [ %54, %46 ]
  %22 = phi i32 [ 0, %0 ], [ %53, %46 ]
  %23 = phi i32 [ 0, %0 ], [ %48, %46 ]
  %24 = fmul fast float %7, 0x3FC70A3D60000000
  %25 = fadd fast float %24, 0xBFF70A3D60000000
  %26 = fadd fast float %25, %21
  %27 = fmul fast float %10, 0x3FC70A3D60000000
  %28 = fadd fast float %27, 0xBFF70A3D60000000
  %29 = call i32 @dx.op.allocateRayQuery(i32 178, i32 0)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %29, %dx.types.Handle %1, i32 0, i32 255, float %26, float %28, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %30 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %29)  ; RayQuery_Proceed(rayQueryHandle)
  br i1 %30, label %31, label %41

; <label>:31                                      ; preds = %19
  br label %32

; <label>:32                                      ; preds = %38, %31
  %33 = call float @dx.op.rayQuery_StateVector.f32(i32 193, i32 %29, i8 0)  ; RayQuery_CandidateTriangleBarycentrics(rayQueryHandle,component)
  %34 = call float @dx.op.rayQuery_StateVector.f32(i32 193, i32 %29, i8 1)  ; RayQuery_CandidateTriangleBarycentrics(rayQueryHandle,component)
  %35 = fadd fast float %34, %33
  %36 = fcmp fast ogt float %35, 2.500000e-01
  br i1 %36, label %37, label %38

; <label>:37                                      ; preds = %32
  call void @dx.op.rayQuery_CommitNonOpaqueTriangleHit(i32 182, i32 %29)  ; RayQuery_CommitNonOpaqueTriangleHit(rayQueryHandle)
  br label %38

; <label>:38                                      ; preds = %37, %32
  %39 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %29)  ; RayQuery_Proceed(rayQueryHandle)
  br i1 %39, label %32, label %40

; <label>:40                                      ; preds = %38
  br label %41

; <label>:41                                      ; preds = %40, %19
  %42 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %29)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %43 = icmp eq i32 %42, 1
  br i1 %43, label %44, label %46

; <label>:44                                      ; preds = %41
  %45 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %29)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %46

; <label>:46                                      ; preds = %44, %41
  %47 = phi float [ %45, %44 ], [ -1.000000e+00, %41 ]
  %48 = add nuw nsw i32 %23, 1
  %49 = uitofp i32 %48 to float
  %50 = fmul fast float %47, %49
  %51 = fadd fast float %50, %20
  %52 = zext i1 %43 to i32
  %53 = add i32 %52, %22
  %54 = fadd fast float %21, 0x3F9EB851E0000000
  %55 = icmp eq i32 %48, %18
  br i1 %55, label %56, label %19, !llvm.loop !19

; <label>:56                                      ; preds = %46
  %57 = uitofp i32 %53 to float
  %58 = uitofp i32 %18 to float
  %59 = uitofp i32 %4 to float
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %51, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %57, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %58, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %59, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %60 = icmp ult i32 %4, 2
  br i1 %60, label %61, label %66

; <label>:61                                      ; preds = %56
  %62 = icmp eq i32 %4, 0
  %63 = zext i1 %62 to i32
  %64 = xor i32 %63, 1
  %65 = select i1 %62, i32 1, i32 3
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %64, i32 %65, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  br label %66

; <label>:66                                      ; preds = %61, %56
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
declare float @dx.op.rayQuery_StateScalar.f32(i32, i32) #2

; Function Attrs: nounwind readonly
declare i32 @dx.op.rayQuery_StateScalar.i32(i32, i32) #2

; Function Attrs: nounwind
declare void @dx.op.rayQuery_CommitNonOpaqueTriangleHit(i32, i32) #0

; Function Attrs: nounwind readonly
declare float @dx.op.rayQuery_StateVector.f32(i32, i32, i8) #2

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
!19 = distinct !{!19, !20}
!20 = !{!"llvm.loop.unroll.disable"}
