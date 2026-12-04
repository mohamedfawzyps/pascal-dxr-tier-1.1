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
; shader hash: 39ceb7de5edf9ced11d6aa49a977f207
;
; Pipeline Runtime Information: 
;
;PSVRuntimeInfo:
; Amplification Shader
; NumThreads=(16,1,1)
; NumBytesGroupSharedMemory: 76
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

%struct.Pay = type { [16 x float], i32, i32 }
%dx.types.Handle = type { i8* }
%struct.RaytracingAccelerationStructure = type { i32 }

@"\01?pay@@3UPay@@A" = external addrspace(3) global %struct.Pay, align 4
@"\01?gh@@3IA" = external addrspace(3) global i32, align 4

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 0, i32 0, i32 0, i1 false)  ; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)
  %2 = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)
  %3 = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)
  %4 = call i32 @dx.op.threadIdInGroup.i32(i32 95, i32 0)  ; ThreadIdInGroup(component)
  %5 = icmp eq i32 %4, 0
  %6 = shl i32 %3, 2
  br i1 %5, label %7, label %10

; <label>:7                                       ; preds = %0
  %8 = add i32 %6, %2
  %9 = shl i32 %8, 4
  store i32 %9, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 1), align 4, !tbaa !12
  br label %10

; <label>:10                                      ; preds = %7, %0
  %11 = shl i32 %2, 2
  %12 = and i32 %4, 3
  %13 = or i32 %12, %11
  %14 = lshr i32 %4, 2
  %15 = add i32 %6, %14
  br label %16

; <label>:16                                      ; preds = %49, %10
  %17 = phi float [ 0.000000e+00, %10 ], [ %51, %49 ]
  %18 = phi i32 [ 0, %10 ], [ %52, %49 ]
  %19 = uitofp i32 %13 to float
  %20 = fadd fast float %19, 5.000000e-01
  %21 = fmul fast float %20, 0x3FC99999A0000000
  %22 = fadd fast float %21, 0xBFF99999A0000000
  %23 = uitofp i32 %18 to float
  %24 = fmul fast float %23, 0x3FB99999A0000000
  %25 = fadd fast float %22, %24
  %26 = uitofp i32 %15 to float
  %27 = fadd fast float %26, 5.000000e-01
  %28 = fmul fast float %27, 0x3FC99999A0000000
  %29 = fadd fast float %28, 0xBFF99999A0000000
  %30 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %30, %dx.types.Handle %1, i32 0, i32 255, float %25, float %29, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %31 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %30)  ; RayQuery_Proceed(rayQueryHandle)
  %32 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %30)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %33 = icmp eq i32 %32, 1
  br i1 %33, label %34, label %40

; <label>:34                                      ; preds = %16
  %35 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %30)  ; RayQuery_CommittedRayT(rayQueryHandle)
  %36 = fmul fast float %35, 0x400D9999A0000000
  %37 = uitofp i32 %4 to float
  %38 = fmul fast float %37, 0x3FB99999A0000000
  %39 = fadd fast float %36, %38
  br label %49

; <label>:40                                      ; preds = %16
  %41 = mul i32 %2, 5
  %42 = mul i32 %3, 11
  %43 = add i32 %42, %41
  %44 = mul i32 %4, 3
  %45 = add i32 %43, %44
  %46 = add i32 %45, %18
  %47 = uitofp i32 %46 to float
  %48 = fmul fast float %47, 0x3FAE1E1E20000000
  br label %49

; <label>:49                                      ; preds = %40, %34
  %50 = phi float [ %39, %34 ], [ %48, %40 ]
  %51 = fadd fast float %50, %17
  %52 = add i32 %18, 1
  %53 = urem i32 %4, 3
  %54 = add nuw nsw i32 %53, 1
  %55 = icmp ult i32 %52, %54
  br i1 %55, label %16, label %56

; <label>:56                                      ; preds = %49
  %57 = call float @dx.op.unary.f32(i32 22, float %51)  ; Frc(value)
  %58 = getelementptr %struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 0, i32 %4
  store float %57, float addrspace(3)* %58, align 4, !tbaa !16
  br i1 %5, label %59, label %70

; <label>:59                                      ; preds = %56
  %60 = add i32 %3, %2
  %61 = and i32 %60, 3
  %62 = add nuw nsw i32 %61, 1
  store i32 %62, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 2), align 4, !tbaa !12
  br i1 %33, label %63, label %68

; <label>:63                                      ; preds = %59
  %64 = mul i32 %2, 3
  %65 = add i32 %64, %3
  %66 = and i32 %65, 3
  %67 = add nuw nsw i32 %66, 1
  br label %68

; <label>:68                                      ; preds = %63, %59
  %69 = phi i32 [ %67, %63 ], [ 2, %59 ]
  store i32 %69, i32 addrspace(3)* @"\01?gh@@3IA", align 4, !tbaa !12
  br label %70

; <label>:70                                      ; preds = %68, %56
  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)
  %71 = load i32, i32 addrspace(3)* @"\01?gh@@3IA", align 4, !tbaa !12
  %72 = load i32, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 2), align 4, !tbaa !12
  call void @dx.op.dispatchMesh.struct.Pay(i32 173, i32 %72, i32 %71, i32 1, %struct.Pay addrspace(3)* nonnull @"\01?pay@@3UPay@@A")  ; DispatchMesh(threadGroupCountX,threadGroupCountY,threadGroupCountZ,payload)
  ret void
}

; Function Attrs: nounwind readnone
declare i32 @dx.op.threadIdInGroup.i32(i32, i32) #0

; Function Attrs: nounwind readnone
declare i32 @dx.op.groupId.i32(i32, i32) #0

; Function Attrs: nounwind readnone
declare float @dx.op.unary.f32(i32, float) #0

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
!10 = !{!11, i32 72}
!11 = !{i32 16, i32 1, i32 1}
!12 = !{!13, !13, i64 0}
!13 = !{!"int", !14, i64 0}
!14 = !{!"omnipotent char", !15, i64 0}
!15 = !{!"Simple C/C++ TBAA"}
!16 = !{!17, !17, i64 0}
!17 = !{!"float", !14, i64 0}
