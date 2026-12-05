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
; shader hash: ffb6387deac4e592c34e2de7ea1c56c2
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

%struct.Pay = type { [16 x float], i32, i32 }

define void @main() {
  %1 = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)
  %2 = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)
  %3 = call i32 @dx.op.threadIdInGroup.i32(i32 95, i32 0)  ; ThreadIdInGroup(component)
  %4 = call %struct.Pay* @dx.op.getMeshPayload.struct.Pay(i32 170)  ; GetMeshPayload()
  %5 = getelementptr inbounds %struct.Pay, %struct.Pay* %4, i32 0, i32 1
  %6 = load i32, i32* %5, align 4, !tbaa !18
  %7 = shl i32 %2, 2
  %8 = add i32 %7, %1
  %9 = add i32 %8, %6
  %10 = and i32 %9, 15
  %11 = lshr i32 %9, 4
  %12 = uitofp i32 %10 to float
  %13 = uitofp i32 %11 to float
  %14 = and i32 %3, 1
  %15 = uitofp i32 %14 to float
  %16 = lshr i32 %3, 1
  %17 = uitofp i32 %16 to float
  %18 = fadd fast float %15, -5.000000e-01
  %19 = fadd fast float %17, -5.000000e-01
  %20 = fmul fast float %18, 0x3FF99999A0000000
  %21 = fmul fast float %19, 0x3FF99999A0000000
  %22 = fadd fast float %20, 5.000000e-01
  %23 = fadd fast float %22, %12
  %24 = fadd fast float %21, 5.000000e-01
  %25 = fadd fast float %24, %13
  %26 = fmul fast float %23, 6.250000e-02
  %27 = fmul fast float %25, 6.250000e-02
  call void @dx.op.setMeshOutputCounts(i32 168, i32 4, i32 3)  ; SetMeshOutputCounts(numVertices,numPrimitives)
  %28 = fmul fast float %23, 0x3FBCCCCCC0000000
  %29 = fmul fast float %25, 0x3FBCCCCCC0000000
  %30 = fadd fast float %28, 0xBFECCCCCC0000000
  %31 = fadd fast float %29, 0xBFECCCCCC0000000
  %32 = getelementptr inbounds %struct.Pay, %struct.Pay* %4, i32 0, i32 2
  %33 = load i32, i32* %32, align 4, !tbaa !18
  %34 = mul i32 %33, %2
  %35 = add i32 %34, %1
  %36 = and i32 %35, 15
  %37 = getelementptr inbounds %struct.Pay, %struct.Pay* %4, i32 0, i32 0, i32 %36
  %38 = load float, float* %37, align 4, !tbaa !22
  %39 = fmul fast float %38, 0x3FE3333340000000
  %40 = fadd fast float %39, 0x3FC99999A0000000
  %41 = getelementptr inbounds %struct.Pay, %struct.Pay* %4, i32 0, i32 0, i32 %3
  %42 = load float, float* %41, align 4, !tbaa !22
  %43 = fmul fast float %42, 2.500000e-01
  %44 = uitofp i32 %3 to float
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %30, i32 %3)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %31, i32 %3)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float %40, i32 %3)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %3)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %26, i32 %3)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %27, i32 %3)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %43, i32 %3)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %44, i32 %3)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %45 = icmp ult i32 %3, 3
  br i1 %45, label %46, label %55

; <label>:46                                      ; preds = %0
  %47 = icmp eq i32 %3, 0
  %48 = icmp eq i32 %3, 1
  %49 = zext i1 %48 to i32
  %50 = select i1 %48, i32 3, i32 1
  %51 = select i1 %47, i32 0, i32 %49
  %52 = select i1 %47, i32 1, i32 %50
  call void @dx.op.emitIndices(i32 169, i32 %3, i32 %51, i32 %52, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  %53 = shl i32 %9, 2
  %54 = add i32 %53, %3
  call void @dx.op.storePrimitiveOutput.i32(i32 172, i32 0, i32 0, i8 0, i32 %54, i32 %3)  ; StorePrimitiveOutput(outputSigId,rowIndex,colIndex,value,primitiveIndex)
  br label %55

; <label>:55                                      ; preds = %46, %0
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

attributes #0 = { nounwind }
attributes #1 = { nounwind readonly }
attributes #2 = { nounwind readnone }

!llvm.ident = !{!0}
!dx.version = !{!1}
!dx.valver = !{!2}
!dx.shaderModel = !{!3}
!dx.viewIdState = !{!4}
!dx.entryPoints = !{!5}

!0 = !{!"dxcoob 1.10.2605.37 (c4d8f4f99)"}
!1 = !{i32 1, i32 5}
!2 = !{i32 1, i32 10}
!3 = !{!"ms", i32 6, i32 5}
!4 = !{[3 x i32] [i32 0, i32 8, i32 1]}
!5 = !{void ()* @main, !"main", !6, null, !15}
!6 = !{null, !7, !12}
!7 = !{!8, !11}
!8 = !{i32 0, !"SV_Position", i8 9, i8 3, !9, i8 4, i32 1, i8 4, i32 0, i8 0, !10}
!9 = !{i32 0}
!10 = !{i32 3, i32 15}
!11 = !{i32 1, !"TEXCOORD", i8 9, i8 0, !9, i8 2, i32 1, i8 4, i32 1, i8 0, !10}
!12 = !{!13}
!13 = !{i32 0, !"PRIMDATA", i8 5, i8 0, !9, i8 1, i32 1, i8 1, i32 0, i8 0, !14}
!14 = !{i32 3, i32 1}
!15 = !{i32 9, !16}
!16 = !{!17, i32 4, i32 3, i32 2, i32 72}
!17 = !{i32 4, i32 1, i32 1}
!18 = !{!19, !19, i64 0}
!19 = !{!"int", !20, i64 0}
!20 = !{!"omnipotent char", !21, i64 0}
!21 = !{!"Simple C/C++ TBAA"}
!22 = !{!23, !23, i64 0}
!23 = !{!"float", !20, i64 0}
