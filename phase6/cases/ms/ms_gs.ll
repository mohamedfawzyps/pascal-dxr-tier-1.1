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
; SV_Position              0   xyzw        0      POS   float   xyzw
; TEXCOORD                 0   xyzw        1     NONE   float   xyzw
;
; shader hash: 5d740414e2ca24726acb50e380f93ae1
;
; Pipeline Runtime Information: 
;
;PSVRuntimeInfo:
; Mesh Shader
; MeshOutputTopology=triangle
; NumThreads=(4,1,1)
; NumBytesGroupSharedMemory: 96
; MinimumExpectedWaveLaneCount: 0
; MaximumExpectedWaveLaneCount: 4294967295
; UsesViewID: false
; SigInputElements: 0
; SigOutputElements: 2
; SigPatchConstOrPrimElements: 0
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
; Number of inputs: 0, outputs: 8, primitive outputs: 0
; Outputs dependent on ViewId: {  }
; Primitive Outputs dependent on ViewId: {  }
; Inputs contributing to computation of Outputs:
; Inputs contributing to computation of Primitive Outputs:
;
target datalayout = "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-f32:32-f64:64-n8:16:32:64"
target triple = "dxil-ms-dx"

%dx.types.Handle = type { i8* }
%struct.RaytracingAccelerationStructure = type { i32 }

@"\01?corner@@3PAV?$vector@M$01@@A.v.1dim" = addrspace(3) global [8 x float] undef, align 4
@"\01?res@@3PAV?$vector@M$03@@A.v.1dim" = addrspace(3) global [16 x float] undef, align 4

define void @main() {
  %1 = call %dx.types.Handle @dx.op.createHandle(i32 57, i8 0, i32 0, i32 0, i1 false)  ; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)
  %2 = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)
  %3 = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)
  %4 = call i32 @dx.op.threadIdInGroup.i32(i32 95, i32 0)  ; ThreadIdInGroup(component)
  %5 = and i32 %4, 1
  %6 = add i32 %5, %2
  %7 = uitofp i32 %6 to float
  %8 = lshr i32 %4, 1
  %9 = add i32 %8, %3
  %10 = uitofp i32 %9 to float
  %11 = fmul fast float %7, 0x3FBCCCCCC0000000
  %12 = fmul fast float %10, 0x3FBCCCCCC0000000
  %13 = fadd fast float %11, 0xBFECCCCCC0000000
  %14 = fadd fast float %12, 0xBFECCCCCC0000000
  %15 = mul i32 %4, 2
  %16 = add i32 0, %15
  %17 = getelementptr [8 x float], [8 x float] addrspace(3)* @"\01?corner@@3PAV?$vector@M$01@@A.v.1dim", i32 0, i32 %16
  store float %13, float addrspace(3)* %17, align 4
  %18 = mul i32 %4, 2
  %19 = add i32 1, %18
  %20 = getelementptr [8 x float], [8 x float] addrspace(3)* @"\01?corner@@3PAV?$vector@M$01@@A.v.1dim", i32 0, i32 %19
  store float %14, float addrspace(3)* %20, align 4
  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)
  %21 = add i32 %4, 1
  %22 = and i32 %21, 3
  %23 = mul i32 %22, 2
  %24 = add i32 0, %23
  %25 = getelementptr [8 x float], [8 x float] addrspace(3)* @"\01?corner@@3PAV?$vector@M$01@@A.v.1dim", i32 0, i32 %24
  %26 = load float, float addrspace(3)* %25, align 4
  %27 = mul i32 %22, 2
  %28 = add i32 1, %27
  %29 = getelementptr [8 x float], [8 x float] addrspace(3)* @"\01?corner@@3PAV?$vector@M$01@@A.v.1dim", i32 0, i32 %28
  %30 = load float, float addrspace(3)* %29, align 4
  %31 = fmul fast float %26, 0x3FF99999A0000000
  %32 = fmul fast float %30, 0x3FF99999A0000000
  %33 = and i32 %3, 1
  %34 = uitofp i32 %33 to float
  %35 = fmul fast float %34, 0x3FB99999A0000000
  %36 = fadd fast float %32, %35
  %37 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)  ; AllocateRayQuery(constRayFlags)
  call void @dx.op.rayQuery_TraceRayInline(i32 179, i32 %37, %dx.types.Handle %1, i32 0, i32 255, float %31, float %36, float 2.000000e+00, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float -1.000000e+00, float 1.000000e+01)  ; RayQuery_TraceRayInline(rayQueryHandle,accelerationStructure,rayFlags,instanceInclusionMask,origin_X,origin_Y,origin_Z,tMin,direction_X,direction_Y,direction_Z,tMax)
  %38 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %37)  ; RayQuery_Proceed(rayQueryHandle)
  %39 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %37)  ; RayQuery_CommittedStatus(rayQueryHandle)
  %40 = icmp eq i32 %39, 1
  br i1 %40, label %41, label %43

; <label>:41                                      ; preds = %0
  %42 = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %37)  ; RayQuery_CommittedRayT(rayQueryHandle)
  br label %43

; <label>:43                                      ; preds = %41, %0
  %44 = phi float [ %42, %41 ], [ -1.000000e+00, %0 ]
  br i1 %40, label %45, label %47

; <label>:45                                      ; preds = %43
  %46 = call float @dx.op.rayQuery_StateVector.f32(i32 194, i32 %37, i8 0)  ; RayQuery_CommittedTriangleBarycentrics(rayQueryHandle,component)
  br label %47

; <label>:47                                      ; preds = %45, %43
  %48 = phi float [ %46, %45 ], [ 0.000000e+00, %43 ]
  %49 = uitofp i32 %4 to float
  %50 = uitofp i32 %2 to float
  %51 = mul i32 %4, 4
  %52 = add i32 0, %51
  %53 = getelementptr [16 x float], [16 x float] addrspace(3)* @"\01?res@@3PAV?$vector@M$03@@A.v.1dim", i32 0, i32 %52
  store float %44, float addrspace(3)* %53, align 4
  %54 = mul i32 %4, 4
  %55 = add i32 1, %54
  %56 = getelementptr [16 x float], [16 x float] addrspace(3)* @"\01?res@@3PAV?$vector@M$03@@A.v.1dim", i32 0, i32 %55
  store float %48, float addrspace(3)* %56, align 4
  %57 = mul i32 %4, 4
  %58 = add i32 2, %57
  %59 = getelementptr [16 x float], [16 x float] addrspace(3)* @"\01?res@@3PAV?$vector@M$03@@A.v.1dim", i32 0, i32 %58
  store float %49, float addrspace(3)* %59, align 4
  %60 = mul i32 %4, 4
  %61 = add i32 3, %60
  %62 = getelementptr [16 x float], [16 x float] addrspace(3)* @"\01?res@@3PAV?$vector@M$03@@A.v.1dim", i32 0, i32 %61
  store float %50, float addrspace(3)* %62, align 4
  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)
  call void @dx.op.setMeshOutputCounts(i32 168, i32 4, i32 2)  ; SetMeshOutputCounts(numVertices,numPrimitives)
  %63 = load float, float addrspace(3)* %17, align 4
  %64 = load float, float addrspace(3)* %20, align 4
  %65 = add i32 %4, 3
  %66 = and i32 %65, 3
  %67 = mul i32 %66, 4
  %68 = add i32 0, %67
  %69 = getelementptr [16 x float], [16 x float] addrspace(3)* @"\01?res@@3PAV?$vector@M$03@@A.v.1dim", i32 0, i32 %68
  %70 = load float, float addrspace(3)* %69, align 4
  %71 = mul i32 %66, 4
  %72 = add i32 1, %71
  %73 = getelementptr [16 x float], [16 x float] addrspace(3)* @"\01?res@@3PAV?$vector@M$03@@A.v.1dim", i32 0, i32 %72
  %74 = load float, float addrspace(3)* %73, align 4
  %75 = mul i32 %66, 4
  %76 = add i32 2, %75
  %77 = getelementptr [16 x float], [16 x float] addrspace(3)* @"\01?res@@3PAV?$vector@M$03@@A.v.1dim", i32 0, i32 %76
  %78 = load float, float addrspace(3)* %77, align 4
  %79 = mul i32 %66, 4
  %80 = add i32 3, %79
  %81 = getelementptr [16 x float], [16 x float] addrspace(3)* @"\01?res@@3PAV?$vector@M$03@@A.v.1dim", i32 0, i32 %80
  %82 = load float, float addrspace(3)* %81, align 4
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 0, float %63, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 1, float %64, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 2, float 5.000000e-01, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 0, i32 0, i8 3, float 1.000000e+00, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 0, float %70, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 1, float %74, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 2, float %78, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  call void @dx.op.storeVertexOutput.f32(i32 171, i32 1, i32 0, i8 3, float %82, i32 %4)  ; StoreVertexOutput(outputSigId,rowIndex,colIndex,value,vertexIndex)
  %83 = icmp ult i32 %4, 2
  br i1 %83, label %84, label %89

; <label>:84                                      ; preds = %47
  %85 = icmp eq i32 %4, 0
  %86 = zext i1 %85 to i32
  %87 = xor i32 %86, 1
  %88 = select i1 %85, i32 1, i32 3
  call void @dx.op.emitIndices(i32 169, i32 %4, i32 %87, i32 %88, i32 2)  ; EmitIndices(PrimitiveIndex,VertexIndex0,VertexIndex1,VertexIndex2)
  br label %89

; <label>:89                                      ; preds = %84, %47
  ret void
}

; Function Attrs: nounwind
declare void @dx.op.emitIndices(i32, i32, i32, i32, i32) #0

; Function Attrs: nounwind readnone
declare i32 @dx.op.threadIdInGroup.i32(i32, i32) #1

; Function Attrs: nounwind readnone
declare i32 @dx.op.groupId.i32(i32, i32) #1

; Function Attrs: nounwind
declare void @dx.op.storeVertexOutput.f32(i32, i32, i32, i8, float, i32) #0

; Function Attrs: noduplicate nounwind
declare void @dx.op.barrier(i32, i32) #2

; Function Attrs: nounwind
declare void @dx.op.setMeshOutputCounts(i32, i32, i32) #0

; Function Attrs: nounwind
declare i32 @dx.op.allocateRayQuery(i32, i32) #0

; Function Attrs: nounwind
declare void @dx.op.rayQuery_TraceRayInline(i32, i32, %dx.types.Handle, i32, i32, float, float, float, float, float, float, float, float) #0

; Function Attrs: nounwind readonly
declare float @dx.op.rayQuery_StateVector.f32(i32, i32, i8) #3

; Function Attrs: nounwind readonly
declare float @dx.op.rayQuery_StateScalar.f32(i32, i32) #3

; Function Attrs: nounwind readonly
declare i32 @dx.op.rayQuery_StateScalar.i32(i32, i32) #3

; Function Attrs: nounwind
declare i1 @dx.op.rayQuery_Proceed.i1(i32, i32) #0

; Function Attrs: nounwind readonly
declare %dx.types.Handle @dx.op.createHandle(i32, i8, i32, i32, i1) #3

attributes #0 = { nounwind }
attributes #1 = { nounwind readnone }
attributes #2 = { noduplicate nounwind }
attributes #3 = { nounwind readonly }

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
!3 = !{!"ms", i32 6, i32 5}
!4 = !{!5, null, null, null}
!5 = !{!6}
!6 = !{i32 0, %struct.RaytracingAccelerationStructure* undef, !"", i32 0, i32 0, i32 1, i32 16, i32 0, !7}
!7 = !{i32 0, i32 4}
!8 = !{[3 x i32] [i32 0, i32 8, i32 0]}
!9 = !{void ()* @main, !"main", !10, !4, !16}
!10 = !{null, !11, null}
!11 = !{!12, !15}
!12 = !{i32 0, !"SV_Position", i8 9, i8 3, !13, i8 4, i32 1, i8 4, i32 0, i8 0, !14}
!13 = !{i32 0}
!14 = !{i32 3, i32 15}
!15 = !{i32 1, !"TEXCOORD", i8 9, i8 0, !13, i8 2, i32 1, i8 4, i32 1, i8 0, !14}
!16 = !{i32 0, i64 33554432, i32 9, !17}
!17 = !{!18, i32 4, i32 2, i32 2, i32 0}
!18 = !{i32 4, i32 1, i32 1}
