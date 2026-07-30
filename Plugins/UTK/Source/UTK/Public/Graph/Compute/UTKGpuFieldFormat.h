#pragma once

#include "Graph/Compute/UTKFieldDescriptor.h"
#include "PixelFormat.h"

namespace UTKGpuFieldFormat
{
	inline bool ResolvePixelFormat(const FUTKFieldDescriptor& Descriptor, EPixelFormat& OutFormat, FString& OutError)
	{
		if (!Descriptor.IsValid())
		{
			OutError = TEXT("Cannot resolve an invalid UTK field descriptor.");
			return false;
		}

		if (Descriptor.ValueType == EUTKFieldType::Integer)
		{
			OutFormat = PF_R32_UINT;
			return true;
		}

		const bool bUseFloat16 = Descriptor.Precision == EUTKFieldPrecision::Float16;

		switch (Descriptor.ValueType)
		{
		case EUTKFieldType::Scalar:
			OutFormat = bUseFloat16 ? PF_R16F : PF_R32_FLOAT;
			return true;

		case EUTKFieldType::Vector2:
			OutFormat = bUseFloat16 ? PF_G16R16F : PF_G32R32F;
			return true;

		case EUTKFieldType::Vector3:
		case EUTKFieldType::Color:
			OutFormat = bUseFloat16 ? PF_FloatRGBA : PF_A32B32G32R32F;
			return true;

		default:
			OutError = TEXT("The UTK field type cannot currently be mapped to GPU format");
			return false;
		}
	}
}