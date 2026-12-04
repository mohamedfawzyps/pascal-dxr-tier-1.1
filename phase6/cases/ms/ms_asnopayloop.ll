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
; shader hash: f820b9166693584eb01b24bc861ec8df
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
  %5 = shl i32 %3, 2
  %6 = add i32 %5, %2
  %7 = mul i32 %6, 5
  %8 = and i32 %7, 15
  %9 = lshr i32 %7, 4
  %10 = uitofp i32 %8 to float
  %11 = uitofp i32 %9 to float
  %12 = and i32 %4, 1
  %13 = uitofp i32 %12 to float
  %14 = lshr i32 %4, 1
  %15 = uitofp i32 %14 to float
  %16 = fadd fast float %10, %13
  %17 = fadd fast float %11, %15
  %18 = fmul fast float %16, 6.250000e-02
  %19 = and i32 %4, 1
  br label %20

; <label>:20                                      ; preds = %38, %0
  %21 = phi float [ 0.000000e+00, %0 ], [ %40, %38 ]
  %22 = phi i32 [ 0, %0 ], [ %41, %38 ]
  %23 = fmul fast float %16, 0x3FC99999A0000000
  %24 = uitofp i32 %4 to float
  %25 = uitofp i32 %22 to float
  %26 = fadd fast float %25, %24
  %27 = fmul fast float %26, 0x3F847AE140000000
  %28 = fadd fast float %23, 0xBFF99999A0000000
  %29 = fadd fast float %28, %27
  %30 = fmul fast float %17, 0x3FC99999A0000000
  %31 = fadd fast float %30, 0xBFF99999A0000000
  %32 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %32, %dx.types.Handle %1, i32 0, i32 255, float %29, float %31, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %33 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %32)  ; RayQuery_Proceed(rayQueryHandle)
  %34 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %32)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %35 = icmp eq i32 %34, 1
  br i1 %35, label %36, label %38

; <label>:36                                      ; preds = %20
  %37 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %32)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %38

; <label>:38                                      ; preds = %36, %20
  %39 = phi float [ %37, %36 ], [ -1.000000e+00, %20 ]
  %40 = fadd fast float %39, %21
  %41 = add nuw nsw i32 %22, 1
  %42 = icmp eq i32 %22, %19
  br i1 %42, label %43, label %20

; <label>:43                                      ; preds = %38
  %44 = fmul fast float %17, 6.250000e-02
  call void @dx.op.setMeshOutputCounts(i32 168, i32 4, i32 2)  ; SetMeshOutputCounts(numVertices,numPrimitives)
  %45 = fmul fast float %16, 0x3FBCCCCCC0000000
  %46 = fmul fast float %17, 0x3FBCCCCCC0000000
  %47 = fadd fast float %45, 0xBFECCCCCC0000000
  %48 = fadd fast float %46, 0xBFECCCCCC0000000
  %49 = add i32 %3, %2
  %50 = uitofp i32 %49 to float
  %51 = fmul fast float %50, 0x3FC24924A0000000
  %52 = call float @dx.op.unary.f32(i32 22, float %51)  ; Frc(value)
  %53 = fmul fast float %52, 0x3FE3333340000000
  %54 = fadd fast float %53, 0x3FC99999A0000000
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %47, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %48, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float %54, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %18, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %44, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %40, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %24, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %55 = icmp ult i32 %4, 2
  br i1 %55, label %56, label %61

; <label>:56                                      ; preds = %43
  %57 = icmp eq i32 %4, 0
  %58 = zext i1 %57 to i32
  %59 = xor i32 %58, 1
  %60 = select i1 %57, i32 1, i32 3
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %59, i32 %60, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  br label %61

; <label>:61                                      ; preds = %56, %43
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

; Function Attrs: nounwind readnone
declare float @dx.op.unary.f32(i32, float) #1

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
!9 = !{void ()* @main, !"main", !10, !4, !16}
!10 = !{null, !11, null}
!11 = !{!12, !15}
!12 = !{i32 0, !"SV_Position", i8 9, i8 3, !13, i8 4, i32 1, i8 4, i32 0, i8 0, !14}
!13 = !{i32 0}
!14 = !{i32 3, i32 15}
!15 = !{i32 1, !"TEXCOORD", i8 9, i8 0, !13, i8 2, i32 1, i8 4, i32 1, i8 0, !14}
!16 = !{i32 0, i64 33554432, i32 9, !17}
!17 = !{!18, i32 4, i32 2, i32 2, i32 72}
!18 = !{i32 4, i32 1, i32 1}
