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
; shader hash: d89061fbba87d822de1764a6de160a2e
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
%dx.types.ResBind = type { i32, i32, i32, i8 }
%dx.types.ResourceProperties = type { i32, i32 }
%struct.RaytracingAccelerationStructure = type { i32 }

@"\01?pay@@3UPay@@A" = external addrspace(3) global %struct.Pay, align 4
@"\01?gh@@3IA" = external addrspace(3) global i32, align 4

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind zeroinitializer, i32 0, i1 false)  ; CreateHandleFromBinding(bind,index,nonUniformIndex)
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
  %16 = uitofp i32 %13 to float
  %17 = fadd fast float %16, 5.000000e-01
  %18 = fmul fast float %17, 0x3FC99999A0000000
  %19 = fadd fast float %18, 0xBFF99999A0000000
  %20 = uitofp i32 %15 to float
  %21 = fadd fast float %20, 5.000000e-01
  %22 = fmul fast float %21, 0x3FC99999A0000000
  %23 = fadd fast float %22, 0xBFF99999A0000000
  %24 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  %25 = call %dx.types.Handle @dx.op.annotateHandle(i32 216, %dx.types.Handle %1, %dx.types.ResourceProperties { i32 16, i32 0 })  ; AnnotateHandle(res,props)  resource: RTAccelerationStructure
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %24, %dx.types.Handle %25, i32 0, i32 255, float %19, float %23, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %26 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %24)  ; RayQuery_Proceed(rayQueryHandle)
  %27 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %24)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %28 = icmp eq i32 %27, 1
  br i1 %28, label %29, label %35

; <label>:29                                      ; preds = %10
  %30 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %24)  ; RayQuery_CommittedRayT(rayQueryHandle)
  %31 = fmul fast float %30, 0x400D9999A0000000
  %32 = uitofp i32 %4 to float
  %33 = fmul fast float %32, 0x3FB99999A0000000
  %34 = fadd fast float %31, %33
  br label %43

; <label>:35                                      ; preds = %10
  %36 = mul i32 %2, 5
  %37 = mul i32 %3, 11
  %38 = add i32 %37, %36
  %39 = mul i32 %4, 3
  %40 = add i32 %38, %39
  %41 = uitofp i32 %40 to float
  %42 = fmul fast float %41, 0x3FAE1E1E20000000
  br label %43

; <label>:43                                      ; preds = %35, %29
  %44 = phi float [ %34, %29 ], [ %42, %35 ]
  %45 = call float @dx.op.unary.f32(i32 22, float %44)  ; Frc(value)
  %46 = getelementptr %struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 0, i32 %4
  store float %45, float addrspace(3)* %46, align 4, !tbaa !16
  br i1 %5, label %47, label %58

; <label>:47                                      ; preds = %43
  %48 = add i32 %3, %2
  %49 = and i32 %48, 3
  %50 = add nuw nsw i32 %49, 1
  store i32 %50, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 2), align 4, !tbaa !12
  br i1 %28, label %51, label %56

; <label>:51                                      ; preds = %47
  %52 = mul i32 %2, 3
  %53 = add i32 %52, %3
  %54 = and i32 %53, 3
  %55 = add nuw nsw i32 %54, 1
  br label %56

; <label>:56                                      ; preds = %51, %47
  %57 = phi i32 [ %55, %51 ], [ 2, %47 ]
  store i32 %57, i32 addrspace(3)* @"\01?gh@@3IA", align 4, !tbaa !12
  br label %58

; <label>:58                                      ; preds = %56, %43
  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)
  %59 = load i32, i32 addrspace(3)* @"\01?gh@@3IA", align 4, !tbaa !12
  %60 = load i32, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 2), align 4, !tbaa !12
  call void @dx.op.dispatchMesh.struct.Pay(i32 173, i32 %60, i32 %59, i32 1, %struct.Pay addrspace(3)* nonnull @"\01?pay@@3UPay@@A")  ; DispatchMesh(threadGroupCountX,threadGroupCountY,threadGroupCountZ,payload)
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

; Function Attrs: nounwind readnone
declare %dx.types.Handle @dx.op.annotateHandle(i32, %dx.types.Handle, %dx.types.ResourceProperties) #0

; Function Attrs: nounwind readnone
declare %dx.types.Handle @dx.op.createHandleFromBinding(i32, %dx.types.ResBind, i32, i1) #0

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
!1 = !{i32 1, i32 6}
!2 = !{i32 1, i32 10}
!3 = !{!"as", i32 6, i32 6}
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
