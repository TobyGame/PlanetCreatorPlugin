#pragma once

#include "CoreMinimal.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Graph/Compute/UTKFieldDescriptor.h"
#include "UObject/StrongObjectPtr.h"

class UTexture;

/**
 * Persistent GPU representation of a compiled UTK field.
 * 
 * Normal intermediate fields remain transient RDG resources. A persistent
 * surface is created only for a selected preview, cache, or future buidl output.
 */
class UTK_API FUTKGpuFieldSurface
{
public:
	static TSharedPtr<FUTKGpuFieldSurface> Create(const FUTKFieldDescriptor& Descriptor, FName DebugName, FString& OutError);

	bool IsValid() const;

	const FUTKFieldDescriptor& GetDescriptor() const { return FieldDescriptor; }

	UTexture* GetTexture() const;

	UTextureRenderTarget2D* GetRenderTarget() const;

private:
	TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget;
	FUTKFieldDescriptor FieldDescriptor;
};