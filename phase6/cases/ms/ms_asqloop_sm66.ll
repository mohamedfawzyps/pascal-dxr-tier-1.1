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
; shader hash: ac6594bba495028084a3fef86e368e83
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
%struct.Pay = type { [16 x float], i32, i32 }
%dx.types.ResourceProperties = type { i32, i32 }
%struct.RaytracingAccelerationStructure = type { i32 }

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind zeroinitializer, i32 0, i1 false)  ; CreateHandleFromBinding(bind,index,nonUniformIndex)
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
  br label %40

; <label>:23                                      ; preds = %61
  %24 = fmul fast float %20, 6.250000e-02
  call void @dx.op.setMeshOutputCounts(i32 168, i32 4, i32 2)  ; SetMeshOutputCounts(numVertices,numPrimitives)
  %25 = fmul fast float %19, 0x3FBCCCCCC0000000
  %26 = fmul fast float %20, 0x3FBCCCCCC0000000
  %27 = fadd fast float %25, 0xBFECCCCCC0000000
  %28 = fadd fast float %26, 0xBFECCCCCC0000000
  %29 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 2
  %30 = load i32, i32* %29, align 4, !tbaa !19
  %31 = mul i32 %30, %3
  %32 = add i32 %31, %2
  %33 = and i32 %32, 15
  %34 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 0, i32 %33
  %35 = load float, float* %34, align 4, !tbaa !23
  %36 = fmul fast float %35, 0x3FE3333340000000
  %37 = fadd fast float %36, 0x3FC99999A0000000
  %38 = uitofp i32 %4 to float
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %27, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %28, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float %37, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %21, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %24, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %63, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %38, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %39 = icmp ult i32 %4, 2
  br i1 %39, label %66, label %71

; <label>:40                                      ; preds = %61, %0
  %41 = phi float [ 0.000000e+00, %0 ], [ %63, %61 ]
  %42 = phi i32 [ 0, %0 ], [ %64, %61 ]
  %43 = fmul fast float %19, 0x3FC99999A0000000
  %44 = fadd fast float %43, 0xBFF99999A0000000
  %45 = getelementptr inbounds %struct.Pay, %struct.Pay* %5, i32 0, i32 0, i32 %4
  %46 = load float, float* %45, align 4, !tbaa !23
  %47 = fmul fast float %46, 0x3FA99999A0000000
  %48 = fadd fast float %44, %47
  %49 = uitofp i32 %42 to float
  %50 = fmul fast float %49, 0x3F847AE140000000
  %51 = fadd fast float %48, %50
  %52 = fmul fast float %20, 0x3FC99999A0000000
  %53 = fadd fast float %52, 0xBFF99999A0000000
  %54 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  %55 = call %dx.types.Handle @dx.op.annotateHandle(i32 216, %dx.types.Handle %1, %dx.types.ResourceProperties { i32 16, i32 0 })  ; AnnotateHandle(res,props)  resource: RTAccelerationStructure
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %54, %dx.types.Handle %55, i32 0, i32 255, float %51, float %53, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %56 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %54)  ; RayQuery_Proceed(rayQueryHandle)
  %57 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %54)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %58 = icmp eq i32 %57, 1
  br i1 %58, label %59, label %61

; <label>:59                                      ; preds = %40
  %60 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %54)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %61

; <label>:61                                      ; preds = %59, %40
  %62 = phi float [ %60, %59 ], [ -1.000000e+00, %40 ]
  %63 = fadd fast float %62, %41
  %64 = add nuw nsw i32 %42, 1
  %65 = icmp eq i32 %42, %22
  br i1 %65, label %23, label %40

; <label>:66                                      ; preds = %23
  %67 = icmp eq i32 %4, 0
  %68 = zext i1 %67 to i32
  %69 = xor i32 %68, 1
  %70 = select i1 %67, i32 1, i32 3
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %69, i32 %70, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  br label %71

; <label>:71                                      ; preds = %66, %23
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

; Function Attrs: nounwind readnone
declare %dx.types.Handle @dx.op.annotateHandle(i32, %dx.types.Handle, %dx.types.ResourceProperties) #2

; Function Attrs: nounwind readnone
declare %dx.types.Handle @dx.op.createHandleFromBinding(i32, %dx.types.ResBind, i32, i1) #2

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
!17 = !{!18, i32 4, i32 2, i32 2, i32 72}
!18 = !{i32 4, i32 1, i32 1}
!19 = !{!20, !20, i64 0}
!20 = !{!"int", !21, i64 0}
!21 = !{!"omnipotent char", !22, i64 0}
!22 = !{!"Simple C/C++ TBAA"}
!23 = !{!24, !24, i64 0}
!24 = !{!"float", !21, i64 0}
