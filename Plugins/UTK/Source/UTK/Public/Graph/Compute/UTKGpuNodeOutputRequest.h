#pragma once

#include "CoreMinimal.h"
#include "Graph/Compute/UTKGpuComputeExecutor.h"


/**
 * Owns the resources and copied identity of one selected GPU output.
 * 
 * Create and inspect this request on the game thread.
 */
struct UTK_API FUTKGpuNodeOutputRequest
{
	FGuid NodeGuid;

	FName OutputPinName = NAME_None;
	FName LayerName = NAME_None;

	TSharedPtr<FUTKGpuComputeResult> Execution;
	TSharedPtr<FUTKGpuFieldSurface> Surface;

	/**
	 * Checks identity and allocated resources.
	 * 
	 * Read Execution->GetRenderOutcome() for render-side progress.
	 */
	bool HasResources() const
	{
		return NodeGuid.IsValid()
			&& !OutputPinName.IsNone()
			&& !LayerName.IsNone()
			&& Execution.IsValid()
			&& Surface.IsValid()
			&& Surface->IsValid();
	}
};