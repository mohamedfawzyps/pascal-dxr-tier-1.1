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
; shader hash: 53acca1b0987d44012ba710218a4cf3e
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
%struct.Pay = type { [16 x float], i32, i32 }
%struct.RaytracingAccelerationStructure = type { i32 }

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 0, i32 0, i32 0, i1 false)  ; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)
  %2 = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)
  %3 = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)
  %4 = call i32 @dx.op.threadIdInGroup.i32(i32 95, i32 0)  ; ThreadIdInGroup(component)
  %5 = call %struct.Pay* @dx.op.getMeshPayload.struct.Pay(i32 170)  ; GetMeshPayload()
  %6 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 1
  %7 = load i32, i32* %6, align 4, !tbaa !19
  %8 = shl i32 %3, 2
  %9 = add i32 %8, %2
  %10 = add i32 %9, %7
  %11 = and i32 %10, 15
  %12 = lshr i32 %10, 4
  %13 = uitofp i32 %11 to float
  %14 = uitofp i32 %12 to float
  %15 = and i32 %4, 1
  %16 = uitofp i32 %15 to float
  %17 = lshr i32 %4, 1
  %18 = uitofp i32 %17 to float
  %19 = fadd fast float %13, %16
  %20 = fadd fast float %14, %18
  %21 = fmul fast float %19, 6.250000e-02
  %22 = and i32 %4, 1
  br label %23

; <label>:23                                      ; preds = %43, %0
  %24 = phi float [ 0.000000e+00, %0 ], [ %45, %43 ]
  %25 = phi i32 [ 0, %0 ], [ %46, %43 ]
  %26 = fmul fast float %19, 0x3FC99999A0000000
  %27 = fadd fast float %26, 0xBFF99999A0000000
  %28 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 0, i32 %4
  %29 = load float, float* %28, align 4, !tbaa !23
  %30 = fmul fast float %29, 0x3FA99999A0000000
  %31 = fadd fast float %27, %30
  %32 = uitofp i32 %25 to float
  %33 = fmul fast float %32, 0x3F847AE140000000
  %34 = fadd fast float %31, %33
  %35 = fmul fast float %20, 0x3FC99999A0000000
  %36 = fadd fast float %35, 0xBFF99999A0000000
  %37 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %37, %dx.types.Handle %1, i32 0, i32 255, float %34, float %36, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %38 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %37)  ; RayQuery_Proceed(rayQueryHandle)
  %39 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %37)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %40 = icmp eq i32 %39, 1
  br i1 %40, label %41, label %43

; <label>:41                                      ; preds = %23
  %42 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %37)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %43

; <label>:43                                      ; preds = %41, %23
  %44 = phi float [ %42, %41 ], [ -1.000000e+00, %23 ]
  %45 = fadd fast float %44, %24
  %46 = add nuw nsw i32 %25, 1
  %47 = icmp eq i32 %25, %22
  br i1 %47, label %48, label %23

; <label>:48                                      ; preds = %43
  %49 = fmul fast float %20, 6.250000e-02
  call void @dx.op.setMeshOutputCounts(i32 168, i32 4, i32 2)  ; SetMeshOutputCounts(numVertices,numPrimitives)
  %50 = fmul fast float %19, 0x3FBCCCCCC0000000
  %51 = fmul fast float %20, 0x3FBCCCCCC0000000
  %52 = fadd fast float %50, 0xBFECCCCCC0000000
  %53 = fadd fast float %51, 0xBFECCCCCC0000000
  %54 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 2
  %55 = load i32, i32* %54, align 4, !tbaa !19
  %56 = mul i32 %55, %3
  %57 = add i32 %56, %2
  %58 = and i32 %57, 15
  %59 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 0, i32 %58
  %60 = load float, float* %59, align 4, !tbaa !23
  %61 = fmul fast float %60, 0x3FE3333340000000
  %62 = fadd fast float %61, 0x3FC99999A0000000
  %63 = uitofp i32 %4 to float
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %52, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %53, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float %62, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %21, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %49, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %45, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %63, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %64 = icmp ult i32 %4, 2
  br i1 %64, label %65, label %70

; <label>:65                                      ; preds = %48
  %66 = icmp eq i32 %4, 0
  %67 = zext i1 %66 to i32
  %68 = xor i32 %67, 1
  %69 = select i1 %66, i32 1, i32 3
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %68, i32 %69, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  br label %70

; <label>:70                                      ; preds = %65, %48
  ret void
}

; Function Attrs: nounwind
declare void @dx.op.emitIndices(i32, i32, i32, i32, i32) #0

; Function Attrs: nounwind readonly
declare %struct.Pay* @dx.op.getMeshPayload.struct.Pay(i32) #1

; Function Attrs: nounwind readnone
declare i32 @dx.op.threadIdInGroup.i32(i32, i32) #2

; Function Attrs: nounwind readnone
declare i32 @dx.op.groupId.i32(i32, i32) #2

; Function Attrs: nounwind
declare void @dx.op.storeVertexOutput.f32(i32, i32, i32, i8, float, i32) #0

; Function Attrs: nounwind
declare void @dx.op.setMeshOutputCounts(i32, i32, i32) #0

; Function Attrs: nounwind
declare i32 @dx.op.allocateRayQuery(i32, i32) #0

; Function Attrs: nounwind
declare void @dx.op.rayQuery_TraceRayInline(i32, i32, %dx.types.Handle, i32, i32, float, float, float, float, float, float, float, float) #0

; Function Attrs: nounwind readonly
declare float @dx.op.rayQuery_StateScalar.f32(i32, i32) #1

; Function Attrs: nounwind readonly
declare i32 @dx.op.rayQuery_StateScalar.i32(i32, i32) #1

; Function Attrs: nounwind
declare i1 @dx.op.rayQuery_Proceed.i1(i32, i32) #0

; Function Attrs: nounwind readonly
declare %dx.types.Handle @dx.op.createHandle(i32, i8, i32, i32, i1) #1

attributes #0 = { nounwind }
attributes #1 = { nounwind readonly }
attributes #2 = { nounwind readnone }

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
!19 = !{!20, !20, i64 0}
!20 = !{!"int", !21, i64 0}
!21 = !{!"omnipotent char", !22, i64 0}
!22 = !{!"Simple C/C++ TBAA"}
!23 = !{!24, !24, i64 0}
!24 = !{!"float", !21, i64 0}
