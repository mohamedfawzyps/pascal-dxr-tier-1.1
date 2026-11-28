; 0.96.0: phase6/cases/ps_loop.ll by hand, the fourth component of the target
; written before the query (pos.y / 128), outside its loop, and not after
; it: part A stores it in the node, part F writes it. See ps_out.ll.
;
; Note: shader requires additional functionality:
;       Raytracing tier 1.1 features
;
;
; Input signature:
;
; Name                 Index   Mask Register SysValue  Format   Used
; -------------------- ----- ------ -------- -------- ------- ------
; SV_Position              0   xyzw        0      POS   float   xyz 
; SV_PrimitiveID           0   x           1   PRIMID    uint   x   
;
;
; Output signature:
;
; Name                 Index   Mask Register SysValue  Format   Used
; -------------------- ----- ------ -------- -------- ------- ------
; SV_Target                0   xyzw        0   TARGET   float   xyzw
;
; shader hash: e5d085defa306194d61382c058530b63
;
; Pipeline Runtime Information: 
;
;PSVRuntimeInfo:
; Pixel Shader
; DepthOutput=0
; SampleFrequency=0
; MinimumExpectedWaveLaneCount: 0
; MaximumExpectedWaveLaneCount: 4294967295
; UsesViewID: false
; SigInputElements: 2
; SigOutputElements: 1
; SigPatchConstOrPrimElements: 0
; SigInputVectors: 2
; SigOutputVectors[0]: 1
; SigOutputVectors[1]: 0
; SigOutputVectors[2]: 0
; SigOutputVectors[3]: 0
; EntryFunctionName: main
;
;
; Input signature:
;
; Name                 Index             InterpMode DynIdx
; -------------------- ----- ---------------------- ------
; SV_Position              0          noperspective       
; SV_PrimitiveID           0        nointerpolation       
;
; Output signature:
;
; Name                 Index             InterpMode DynIdx
; -------------------- ----- ---------------------- ------
; SV_Target                0                              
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
; Number of inputs: 5, outputs: 4
; Outputs dependent on ViewId: {  }
; Inputs contributing to computation of Outputs:
;   output 0 depends on inputs: { 4 }
;   output 1 depends on inputs: { 4 }
;   output 2 depends on inputs: { 2 }
;   output 3 depends on inputs: { 4 }
;
target datalayout = "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64"
target triple = "dxil-ms-dx"

%dx.types.Handle = type { i8* }
%struct.RaytracingAccelerationStructure = type { i32 }

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 0, i32 0, i32 0, i1 false)  ; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)
  %2 = call i32 @dx.op.loadInput.i32(i32 4, i32 1, i32 0, i8 0, i32 undef)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)
  %3 = call float @dx.op.loadInput.f32(i32 4, i32 0, i32 0, i8 0, i32 undef)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)
  %4 = call float @dx.op.loadInput.f32(i32 4, i32 0, i32 0, i8 1, i32 undef)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)
  %out3 = fmul fast float %4, 7.812500e-03
  call void @dx.op.storeOutput.f32(i32 5, i32 0, i32 0, i8 3, float %out3)  ; StoreOutput(outputSigId,rowIndex,colIndex,value)
  %5 = call float @dx.op.loadInput.f32(i32 4, i32 0, i32 0, i8 2, i32 undef)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)
  %6 = fmul fast float %3, 1.562500e-02
  %7 = fadd fast float %6, -1.000000e+00
  %8 = fmul fast float %4, 1.562500e-02
  %9 = fadd fast float %8, -1.000000e+00
  br label %10

; <label>:10                                      ; preds = %29, %0
  %11 = phi float [ 0.000000e+00, %0 ], [ %25, %29 ]
  %12 = phi i32 [ 0, %0 ], [ %27, %29 ]
  %13 = phi i32 [ 0, %0 ], [ %30, %29 ]
  %14 = uitofp i32 %13 to float
  %15 = fmul fast float %14, 0x3FC3333340000000
  %16 = fmul fast float %14, 0x3FA99999A0000000
  %17 = fadd fast float %7, %15
  %18 = fadd fast float %9, %16
  %19 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %19, %dx.types.Handle %1, i32 0, i32 255, float %17, float %18, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %20 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %19)  ; RayQuery_Proceed(rayQueryHandle)
  %21 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %19)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %22 = icmp eq i32 %21, 1
  %23 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %19)  ; RayQuery_CommittedRayT(rayQueryHandle)
  %24 = select i1 %22, float %23, float 0.000000e+00
  %25 = fadd fast float %24, %11
  %26 = zext i1 %22 to i32
  %27 = add i32 %26, %12
  %28 = fcmp fast ogt float %25, 4.500000e+00
  br i1 %28, label %34, label %29

; <label>:29                                      ; preds = %10
  %30 = add nuw nsw i32 %13, 1
  %31 = and i32 %2, 1
  %32 = add nuw nsw i32 %31, 3
  %33 = icmp ult i32 %30, %32
  br i1 %33, label %10, label %34, !llvm.loop !21

; <label>:34                                      ; preds = %29, %10
  %35 = icmp eq i32 %27, 0
  %36 = and i32 %2, 2
  %37 = icmp ne i32 %36, 0
  %38 = and i1 %37, %35
  br i1 %38, label %39, label %40

; <label>:39                                      ; preds = %34
  call void @dx.op.discard(i32 82, i1 true)  ; Discard(condition)
  br label %40

; <label>:40                                      ; preds = %39, %34
  %41 = uitofp i32 %27 to float
  %42 = uitofp i32 %2 to float
  call void @dx.op.storeOutput.f32(i32 5, i32 0, i32 0, i8 0, float %25)  ; StoreOutput(outputSigId,rowIndex,colIndex,value)
  call void @dx.op.storeOutput.f32(i32 5, i32 0, i32 0, i8 1, float %41)  ; StoreOutput(outputSigId,rowIndex,colIndex,value)
  call void @dx.op.storeOutput.f32(i32 5, i32 0, i32 0, i8 2, float %5)  ; StoreOutput(outputSigId,rowIndex,colIndex,value)
  ret void
}

; Function Attrs: nounwind readnone
declare float @dx.op.loadInput.f32(i32, i32, i32, i8, i32) #0

; Function Attrs: nounwind readnone
declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #0

; Function Attrs: nounwind
declare void @dx.op.storeOutput.f32(i32, i32, i32, i8, float) #1

; Function Attrs: nounwind
declare void @dx.op.discard(i32, i1) #1

; Function Attrs: nounwind
declare i32 @dx.op.allocateRayQuery(i32, i32) #1

; Function Attrs: nounwind
declare void @dx.op.rayQuery_TraceRayInline(i32, i32, %dx.types.Handle, i32, i32, float, float, float, float, float, float, float, float) #1

; Function Attrs: nounwind readonly
declare float @dx.op.rayQuery_StateScalar.f32(i32, i32) #2

; Function Attrs: nounwind readonly
declare i32 @dx.op.rayQuery_StateScalar.i32(i32, i32) #2

; Function Attrs: nounwind
declare i1 @dx.op.rayQuery_Proceed.i1(i32, i32) #1

; Function Attrs: nounwind readonly
declare %dx.types.Handle @dx.op.createHandle(i32, i8, i32, i32, i1) #2

attributes #0 = { nounwind readnone }
attributes #1 = { nounwind }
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
!3 = !{!"ps", i32 6, i32 5}
!4 = !{!5, null, null, null}
!5 = !{!6}
!6 = !{i32 0, %struct.RaytracingAccelerationStructure* undef, !"", i32 0, i32 0, i32 1, i32 16, i32 0, !7}
!7 = !{i32 0, i32 4}
!8 = !{[7 x i32] [i32 5, i32 4, i32 0, i32 0, i32 4, i32 0, i32 11]}
!9 = !{void ()* @main, !"main", !10, !4, !20}
!10 = !{!11, !17, null}
!11 = !{!12, !15}
!12 = !{i32 0, !"SV_Position", i8 9, i8 3, !13, i8 4, i32 1, i8 4, i32 0, i8 0, !14}
!13 = !{i32 0}
!14 = !{i32 3, i32 7}
!15 = !{i32 1, !"SV_PrimitiveID", i8 5, i8 10, !13, i8 1, i32 1, i8 1, i32 1, i8 0, !16}
!16 = !{i32 3, i32 1}
!17 = !{!18}
!18 = !{i32 0, !"SV_Target", i8 9, i8 16, !13, i8 0, i32 1, i8 4, i32 0, i8 0, !19}
!19 = !{i32 3, i32 15}
!20 = !{i32 0, i64 33554432}
!21 = distinct !{!21, !22}
!22 = !{!"llvm.loop.unroll.disable"}
