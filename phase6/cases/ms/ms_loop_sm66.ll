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
; shader hash: 17f7688d8778fa669ebaa94800ff6979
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
%dx.types.ResBind = type { i32, i32, i32, i8 }
%dx.types.ResourceProperties = type { i32, i32 }
%struct.RaytracingAccelerationStructure = type { i32 }

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind zeroinitializer, i32 0, i1 false)  ; CreateHandleFromBinding(bind,index,nonUniformIndex)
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
  br label %24

; <label>:19                                      ; preds = %52
  %20 = uitofp i32 %59 to float
  %21 = uitofp i32 %18 to float
  %22 = uitofp i32 %4 to float
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %57, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %20, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %21, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %22, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %23 = icmp ult i32 %4, 2
  br i1 %23, label %62, label %67

; <label>:24                                      ; preds = %52, %0
  %25 = phi float [ 0.000000e+00, %0 ], [ %57, %52 ]
  %26 = phi float [ 0.000000e+00, %0 ], [ %60, %52 ]
  %27 = phi i32 [ 0, %0 ], [ %59, %52 ]
  %28 = phi i32 [ 0, %0 ], [ %54, %52 ]
  %29 = fmul fast float %7, 0x3FC70A3D60000000
  %30 = fadd fast float %29, 0xBFF70A3D60000000
  %31 = fadd fast float %30, %26
  %32 = fmul fast float %10, 0x3FC70A3D60000000
  %33 = fadd fast float %32, 0xBFF70A3D60000000
  %34 = call i32 @dx.op.allocateRayQuery(i32 178, i32 0)  ; AllocateRayQuery(constRayFlags)
  %35 = call %dx.types.Handle @dx.op.annotateHandle(i32 216, %dx.types.Handle %1, %dx.types.ResourceProperties { i32 16, i32 0 })  ; AnnotateHandle(res,props)  resource: RTAccelerationStructure
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %34, %dx.types.Handle %35, i32 0, i32 255, float %31, float %33, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %36 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %34)  ; RayQuery_Proceed(rayQueryHandle)
  br i1 %36, label %37, label %47

; <label>:37                                      ; preds = %24
  br label %38

; <label>:38                                      ; preds = %44, %37
  %39 = call float @dx.op.rayQuery_StateVector.f32(i32 193, i32 %34, i8 0)  ; RayQuery_CandidateTriangleBarycentrics(rayQueryHandle,component)
  %40 = call float @dx.op.rayQuery_StateVector.f32(i32 193, i32 %34, i8 1)  ; RayQuery_CandidateTriangleBarycentrics(rayQueryHandle,component)
  %41 = fadd fast float %40, %39
  %42 = fcmp fast ogt float %41, 2.500000e-01
  br i1 %42, label %43, label %44

; <label>:43                                      ; preds = %38
  call void @dx.op.rayQuery_CommitNonOpaqueTriangleHit(i32 182, i32 %34)  ; RayQuery_CommitNonOpaqueTriangleHit(rayQueryHandle)
  br label %44

; <label>:44                                      ; preds = %43, %38
  %45 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %34)  ; RayQuery_Proceed(rayQueryHandle)
  br i1 %45, label %38, label %46

; <label>:46                                      ; preds = %44
  br label %47

; <label>:47                                      ; preds = %46, %24
  %48 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %34)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %49 = icmp eq i32 %48, 1
  br i1 %49, label %50, label %52

; <label>:50                                      ; preds = %47
  %51 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %34)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %52

; <label>:52                                      ; preds = %50, %47
  %53 = phi float [ %51, %50 ], [ -1.000000e+00, %47 ]
  %54 = add nuw nsw i32 %28, 1
  %55 = uitofp i32 %54 to float
  %56 = fmul fast float %53, %55
  %57 = fadd fast float %56, %25
  %58 = zext i1 %49 to i32
  %59 = add i32 %58, %27
  %60 = fadd fast float %26, 0x3F9EB851E0000000
  %61 = icmp eq i32 %54, %18
  br i1 %61, label %19, label %24, !llvm.loop !19

; <label>:62                                      ; preds = %19
  %63 = icmp eq i32 %4, 0
  %64 = zext i1 %63 to i32
  %65 = xor i32 %64, 1
  %66 = select i1 %63, i32 1, i32 3
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %65, i32 %66, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  br label %67

; <label>:67                                      ; preds = %62, %19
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

; Function Attrs: nounwind readnone
declare %dx.types.Handle @dx.op.annotateHandle(i32, %dx.types.Handle, %dx.types.ResourceProperties) #1

; Function Attrs: nounwind readnone
declare %dx.types.Handle @dx.op.createHandleFromBinding(i32, %dx.types.ResBind, i32, i1) #1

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
!1 = !{i32 1, i32 6}
!2 = !{i32 1, i32 10}
!3 = !{!"ms", i32 6, i32 6}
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
