#pragma once

#include "CoreMinimal.h"
#include "Graph/Compute/UTKComputePlan.h"
#include "RenderGraphResources.h"

struct FUTKGpuKernelEmitContext
{
	FRDGBuilder& GraphBuilder;

	const FUTKComputePlanOperation& Operation;

	TConstArrayView<FRDGTextureRef> Inputs;
	TConstArrayView<FRDGTextureRef> Outputs;
};

using FUTKGpuKernelEmitFunction = bool (*)(const FUTKGpuKernelEmitContext& Context, FString& OutError);

/**
 * Registry of physical GPU implementations.
 * 
 * This is intentionally keyed by kernel ID rather than node or operator ID.
 */
class FUTKGpuKernelRegistry
{
public:
	static FUTKGpuKernelRegistry& Get();

	bool RegisterKernel(FName KernelId, FUTKGpuKernelEmitFunction EmitFunction);

	FUTKGpuKernelEmitFunction FindKernel(FName KernelId) const;

	void Clear();

private:
	TMap<FName, FUTKGpuKernelEmitFunction> Kernels;
};