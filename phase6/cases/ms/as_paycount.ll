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
; shader hash: 2c02e2e59a1e98b3e960908c1f17aa83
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
; counts                                UAV    byte         r/w      U0             u0     1
;
target datalayout = "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64"
target triple = "dxil-ms-dx"

%struct.Pay = type { [16 x float], i32, i32 }
%dx.types.Handle = type { i8* }
%struct.RWByteAddressBuffer = type { i32 }

@"\01?pay@@3UPay@@A" = external addrspace(3) global %struct.Pay, align 4

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 1, i32 0, i32 0, i1 false)  ; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)
  %2 = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)
  %3 = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)
  %4 = call i32 @dx.op.threadIdInGroup.i32(i32 95, i32 0)  ; ThreadIdInGroup(component)
  %5 = icmp eq i32 %4, 0
  br i1 %5, label %6, label %8

; <label>:6                                       ; preds = %0
  %7 = call i32 @dx.op.atomicBinOp.i32(i32 78, %dx.types.Handle %1, i32 0, i32 0, i32 undef, i32 undef, i32 1)  ; AtomicBinOp(handle,atomicOp,offset0,offset1,offset2,newValue)
  br label %8

; <label>:8                                       ; preds = %6, %0
  %9 = mul i32 %2, 5
  %10 = mul i32 %3, 11
  %11 = add i32 %10, %9
  %12 = mul i32 %4, 3
  %13 = add i32 %11, %12
  %14 = uitofp i32 %13 to float
  %15 = fmul fast float %14, 0x3FAE1E1E20000000
  %16 = call float @dx.op.unary.f32(i32 22, float %15)  ; Frc(value)
  %17 = getelementptr %struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 0, i32 %4
  store float %16, float addrspace(3)* %17, align 4, !tbaa !11
  %18 = add i32 %3, %2
  %19 = and i32 %18, 3
  %20 = add nuw nsw i32 %19, 1
  %21 = mul i32 %2, 3
  %22 = add i32 %21, %3
  %23 = and i32 %22, 3
  %24 = add nuw nsw i32 %23, 1
  br i1 %5, label %25, label %29

; <label>:25                                      ; preds = %8
  %26 = shl i32 %3, 2
  %27 = add i32 %26, %2
  %28 = shl i32 %27, 4
  store i32 %28, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 1), align 4, !tbaa !15
  store i32 %20, i32 addrspace(3)* getelementptr inbounds (%struct.Pay, %struct.Pay addrspace(3)* @"\01?pay@@3UPay@@A", i32 0, i32 2), align 4, !tbaa !15
  br label %29

; <label>:29                                      ; preds = %25, %8
  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)
  call void @dx.op.dispatchMesh.struct.Pay(i32 173, i32 %20, i32 %24, i32 1, %struct.Pay addrspace(3)* nonnull @"\01?pay@@3UPay@@A")  ; DispatchMesh(threadGroupCountX,threadGroupCountY,threadGroupCountZ,payload)
  ret void
}

; Function Attrs: nounwind readnone
declare i32 @dx.op.threadIdInGroup.i32(i32, i32) #0

; Function Attrs: nounwind readnone
declare i32 @dx.op.groupId.i32(i32, i32) #0

; Function Attrs: nounwind
declare i32 @dx.op.atomicBinOp.i32(i32, %dx.types.Handle, i32, i32, i32, i32, i32) #1

; Function Attrs: nounwind readnone
declare float @dx.op.unary.f32(i32, float) #0

; Function Attrs: noduplicate nounwind
declare void @dx.op.barrier(i32, i32) #2

; Function Attrs: nounwind
declare void @dx.op.dispatchMesh.struct.Pay(i32, i32, i32, i32, %struct.Pay addrspace(3)*) #1

; Function Attrs: nounwind readonly
declare %dx.types.Handle @dx.op.createHandle(i32, i8, i32, i32, i1) #3

attributes #0 = { nounwind readnone }
attributes #1 = { nounwind }
attributes #2 = { noduplicate nounwind }
attributes #3 = { nounwind readonly }

!llvm.ident = !{!0}
!dx.version = !{!1}
!dx.valver = !{!2}
!dx.shaderModel = !{!3}
!dx.resources = !{!4}
!dx.entryPoints = !{!7}

!0 = !{!"dxcoob 1.10.2605.37 (c4d8f4f99)"}
!1 = !{i32 1, i32 5}
!2 = !{i32 1, i32 10}
!3 = !{!"as", i32 6, i32 5}
!4 = !{null, !5, null, null}
!5 = !{!6}
!6 = !{i32 0, %struct.RWByteAddressBuffer* undef, !"", i32 0, i32 0, i32 1, i32 11, i1 false, i1 false, i1 false, null}
!7 = !{void ()* @main, !"main", null, !4, !8}
!8 = !{i32 0, i64 16, i32 10, !9}
!9 = !{!10, i32 72}
!10 = !{i32 16, i32 1, i32 1}
!11 = !{!12, !12, i64 0}
!12 = !{!"float", !13, i64 0}
!13 = !{!"omnipotent char", !14, i64 0}
!14 = !{!"Simple C/C++ TBAA"}
!15 = !{!16, !16, i64 0}
!16 = !{!"int", !13, i64 0}
