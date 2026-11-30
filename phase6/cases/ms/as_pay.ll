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
; shader hash: 8db05946279feb23a96b0700ddc84813
;
; Pipeline Runtime Information: 
;
;PSVRuntimeInfo:
; Amplification Shader
; NumThreads=(16,1,1)
; NumBytesGroupSharedMemory: 72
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
;
target datalayout = "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64"
target triple = "dxil-ms-dx"

%struct.Pay = type { [16 x float], i32, i32 }

@"\01?pay@@3UPay@@A" = external addrspace(3) global %struct.Pay, align 4

define void @main() {
  %1 = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)
  %2 = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)
  %3 = call i32 @dx.op.threadIdInGroup.i32(i32 95, i32 0)  ; ThreadIdInGroup(component)
  %4 = mul i32 %1, 5
  %5 = mul i32 %2, 11
  %6 = add i32 %5, %4
  %7 = mul i32 %3, 3
  %8 = add i32 %6, %7
  %9 = uitofp i32 %8 to float
  %10 = fmul fast float %9, 0x3FAE1E1E20000000
  %11 = call float @dx.op.unary.f32(i32 22, float %10)  ; Frc(value)
  %12 = getelementptr %struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 0, i32 %3
  store float %11, float addrspace(3)* %12, align 4, !tbaa !8
  %13 = add i32 %2, %1
  %14 = and i32 %13, 3
  %15 = add nuw nsw i32 %14, 1
  %16 = mul i32 %1, 3
  %17 = add i32 %16, %2
  %18 = and i32 %17, 3
  %19 = add nuw nsw i32 %18, 1
  %20 = icmp eq i32 %3, 0
  br i1 %20, label %21, label %25

; <label>:21                                      ; preds = %0
  %22 = shl i32 %2, 2
  %23 = add i32 %22, %1
  %24 = shl i32 %23, 4
  store i32 %24, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 1), align 4, !tbaa !12
  store i32 %15, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 2), align 4, !tbaa !12
  br label %25

; <label>:25                                      ; preds = %21, %0
  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)
  call void @dx.op.dispatchMesh.struct.Pay(i32 173, i32 %15, i32 %19, i32 1, %struct.Pay addrspace(3)* nonnull @"\01?pay@@3UPay@@A")  ; DispatchMesh(threadGroupCountX,threadGroupCountY,threadGroupCountZ,payload)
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
declare void @dx.op.dispatchMesh.struct.Pay(i32, i32, i32, i32, %struct.Pay addrspace(3)*) #2

attributes #0 = { nounwind readnone }
attributes #1 = { noduplicate nounwind }
attributes #2 = { nounwind }

!llvm.ident = !{!0}
!dx.version = !{!1}
!dx.valver = !{!2}
!dx.shaderModel = !{!3}
!dx.entryPoints = !{!4}

!0 = !{!"dxcoob 1.10.2605.37 (c4d8f4f99)"}
!1 = !{i32 1, i32 5}
!2 = !{i32 1, i32 10}
!3 = !{!"as", i32 6, i32 5}
!4 = !{void ()* @main, !"main", null, null, !5}
!5 = !{i32 10, !6}
!6 = !{!7, i32 72}
!7 = !{i32 16, i32 1, i32 1}
!8 = !{!9, !9, i64 0}
!9 = !{!"float", !10, i64 0}
!10 = !{!"omnipotent char", !11, i64 0}
!11 = !{!"Simple C/C++ TBAA"}
!12 = !{!13, !13, i64 0}
!13 = !{!"int", !10, i64 0}
