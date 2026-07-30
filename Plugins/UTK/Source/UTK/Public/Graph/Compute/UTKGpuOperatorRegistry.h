#pragma once

#include "CoreMinimal.h"
#include "Graph/Compute/UTKComputePlan.h"
#include "RenderGraphResources.h"

struct FUTKGpuOperatorEmitContext
{
	FRDGBuilder& GraphBuilder;

	const FUTKComputePlanOperation& Operation;

	TConstArrayView<FRDGTextureRef> Inputs;
	TConstArrayView<FRDGTextureRef> Outputs;
};

using FUTKGpuOperatorEmitFunction = bool (*)(const FUTKGpuOperatorEmitContext& Context, FString& OutError);

/**
 * Maps reusable logical operator ids to GPU pass emitters.
 * 
 * Nodes never access this registry. The GPU compute executor resolves an
 * operator id and invokes its registered implementation.
 */
class FUTKGpuOperatorRegistry
{
public:
	static FUTKGpuOperatorRegistry& Get();

	bool RegisterEmitter(FName OperatorId, FUTKGpuOperatorEmitFunction EmitFunction);

	FUTKGpuOperatorEmitFunction FindEmitter(FName OperatorId) const;

	void Clear();

private:
	TMap<FName, FUTKGpuOperatorEmitFunction> Emitters;
};