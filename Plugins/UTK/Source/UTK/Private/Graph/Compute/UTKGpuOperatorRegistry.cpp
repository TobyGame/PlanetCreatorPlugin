#include "Graph/Compute/UTKGpuOperatorRegistry.h"

#include "Core/UTKLogger.h"

FUTKGpuOperatorRegistry& FUTKGpuOperatorRegistry::Get()
{
	static FUTKGpuOperatorRegistry Instance;
	return Instance;
}

bool FUTKGpuOperatorRegistry::RegisterEmitter(FName OperatorId, FUTKGpuOperatorEmitFunction EmitFunction)
{
	if (OperatorId.IsNone() || !EmitFunction)
	{
		UE_LOG(LogUTKEditor, Error, TEXT("[UTK] Refused invalid GPU operator emitter registration."));
		return false;
	}

	if (Emitters.Contains(OperatorId))
	{
		UE_LOG(LogUTKEditor, Error, TEXT("[UTK] Duplicate GPU operator emitter: %s"), *OperatorId.ToString());
		return false;
	}

	Emitters.Add(OperatorId, EmitFunction);
	return true;
}

FUTKGpuOperatorEmitFunction FUTKGpuOperatorRegistry::FindEmitter(FName OperatorId) const
{
	if (const FUTKGpuOperatorEmitFunction* Found = Emitters.Find(OperatorId))
	{
		return *Found;
	}

	return nullptr;
}

void FUTKGpuOperatorRegistry::Clear()
{
	Emitters.Empty();
}