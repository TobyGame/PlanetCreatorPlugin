#include "Graph/Compute/UTKGpuFieldSurface.h"

#include "Engine/Texture.h"
#include "Graph/Compute/UTKGpuFieldFormat.h"
#include "UObject/Package.h"

TSharedPtr<FUTKGpuFieldSurface> FUTKGpuFieldSurface::Create(const FUTKFieldDescriptor& Descriptor, FName DebugName, FString& OutError)
{
	check(IsInGameThread());

	OutError.Reset();

	if (!Descriptor.IsValid())
	{
		OutError = TEXT("Cannot create a persistent GPU surface from an invalid field descriptor.");
		return nullptr;
	}

	EPixelFormat PixelFormat = PF_Unknown;

	if (!UTKGpuFieldFormat::ResolvePixelFormat(Descriptor, PixelFormat, OutError))
		return nullptr;

	FString SafeObjectName = DebugName.IsNone() ? TEXT("UTKGpuField") : DebugName.ToString();

	SafeObjectName.ReplaceInline(TEXT("."), TEXT("_"));
	SafeObjectName.ReplaceInline(TEXT(" "), TEXT("_"));
	SafeObjectName.ReplaceInline(TEXT("|"), TEXT("_"));

	const FName BaseObjectName(*SafeObjectName);

	UTextureRenderTarget2D* NewRenderTarget = NewObject<UTextureRenderTarget2D>(
		GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UTextureRenderTarget2D::StaticClass(), BaseObjectName),
		RF_Transient);

	if (!NewRenderTarget)
	{
		OutError = TEXT("Failed to allocate a UTK GPU render target.");
		return nullptr;
	}

	NewRenderTarget->ClearColor = FLinearColor::Black;
	NewRenderTarget->bAutoGenerateMips = false;
	NewRenderTarget->bCanCreateUAV = true;
	NewRenderTarget->SRGB = false;

	NewRenderTarget->Filter = Descriptor.ValueType == EUTKFieldType::Integer ? TF_Nearest : TF_Bilinear;

	NewRenderTarget->AddressX = TA_Clamp;
	NewRenderTarget->AddressY = TA_Clamp;

	NewRenderTarget->InitCustomFormat(Descriptor.Domain.Width, Descriptor.Domain.Height, PixelFormat, false);

	NewRenderTarget->UpdateResourceImmediate(true);

	TSharedPtr<FUTKGpuFieldSurface> Surface = MakeShared<FUTKGpuFieldSurface>();

	Surface->RenderTarget = TStrongObjectPtr<UTextureRenderTarget2D>(NewRenderTarget);

	Surface->FieldDescriptor = Descriptor;

	return Surface;
}

bool FUTKGpuFieldSurface::IsValid() const
{
	return RenderTarget.IsValid() && FieldDescriptor.IsValid();
}

UTexture* FUTKGpuFieldSurface::GetTexture() const
{
	return RenderTarget.Get();
}

UTextureRenderTarget2D* FUTKGpuFieldSurface::GetRenderTarget() const
{
	return RenderTarget.Get();
}