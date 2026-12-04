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
; shader hash: 8b3f4fd4b6525baafe7b8c91d477ac4a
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
%struct.Pay = type { [16 x float], i32, i32 }
%struct.RaytracingAccelerationStructure = type { i32 }

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 0, i32 0, i32 0, i1 false)  ; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)
  %2 = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)
  %3 = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)
  %4 = call i32 @dx.op.threadIdInGroup.i32(i32 95, i32 0)  ; ThreadIdInGroup(component)
  %5 = call %struct.Pay* @dx.op.getMeshPayload.struct.Pay(i32 170)  ; GetMeshPayload()
  %6 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 1
  %7 = load i32, i32* %6, align 4, !tbaa !22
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
  %19 = fadd fast float %16, -5.000000e-01
  %20 = fadd fast float %18, -5.000000e-01
  %21 = fmul fast float %19, 0x3FF99999A0000000
  %22 = fmul fast float %20, 0x3FF99999A0000000
  %23 = fadd fast float %21, 5.000000e-01
  %24 = fadd fast float %23, %13
  %25 = fadd fast float %22, 5.000000e-01
  %26 = fadd fast float %25, %14
  %27 = fmul fast float %24, 6.250000e-02
  %28 = fmul fast float %26, 6.250000e-02
  %29 = fmul fast float %24, 0x3FC99999A0000000
  %30 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 0, i32 %4
  %31 = load float, float* %30, align 4, !tbaa !26
  %32 = fmul fast float %31, 0x3FA99999A0000000
  %33 = fadd fast float %32, 0xBFF99999A0000000
  %34 = fadd fast float %33, %29
  %35 = fmul fast float %26, 0x3FC99999A0000000
  %36 = fadd fast float %35, 0xBFF99999A0000000
  %37 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %37, %dx.types.Handle %1, i32 0, i32 255, float %34, float %36, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %38 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %37)  ; RayQuery_Proceed(rayQueryHandle)
  %39 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %37)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %40 = icmp eq i32 %39, 1
  br i1 %40, label %41, label %43

; <label>:41                                      ; preds = %0
  %42 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %37)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %43

; <label>:43                                      ; preds = %41, %0
  %44 = phi float [ %42, %41 ], [ -1.000000e+00, %0 ]
  call void @dx.op.setMeshOutputCounts(i32 168, i32 4, i32 3)  ; SetMeshOutputCounts(numVertices,numPrimitives)
  %45 = fmul fast float %24, 0x3FBCCCCCC0000000
  %46 = fmul fast float %26, 0x3FBCCCCCC0000000
  %47 = fadd fast float %45, 0xBFECCCCCC0000000
  %48 = fadd fast float %46, 0xBFECCCCCC0000000
  %49 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 2
  %50 = load i32, i32* %49, align 4, !tbaa !22
  %51 = mul i32 %50, %3
  %52 = add i32 %51, %2
  %53 = and i32 %52, 15
  %54 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 0, i32 %53
  %55 = load float, float* %54, align 4, !tbaa !26
  %56 = fmul fast float %55, 0x3FE3333340000000
  %57 = fadd fast float %56, 0x3FC99999A0000000
  %58 = uitofp i32 %4 to float
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %47, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %48, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float %57, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %27, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %28, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %44, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %58, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %59 = icmp ult i32 %4, 3
  br i1 %59, label %60, label %69

; <label>:60                                      ; preds = %43
  %61 = icmp eq i32 %4, 0
  %62 = icmp eq i32 %4, 1
  %63 = zext i1 %62 to i32
  %64 = select i1 %62, i32 3, i32 1
  %65 = select i1 %61, i32 0, i32 %63
  %66 = select i1 %61, i32 1, i32 %64
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %65, i32 %66, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  %67 = shl i32 %10, 2
  %68 = add i32 %67, %4
  call void @dx.op.storePrimitiveOutput.i32(i32 172, i32 0, i32 0, i8 0, i32 %68, i32 %4)  ; StorePrimitiveOutput(outputSigId,rowIndex,colIndex,value,primitiveIndex)
  br label %69

; <label>:69                                      ; preds = %60, %43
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
declare void @dx.op.storePrimitiveOutput.i32(i32, i32, i32, i8, i32, i32) #0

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
!20 = !{!21, i32 4, i32 3, i32 2, i32 72}
!21 = !{i32 4, i32 1, i32 1}
!22 = !{!23, !23, i64 0}
!23 = !{!"int", !24, i64 0}
!24 = !{!"omnipotent char", !25, i64 0}
!25 = !{!"Simple C/C++ TBAA"}
!26 = !{!27, !27, i64 0}
!27 = !{!"float", !24, i64 0}
