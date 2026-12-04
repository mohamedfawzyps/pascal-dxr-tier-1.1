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
; shader hash: 02cd417d6ee733c65ae1da6bfb0a5c42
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
  br label %19

; <label>:16                                      ; preds = %53
  %17 = call float @dx.op.unary.f32(i32 22, float %55)  ; Frc(value)
  %18 = getelementptr %struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 0, i32 %4
  store float %17, float addrspace(3)* %18, align 4, !tbaa !16
  br i1 %5, label %60, label %71

; <label>:19                                      ; preds = %53, %10
  %20 = phi float [ 0.000000e+00, %10 ], [ %55, %53 ]
  %21 = phi i32 [ 0, %10 ], [ %56, %53 ]
  %22 = uitofp i32 %13 to float
  %23 = fadd fast float %22, 5.000000e-01
  %24 = fmul fast float %23, 0x3FC99999A0000000
  %25 = fadd fast float %24, 0xBFF99999A0000000
  %26 = uitofp i32 %21 to float
  %27 = fmul fast float %26, 0x3FB99999A0000000
  %28 = fadd fast float %25, %27
  %29 = uitofp i32 %15 to float
  %30 = fadd fast float %29, 5.000000e-01
  %31 = fmul fast float %30, 0x3FC99999A0000000
  %32 = fadd fast float %31, 0xBFF99999A0000000
  %33 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  %34 = call %dx.types.Handle @dx.op.annotateHandle(i32 216, %dx.types.Handle %1, %dx.types.ResourceProperties { i32 16, i32 0 })  ; AnnotateHandle(res,props)  resource: RTAccelerationStructure
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %33, %dx.types.Handle %34, i32 0, i32 255, float %28, float %32, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %35 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %33)  ; RayQuery_Proceed(rayQueryHandle)
  %36 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %33)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %37 = icmp eq i32 %36, 1
  br i1 %37, label %38, label %44

; <label>:38                                      ; preds = %19
  %39 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %33)  ; RayQuery_CommittedRayT(rayQueryHandle)
  %40 = fmul fast float %39, 0x400D9999A0000000
  %41 = uitofp i32 %4 to float
  %42 = fmul fast float %41, 0x3FB99999A0000000
  %43 = fadd fast float %40, %42
  br label %53

; <label>:44                                      ; preds = %19
  %45 = mul i32 %2, 5
  %46 = mul i32 %3, 11
  %47 = add i32 %46, %45
  %48 = mul i32 %4, 3
  %49 = add i32 %47, %48
  %50 = add i32 %49, %21
  %51 = uitofp i32 %50 to float
  %52 = fmul fast float %51, 0x3FAE1E1E20000000
  br label %53

; <label>:53                                      ; preds = %44, %38
  %54 = phi float [ %43, %38 ], [ %52, %44 ]
  %55 = fadd fast float %54, %20
  %56 = add i32 %21, 1
  %57 = urem i32 %4, 3
  %58 = add nuw nsw i32 %57, 1
  %59 = icmp ult i32 %56, %58
  br i1 %59, label %19, label %16

; <label>:60                                      ; preds = %16
  %61 = add i32 %3, %2
  %62 = and i32 %61, 3
  %63 = add nuw nsw i32 %62, 1
  store i32 %63, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 2), align 4, !tbaa !12
  br i1 %37, label %64, label %69

; <label>:64                                      ; preds = %60
  %65 = mul i32 %2, 3
  %66 = add i32 %65, %3
  %67 = and i32 %66, 3
  %68 = add nuw nsw i32 %67, 1
  br label %69

; <label>:69                                      ; preds = %64, %60
  %70 = phi i32 [ %68, %64 ], [ 2, %60 ]
  store i32 %70, i32 addrspace(3)* @"\01?gh@@3IA", align 4, !tbaa !12
  br label %71

; <label>:71                                      ; preds = %69, %16
  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)
  %72 = load i32, i32 addrspace(3)* @"\01?gh@@3IA", align 4, !tbaa !12
  %73 = load i32, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 2), align 4, !tbaa !12
  call void @dx.op.dispatchMesh.struct.Pay(i32 173, i32 %73, i32 %72, i32 1, %struct.Pay addrspace(3)* nonnull @"\01?pay@@3UPay@@A")  ; DispatchMesh(threadGroupCountX,threadGroupCountY,threadGroupCountZ,payload)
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
