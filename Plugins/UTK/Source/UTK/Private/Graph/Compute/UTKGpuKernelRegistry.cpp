#include "Graph/Compute/UTKGpuKernelRegistry.h"

#include "Core/UTKLogger.h"

FUTKGpuKernelRegistry& FUTKGpuKernelRegistry::Get()
{
	static FUTKGpuKernelRegistry Instance;
	return Instance;
}

bool FUTKGpuKernelRegistry::RegisterKernel(FName KernelId, FUTKGpuKernelEmitFunction EmitFunction)
{
	if (KernelId.IsNone() || !EmitFunction)
	{
		UE_LOG(LogUTKEditor, Error, TEXT("[UTK] Refused invalid GPU kernel registration."));
		return false;
	}

	if (Kernels.Contains(KernelId))
	{
		UE_LOG(LogUTKEditor, Error, TEXT("[UTK] Duplicate GPU kernel registration: %s"), *KernelId.ToString());
		return false;
	}

	Kernels.Add(KernelId, EmitFunction);
	return true;
}

FUTKGpuKernelEmitFunction FUTKGpuKernelRegistry::FindKernel(FName KernelId) const
{
	if (const FUTKGpuKernelEmitFunction* Found = Kernels.Find(KernelId))
	{
		return *Found;
	}

	return nullptr;
}

void FUTKGpuKernelRegistry::Clear()
{
	Kernels.Empty();
}