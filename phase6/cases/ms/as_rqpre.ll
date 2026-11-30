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
; no parameters
; shader hash: c08625d8cf0cd6c86c9adb8878107836
;
; Pipeline Runtime Information: 
;
;PSVRuntimeInfo:
; Amplification Shader
; NumThreads=(16,1,1)
; NumBytesGroupSharedMemory: 68
; MinimumExpectedWaveLaneCount: 0
; MaximumExpectedWaveLaneCount: 4294967295
; UsesViewID: false
; SigInputElements: 0
; SigOutputElements: 0
; SigPatchConstOrPrimElements: 0
; SigInputVectors: 0
; SigOutputVectors[0]: 0
; SigOutputVectors[1]: 0
; SigOutputVectors[2]: 0
; SigOutputVectors[3]: 0
; EntryFunctionName: main
;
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
target datalayout = "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64"
target triple = "dxil-ms-dx"

%struct.Pay = type { [16 x float], i32 }
%dx.types.Handle = type { i8* }
%struct.RaytracingAccelerationStructure = type { i32 }

@"\01?pay@@3UPay@@A" = external addrspace(3) global %struct.Pay, align 4

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 0, i32 0, i32 0, i1 false)  ; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)
  %2 = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)
  %3 = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)
  %4 = call i32 @dx.op.threadIdInGroup.i32(i32 95, i32 0)  ; ThreadIdInGroup(component)
  %5 = shl i32 %2, 2
  %6 = and i32 %4, 3
  %7 = or i32 %6, %5
  %8 = shl i32 %3, 2
  %9 = lshr i32 %4, 2
  %10 = add i32 %9, %8
  %11 = icmp eq i32 %4, 0
  br i1 %11, label %12, label %15

; <label>:12                                      ; preds = %0
  %13 = add i32 %8, %2
  %14 = shl i32 %13, 4
  store i32 %14, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 1), align 4, !tbaa !12
  br label %15

; <label>:15                                      ; preds = %12, %0
  %16 = uitofp i32 %6 to float
  %17 = fmul fast float %16, -2.500000e-01
  %18 = getelementptr %struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 0, i32 %4
  store float %17, float addrspace(3)* %18, align 4, !tbaa !16
  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)
  %19 = uitofp i32 %7 to float
  %20 = fadd fast float %19, 5.000000e-01
  %21 = fmul fast float %20, 0x3FC99999A0000000
  %22 = fadd fast float %21, 0xBFF99999A0000000
  %23 = uitofp i32 %10 to float
  %24 = fadd fast float %23, 5.000000e-01
  %25 = fmul fast float %24, 0x3FC99999A0000000
  %26 = fadd fast float %25, 0xBFF99999A0000000
  %27 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %27, %dx.types.Handle %1, i32 0, i32 255, float %22, float %26, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %28 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %27)  ; RayQuery_Proceed(rayQueryHandle)
  %29 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %27)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %30 = icmp eq i32 %29, 1
  br i1 %30, label %31, label %33

; <label>:31                                      ; preds = %15
  %32 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %27)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %33

; <label>:33                                      ; preds = %31, %15
  %34 = phi float [ %32, %31 ], [ 0.000000e+00, %15 ]
  %35 = load float, float addrspace(3)* %18, align 4, !tbaa !16
  %36 = fadd fast float %35, %34
  store float %36, float addrspace(3)* %18, align 4, !tbaa !16
  call void @dx.op.dispatchMesh.struct.Pay(i32 173, i32 4, i32 4, i32 1, %struct.Pay addrspace(3)* nonnull @"\01?pay@@3UPay@@A")  ; DispatchMesh(threadGroupCountX,threadGroupCountY,threadGroupCountZ,payload)
  ret void
}

; Function Attrs: nounwind readnone
declare i32 @dx.op.threadIdInGroup.i32(i32, i32) #0

; Function Attrs: nounwind readnone
declare i32 @dx.op.groupId.i32(i32, i32) #0

; Function Attrs: noduplicate nounwind
declare void @dx.op.barrier(i32, i32) #1

; Function Attrs: nounwind
declare i32 @dx.op.allocateRayQuery(i32, i32) #2

; Function Attrs: nounwind
declare void @dx.op.dispatchMesh.struct.Pay(i32, i32, i32, i32, %struct.Pay addrspace(3)*) #2

; Function Attrs: nounwind
declare void @dx.op.rayQuery_TraceRayInline(i32, i32, %dx.types.Handle, i32, i32, float, float, float, float, float, float, float, float) #2

; Function Attrs: nounwind readonly
declare float @dx.op.rayQuery_StateScalar.f32(i32, i32) #3

; Function Attrs: nounwind readonly
declare i32 @dx.op.rayQuery_StateScalar.i32(i32, i32) #3

; Function Attrs: nounwind
declare i1 @dx.op.rayQuery_Proceed.i1(i32, i32) #2

; Function Attrs: nounwind readonly
declare %dx.types.Handle @dx.op.createHandle(i32, i8, i32, i32, i1) #3

attributes #0 = { nounwind readnone }
attributes #1 = { noduplicate nounwind }
attributes #2 = { nounwind }
attributes #3 = { nounwind readonly }

!llvm.ident = !{!0}
!dx.version = !{!1}
!dx.valver = !{!2}
!dx.shaderModel = !{!3}
!dx.resources = !{!4}
!dx.entryPoints = !{!8}

!0 = !{!"dxcoob 1.10.2605.37 (c4d8f4f99)"}
!1 = !{i32 1, i32 5}
!2 = !{i32 1, i32 10}
!3 = !{!"as", i32 6, i32 5}
!4 = !{!5, null, null, null}
!5 = !{!6}
!6 = !{i32 0, %struct.RaytracingAccelerationStructure* undef, !"", i32 0, i32 0, i32 1, i32 16, i32 0, !7}
!7 = !{i32 0, i32 4}
!8 = !{void ()* @main, !"main", null, !4, !9}
!9 = !{i32 0, i64 33554432, i32 10, !10}
!10 = !{!11, i32 68}
!11 = !{i32 16, i32 1, i32 1}
!12 = !{!13, !13, i64 0}
!13 = !{!"int", !14, i64 0}
!14 = !{!"omnipotent char", !15, i64 0}
!15 = !{!"Simple C/C++ TBAA"}
!16 = !{!17, !17, i64 0}
!17 = !{!"float", !14, i64 0}
