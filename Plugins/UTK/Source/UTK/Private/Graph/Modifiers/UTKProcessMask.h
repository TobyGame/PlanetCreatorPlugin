#pragma once

#include "CoreMinimal.h"
#include "Graph/Compute/UTKComputePlan.h"
#include "Graph/Nodes/UTKNodeExecutionTypes.h"

class UUTKNode;

namespace UTKProcessMask
{
	void RegisterOperator();
	void RegisterGpuKernel();

	float ComputeWeight(float MaskValue, float Influence, bool bHasMask, bool bInvertMask);
	float Composite(float Reference, float Raw, float Weight, bool bWeightOutput);
	bool AppendToPlan(const UUTKNode& Node, FUTKComputePlan& Plan, FUTKLogicalFieldHandle ReferenceField, FUTKLogicalFieldHandle MaskField, TArray<FUTKLogicalFieldHandle>& InOutOutputs, FString& OutError);
	bool ApplyReference(const UUTKNode& Node, const FUTKNodeInput& ReferenceInput, const FUTKNodeInput& MaskInput, TArray<FUTKNodeOutput>& InOutOutputs, FString& OutError);
}