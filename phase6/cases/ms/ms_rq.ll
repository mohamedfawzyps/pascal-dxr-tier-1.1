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
; PRIMDATA                 0   x           0     NONE    uint   x   
;
; shader hash: 42a54070e36d8c3215178c106c6c15c2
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
; PRIMDATA                 0        nointerpolation       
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
; Number of inputs: 0, outputs: 8, primitive outputs: 1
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
  %5 = uitofp i32 %2 to float
  %6 = uitofp i32 %3 to float
  %7 = fadd fast float %5, 5.000000e-01
  %8 = fadd fast float %6, 5.000000e-01
  %9 = and i32 %4, 1
  %10 = uitofp i32 %9 to float
  %11 = lshr i32 %4, 1
  %12 = uitofp i32 %11 to float
  %13 = fadd fast float %10, -5.000000e-01
  %14 = fadd fast float %12, -5.000000e-01
  %15 = fmul fast float %13, 0x3FF99999A0000000
  %16 = fmul fast float %14, 0x3FF99999A0000000
  %17 = fadd fast float %7, %15
  %18 = fadd fast float %8, %16
  %19 = fmul fast float %17, 6.250000e-02
  %20 = fmul fast float %18, 6.250000e-02
  %21 = fmul fast float %17, 0x3FC99999A0000000
  %22 = uitofp i32 %4 to float
  %23 = fmul fast float %22, 0x3FA99999A0000000
  %24 = fadd fast float %23, 0xBFF99999A0000000
  %25 = fadd fast float %24, %21
  %26 = fmul fast float %18, 0x3FC99999A0000000
  %27 = fadd fast float %26, 0xBFF99999A0000000
  %28 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %28, %dx.types.Handle %1, i32 0, i32 255, float %25, float %27, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %29 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %28)  ; RayQuery_Proceed(rayQueryHandle)
  %30 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %28)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %31 = icmp eq i32 %30, 1
  br i1 %31, label %32, label %34

; <label>:32                                      ; preds = %0
  %33 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %28)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %34

; <label>:34                                      ; preds = %32, %0
  %35 = phi float [ %33, %32 ], [ -1.000000e+00, %0 ]
  call void @dx.op.setMeshOutputCounts(i32 168, i32 4, i32 3)  ; SetMeshOutputCounts(numVertices,numPrimitives)
  %36 = fmul fast float %17, 0x3FBCCCCCC0000000
  %37 = fmul fast float %18, 0x3FBCCCCCC0000000
  %38 = fadd fast float %36, 0xBFECCCCCC0000000
  %39 = fadd fast float %37, 0xBFECCCCCC0000000
  %40 = mul i32 %2, 7
  %41 = mul i32 %3, 3
  %42 = add i32 %41, %40
  %43 = uitofp i32 %42 to float
  %44 = fmul fast float %43, 6.250000e-02
  %45 = call float @dx.op.unary.f32(i32 22, float %44)  ; Frc(value)
  %46 = fmul fast float %45, 0x3FE3333340000000
  %47 = fadd fast float %46, 0x3FC99999A0000000
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %38, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %39, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float %47, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %19, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %20, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %35, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %22, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %48 = icmp ult i32 %4, 3
  br i1 %48, label %49, label %60

; <label>:49                                      ; preds = %34
  %50 = icmp eq i32 %4, 0
  %51 = icmp eq i32 %4, 1
  %52 = zext i1 %51 to i32
  %53 = select i1 %51, i32 3, i32 1
  %54 = select i1 %50, i32 0, i32 %52
  %55 = select i1 %50, i32 1, i32 %53
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %54, i32 %55, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  %56 = shl i32 %3, 4
  %57 = add i32 %56, %2
  %58 = shl i32 %57, 2
  %59 = add i32 %58, %4
  call void @dx.op.storePrimitiveOutput.i32(i32 172, i32 0, i32 0, i8 0, i32 %59, i32 %4)  ; StorePrimitiveOutput(outputSigId,rowIndex,colIndex,value,primitiveIndex)
  br label %60

; <label>:60                                      ; preds = %49, %34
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
!8 = !{[3 x i32] [i32 0, i32 8, i32 1]}
!9 = !{void ()* @main, !"main", !10, !4, !19}
!10 = !{null, !11, !16}
!11 = !{!12, !15}
!12 = !{i32 0, !"SV_Position", i8 9, i8 3, !13, i8 4, i32 1, i8 4, i32 0, i8 0, !14}
!13 = !{i32 0}
!14 = !{i32 3, i32 15}
!15 = !{i32 1, !"TEXCOORD", i8 9, i8 0, !13, i8 2, i32 1, i8 4, i32 1, i8 0, !14}
!16 = !{!17}
!17 = !{i32 0, !"PRIMDATA", i8 5, i8 0, !13, i8 1, i32 1, i8 1, i32 0, i8 0, !18}
!18 = !{i32 3, i32 1}
!19 = !{i32 0, i64 33554432, i32 9, !20}
!20 = !{!21, i32 4, i32 3, i32 2, i32 0}
!21 = !{i32 4, i32 1, i32 1}
