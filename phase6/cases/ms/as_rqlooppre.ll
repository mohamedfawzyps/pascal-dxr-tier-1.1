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
; shader hash: 03bf84d75dc49e7ceac60648f874eaf4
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
  %5 = icmp eq i32 %4, 0
  br i1 %5, label %6, label %10

; <label>:6                                       ; preds = %0
  %7 = shl i32 %3, 2
  %8 = add i32 %7, %2
  %9 = shl i32 %8, 4
  store i32 %9, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 1), align 4, !tbaa !12
  br label %10

; <label>:10                                      ; preds = %6, %0
  %11 = and i32 %4, 3
  %12 = uitofp i32 %11 to float
  %13 = fmul fast float %12, -1.250000e-01
  %14 = getelementptr %struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 0, i32 %4
  store float %13, float addrspace(3)* %14, align 4, !tbaa !16
  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)
  %15 = load float, float addrspace(3)* %14, align 4, !tbaa !16
  br label %16

; <label>:16                                      ; preds = %41, %10
  %17 = phi float [ %15, %10 ], [ %43, %41 ]
  %18 = phi i32 [ 0, %10 ], [ %44, %41 ]
  %19 = shl i32 %2, 2
  %20 = or i32 %11, %19
  %21 = uitofp i32 %20 to float
  %22 = fadd fast float %21, 5.000000e-01
  %23 = fmul fast float %22, 0x3FC99999A0000000
  %24 = fadd fast float %23, 0xBFF99999A0000000
  %25 = uitofp i32 %18 to float
  %26 = fmul fast float %25, 0x3FB99999A0000000
  %27 = fadd fast float %24, %26
  %28 = shl i32 %3, 2
  %29 = lshr i32 %4, 2
  %30 = add i32 %29, %28
  %31 = uitofp i32 %30 to float
  %32 = fadd fast float %31, 5.000000e-01
  %33 = fmul fast float %32, 0x3FC99999A0000000
  %34 = fadd fast float %33, 0xBFF99999A0000000
  %35 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %35, %dx.types.Handle %1, i32 0, i32 255, float %27, float %34, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %36 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %35)  ; RayQuery_Proceed(rayQueryHandle)
  %37 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %35)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %38 = icmp eq i32 %37, 1
  br i1 %38, label %39, label %41

; <label>:39                                      ; preds = %16
  %40 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %35)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %41

; <label>:41                                      ; preds = %39, %16
  %42 = phi float [ %40, %39 ], [ -5.000000e-01, %16 ]
  %43 = fadd fast float %42, %17
  %44 = add i32 %18, 1
  %45 = urem i32 %4, 3
  %46 = add nuw nsw i32 %45, 1
  %47 = icmp ult i32 %44, %46
  br i1 %47, label %16, label %48

; <label>:48                                      ; preds = %41
  store float %43, float addrspace(3)* %14, align 4, !tbaa !16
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
