#pragma once

#include "CoreMinimal.h"

namespace UTKGpuKernelIds
{
	inline const FName& GeneratorConstant()
	{
		static const FName Id(TEXT("UTK.Kernel.Generator.Constant"));
		return Id;
	}

	inline const FName& PointwiseLerp()
	{
		static const FName Id(TEXT("UTK.Kernel.Pointwise.Lerp"));
		return Id;
	}

	inline const FName& PointwiseMultiOutput()
	{
		static const FName Id(TEXT("UTK.Kernel.Pointwise.MultiOutput"));
		return Id;
	}

	inline const FName& PointwiseProcessMask()
	{
		static const FName Id(TEXT("UTK.Kernel.Pointwise.ProcessMask"));
		return Id;
	}
}