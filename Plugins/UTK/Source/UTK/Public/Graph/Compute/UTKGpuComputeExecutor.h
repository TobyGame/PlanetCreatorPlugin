#pragma once

#include "CoreMinimal.h"
#include "Graph/Compute/UTKComputePlan.h"
#include "Graph/Compute/UTKGpuFieldSurface.h"

/**
 * Persistent surface produced by one compute-plan execution.
 */
class FUTKGpuComputeResult
{
public:
	void SetPersistentField(FUTKLogicalFieldHandle Field, const TSharedPtr<FUTKGpuFieldSurface>& Surface)
	{
		if (Field.IsValid() && Surface.IsValid())
			PersistentFields.Add(Field.Index, Surface);
	}

	TSharedPtr<FUTKGpuFieldSurface> FindPersistentField(FUTKLogicalFieldHandle Field) const
	{
		if (!Field.IsValid())
			return nullptr;

		if (const TSharedPtr<FUTKGpuFieldSurface>* Found = PersistentFields.Find(Field.Index))
			return *Found;

		return nullptr;
	}

private:
	TMap<int32, TSharedPtr<FUTKGpuFieldSurface>> PersistentFields;
};

class FUTKGpuComputeExecutor
{
public:
	/**
	 * Creates persistent output resources and queues one RDG graph.
	 * 
	 * Successful return means the graph was validated and submitted. GPU work
	 * remains asynchronous with the render thread.
	 */
	static bool Execute(const TSharedRef<FUTKComputePlan>& Plan, TSharedPtr<FUTKGpuComputeResult>& OutResult, FString& OutError);
};