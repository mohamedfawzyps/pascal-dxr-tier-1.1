;
; Note: shader requires additional functionality:
;       Double-precision floating point
;       64-Bit integer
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
; shader hash: 5af83d38fc5dc1b02eef17beb591bcbd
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
%struct.Pay = type { [4 x double], i64, [16 x float] }
%struct.RaytracingAccelerationStructure = type { i32 }

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 0, i32 0, i32 0, i1 false)  ; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)
  %2 = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)
  %3 = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)
  %4 = call i32 @dx.op.threadIdInGroup.i32(i32 95, i32 0)  ; ThreadIdInGroup(component)
  %5 = call %struct.Pay* @dx.op.getMeshPayload.struct.Pay(i32 170)  ; GetMeshPayload()
  %6 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 1
  %7 = load i64, i64* %6, align 8, !tbaa !19
  %8 = lshr i64 %7, 32
  %9 = trunc i64 %8 to i32
  %10 = trunc i64 %7 to i32
  %11 = shl i32 %3, 2
  %12 = add i32 %11, %2
  %13 = add i32 %12, %9
  %14 = and i32 %13, 15
  %15 = lshr i32 %13, 4
  %16 = uitofp i32 %14 to float
  %17 = uitofp i32 %15 to float
  %18 = and i32 %4, 1
  %19 = uitofp i32 %18 to float
  %20 = lshr i32 %4, 1
  %21 = uitofp i32 %20 to float
  %22 = fadd fast float %16, %19
  %23 = fadd fast float %17, %21
  %24 = fmul fast float %22, 6.250000e-02
  %25 = fmul fast float %23, 6.250000e-02
  %26 = fmul fast float %22, 0x3FC99999A0000000
  %27 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 2, i32 %4
  %28 = load float, float* %27, align 4, !tbaa !23
  %29 = fmul fast float %28, 0x3FA99999A0000000
  %30 = fadd fast float %29, 0xBFF99999A0000000
  %31 = fadd fast float %30, %26
  %32 = fmul fast float %23, 0x3FC99999A0000000
  %33 = fadd fast float %32, 0xBFF99999A0000000
  %34 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %34, %dx.types.Handle %1, i32 0, i32 255, float %31, float %33, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %35 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %34)  ; RayQuery_Proceed(rayQueryHandle)
  %36 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %34)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %37 = icmp eq i32 %36, 1
  br i1 %37, label %38, label %40

; <label>:38                                      ; preds = %0
  %39 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %34)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %40

; <label>:40                                      ; preds = %38, %0
  %41 = phi float [ %39, %38 ], [ -1.000000e+00, %0 ]
  call void @dx.op.setMeshOutputCounts(i32 168, i32 4, i32 2)  ; SetMeshOutputCounts(numVertices,numPrimitives)
  %42 = fmul fast float %22, 0x3FBCCCCCC0000000
  %43 = fmul fast float %23, 0x3FBCCCCCC0000000
  %44 = fadd fast float %42, 0xBFECCCCCC0000000
  %45 = fadd fast float %43, 0xBFECCCCCC0000000
  %46 = mul i32 %10, %3
  %47 = add i32 %46, %2
  %48 = and i32 %47, 3
  %49 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 0, i32 %48
  %50 = load double, double* %49, align 8, !tbaa !25
  %51 = fptrunc double %50 to float
  %52 = call float @dx.op.unary.f32(i32 22, float %51)  ; Frc(value)
  %53 = fmul fast float %52, 0x3FE3333340000000
  %54 = fadd fast float %53, 0x3FC99999A0000000
  %55 = uitofp i32 %4 to float
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %44, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %45, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float %54, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %24, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %25, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %41, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %55, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %56 = icmp ult i32 %4, 2
  br i1 %56, label %57, label %62

; <label>:57                                      ; preds = %40
  %58 = icmp eq i32 %4, 0
  %59 = zext i1 %58 to i32
  %60 = xor i32 %59, 1
  %61 = select i1 %58, i32 1, i32 3
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %60, i32 %61, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  br label %62

; <label>:62                                      ; preds = %57, %40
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

; Function Attrs: nounwind readnone
declare float @dx.op.unary.f32(i32, float) #2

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
!16 = !{i32 0, i64 34603012, i32 9, !17}
!17 = !{!18, i32 4, i32 2, i32 2, i32 104}
!18 = !{i32 4, i32 1, i32 1}
!19 = !{!20, !20, i64 0}
!20 = !{!"long long", !21, i64 0}
!21 = !{!"omnipotent char", !22, i64 0}
!22 = !{!"Simple C/C++ TBAA"}
!23 = !{!24, !24, i64 0}
!24 = !{!"float", !21, i64 0}
!25 = !{!26, !26, i64 0}
!26 = !{!"double", !21, i64 0}
