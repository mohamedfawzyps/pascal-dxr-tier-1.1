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
; shader hash: 76d647f0d7fe6aca1ecc249ec697d334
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
  br label %5

; <label>:5                                       ; preds = %31, %0
  %6 = phi float [ 0.000000e+00, %0 ], [ %33, %31 ]
  %7 = phi i32 [ 0, %0 ], [ %34, %31 ]
  %8 = shl i32 %2, 2
  %9 = and i32 %4, 3
  %10 = or i32 %9, %8
  %11 = uitofp i32 %10 to float
  %12 = fadd fast float %11, 5.000000e-01
  %13 = fmul fast float %12, 0x3FC99999A0000000
  %14 = fadd fast float %13, 0xBFF99999A0000000
  %15 = uitofp i32 %7 to float
  %16 = fmul fast float %15, 0x3FB99999A0000000
  %17 = fadd fast float %14, %16
  %18 = shl i32 %3, 2
  %19 = lshr i32 %4, 2
  %20 = add i32 %19, %18
  %21 = uitofp i32 %20 to float
  %22 = fadd fast float %21, 5.000000e-01
  %23 = fmul fast float %22, 0x3FC99999A0000000
  %24 = fadd fast float %23, 0xBFF99999A0000000
  %25 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %25, %dx.types.Handle %1, i32 0, i32 255, float %17, float %24, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %26 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %25)  ; RayQuery_Proceed(rayQueryHandle)
  %27 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %25)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %28 = icmp eq i32 %27, 1
  br i1 %28, label %29, label %31

; <label>:29                                      ; preds = %5
  %30 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %25)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %31

; <label>:31                                      ; preds = %29, %5
  %32 = phi float [ %30, %29 ], [ -5.000000e-01, %5 ]
  %33 = fadd fast float %32, %6
  %34 = add i32 %7, 1
  %35 = urem i32 %4, 3
  %36 = add nuw nsw i32 %35, 1
  %37 = icmp ult i32 %34, %36
  br i1 %37, label %5, label %38

; <label>:38                                      ; preds = %31
  %39 = getelementptr %struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 0, i32 %4
  store float %33, float addrspace(3)* %39, align 4, !tbaa !12
  %40 = icmp eq i32 %4, 0
  br i1 %40, label %41, label %44

; <label>:41                                      ; preds = %38
  %42 = add i32 %18, %2
  %43 = shl i32 %42, 4
  store i32 %43, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 1), align 4, !tbaa !16
  br label %44

; <label>:44                                      ; preds = %41, %38
  call void @dx.op.dispatchMesh.struct.Pay(i32 173, i32 4, i32 4, i32 1, %struct.Pay addrspace(3)* nonnull @"\01?pay@@3UPay@@A")  ; DispatchMesh(threadGroupCountX,threadGroupCountY,threadGroupCountZ,payload)
  ret void
}

; Function Attrs: nounwind readnone
declare i32 @dx.op.threadIdInGroup.i32(i32, i32) #0

; Function Attrs: nounwind readnone
declare i32 @dx.op.groupId.i32(i32, i32) #0

; Function Attrs: nounwind
declare i32 @dx.op.allocateRayQuery(i32, i32) #1

; Function Attrs: nounwind
declare void @dx.op.dispatchMesh.struct.Pay(i32, i32, i32, i32, %struct.Pay addrspace(3)*) #1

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
!13 = !{!"float", !14, i64 0}
!14 = !{!"omnipotent char", !15, i64 0}
!15 = !{!"Simple C/C++ TBAA"}
!16 = !{!17, !17, i64 0}
!17 = !{!"int", !14, i64 0}
