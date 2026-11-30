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
;
; Patch Constant signature:
;
; Name                 Index   Mask Register SysValue  Format   Used
; -------------------- ----- ------ -------- -------- ------- ------
; SV_CullPrimitive         0    N/A  special CULLPRIM    uint    YES
;
; shader hash: d41b6d547e31de59d97f4ed55bc0e1dd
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
; SigPatchConstOrPrimElements: 1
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
; Primitive Output signature:
;
; Name                 Index             InterpMode DynIdx
; -------------------- ----- ---------------------- ------
; SV_CullPrimitive         0        nointerpolation       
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
  %15 = icmp ult i32 %4, 2
  br i1 %15, label %16, label %21

; <label>:16                                      ; preds = %0
  %17 = icmp eq i32 %4, 0
  %18 = zext i1 %17 to i32
  %19 = xor i32 %18, 1
  %20 = select i1 %17, i32 1, i32 3
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %19, i32 %20, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  br label %21

; <label>:21                                      ; preds = %16, %0
  %22 = shl i32 %4, 1
  %23 = add i32 %22, %2
  %24 = urem i32 %23, 3
  %25 = add nuw nsw i32 %24, 1
  br label %26

; <label>:26                                      ; preds = %46, %21
  %27 = phi i32 [ 0, %21 ], [ %47, %46 ]
  %28 = phi float [ -1.000000e+00, %21 ], [ %48, %46 ]
  %29 = phi i32 [ 0, %21 ], [ %49, %46 ]
  %30 = fmul fast float %7, 0x3FC70A3D60000000
  %31 = fadd fast float %30, 0xBFF70A3D60000000
  %32 = uitofp i32 %29 to float
  %33 = fmul fast float %32, 0x3FA47AE140000000
  %34 = fadd fast float %31, %33
  %35 = fmul fast float %10, 0x3FC70A3D60000000
  %36 = fadd fast float %35, 0xBFF70A3D60000000
  %37 = fmul fast float %32, 0x3F947AE140000000
  %38 = fsub fast float %36, %37
  %39 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %39, %dx.types.Handle %1, i32 0, i32 255, float %34, float %38, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %40 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %39)  ; RayQuery_Proceed(rayQueryHandle)
  %41 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %39)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %42 = icmp eq i32 %41, 1
  br i1 %42, label %43, label %46

; <label>:43                                      ; preds = %26
  %44 = add i32 %27, 1
  %45 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %39)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %46

; <label>:46                                      ; preds = %43, %26
  %47 = phi i32 [ %44, %43 ], [ %27, %26 ]
  %48 = phi float [ %45, %43 ], [ %28, %26 ]
  %49 = add nuw nsw i32 %29, 1
  %50 = icmp eq i32 %49, %25
  br i1 %50, label %51, label %26, !llvm.loop !22

; <label>:51                                      ; preds = %46
  %52 = uitofp i32 %47 to float
  %53 = uitofp i32 %25 to float
  %54 = uitofp i32 %4 to float
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %13, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %14, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float 5.000000e-01, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %48, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %52, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %53, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %54, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  br i1 %15, label %55, label %64

; <label>:55                                      ; preds = %51
  %56 = icmp eq i32 %47, 0
  br i1 %56, label %57, label %61

; <label>:57                                      ; preds = %55
  %58 = add i32 %3, %2
  %59 = and i32 %58, 1
  %60 = icmp eq i32 %59, 0
  br label %61

; <label>:61                                      ; preds = %57, %55
  %62 = phi i1 [ false, %55 ], [ %60, %57 ]
  %63 = zext i1 %62 to i32
  call void @dx.op.storePrimitiveOutput.i32(i32 172, i32 0, i32 0, i8 0, i32 %63, i32 %4)  ; StorePrimitiveOutput(outputSigId,rowIndex,colIndex,value,primitiveIndex)
  br label %64

; <label>:64                                      ; preds = %61, %51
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
declare void @dx.op.storePrimitiveOutput.i32(i32, i32, i32, i8, i32, i32) #0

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
!9 = !{void ()* @main, !"main", !10, !4, !19}
!10 = !{null, !11, !16}
!11 = !{!12, !15}
!12 = !{i32 0, !"SV_Position", i8 9, i8 3, !13, i8 4, i32 1, i8 4, i32 0, i8 0, !14}
!13 = !{i32 0}
!14 = !{i32 3, i32 15}
!15 = !{i32 1, !"TEXCOORD", i8 9, i8 0, !13, i8 2, i32 1, i8 4, i32 1, i8 0, !14}
!16 = !{!17}
!17 = !{i32 0, !"SV_CullPrimitive", i8 1, i8 30, !13, i8 1, i32 1, i8 1, i32 -1, i8 -1, !18}
!18 = !{i32 3, i32 1}
!19 = !{i32 0, i64 33554432, i32 9, !20}
!20 = !{!21, i32 4, i32 2, i32 2, i32 0}
!21 = !{i32 4, i32 1, i32 1}
!22 = distinct !{!22, !23}
!23 = !{!"llvm.loop.unroll.disable"}
