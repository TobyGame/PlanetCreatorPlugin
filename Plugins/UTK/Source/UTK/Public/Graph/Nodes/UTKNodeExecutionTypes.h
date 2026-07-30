#pragma once

#include "CoreMinimal.h"
#include "Core/UTKTerrainTypes.h"

class UUTKNode;
class FUTKComputePlan;
class FUTKGpuComputeResult;

/**
 * Execution context shared by graph compilation and evaluation.
 */
struct UTK_API FUTKNodeExecutionContext
{
	int32 ResolutionX = 0;
	int32 ResolutionY = 0;
	int32 Seed = 0;

	uint64 GraphRevision = 0;
	uint64 PreviewRevision = 0;

	TSharedPtr<FUTKComputePlan> CompiledPlan;
	TSharedPtr<FUTKGpuComputeResult> GpuComputeResult;

	FUTKNodeExecutionContext() = default;

	FUTKNodeExecutionContext(int32 InResolutionX, int32 InResolutionY, int32 InSeed)
		: ResolutionX(InResolutionX), ResolutionY(InResolutionY), Seed(InSeed)
	{}

	FORCEINLINE bool IsValid() const
	{
		return ResolutionX > 0 && ResolutionY > 0;
	}
};

/**
 * One input for a node: a pointer to a terrain package plus
 * a "default layer" name that the node should treat as the main channel
 * (usually "Height", but can be "Mask", "Sediment", etc.).
 */
struct UTK_API FUTKNodeInput
{
	/** Terrain package produced by an upstream node. May be null if input is unconnected. */
	TSharedPtr<FUTKTerrain> Terrain;

	/** Name of the main layer to use from this terrain (e.g., "Height", "Mask"). */
	FName DefaultLayerName = NAME_None;

	FUTKNodeInput() = default;

	FUTKNodeInput(const TSharedPtr<FUTKTerrain>& InTerrain, FName InDefaultLayerName = NAME_None)
		: Terrain(InTerrain), DefaultLayerName(InDefaultLayerName)
	{}

	/** Returns true if this input has a valid terrain package. */
	FORCEINLINE bool HasTerrain() const
	{
		return Terrain.IsValid() && Terrain->IsValid();
	}

	/** Try to get the default layer as const. Return nullptr if missing. */
	const FUTKLayer* FindDefaultLayer() const
	{
		if (!HasTerrain() || DefaultLayerName.IsNone())
			return nullptr;

		return Terrain->FindLayer(DefaultLayerName);
	}

	/** Try to get the default layer as mutable. Returns nullptr if missing. */
	FUTKLayer* FindDefaultLayer()
	{
		if (!HasTerrain() || DefaultLayerName.IsNone())
			return nullptr;

		return Terrain->FindLayer(DefaultLayerName);
	}
};

/**
 * One output of a node: a terrain package produced by the node plus
 * a "default layer" name that the corresponding output pin exposes
 * (e.g., "Height", "Sediment", "Flow", etc.).
 */
struct UTK_API FUTKNodeOutput
{
	/** Terrain package produced by this node. */
	TSharedPtr<FUTKTerrain> Terrain;

	/** Name of the main layer for this output pin */
	FName DefaultLayerName = NAME_None;

	FUTKNodeOutput() = default;

	FUTKNodeOutput(const TSharedPtr<FUTKTerrain>& InTerrain, FName InDefaultLayerName = NAME_None)
		: Terrain(InTerrain), DefaultLayerName(InDefaultLayerName)
	{}

	FORCEINLINE bool HasTerrain() const
	{
		return Terrain.IsValid() && Terrain->IsValid();
	}

	/** Try to get the default layer as const. Return nullptr if missing. */
	const FUTKLayer* FindDefaultLayer() const
	{
		if (!HasTerrain() || DefaultLayerName.IsNone())
			return nullptr;

		return Terrain->FindLayer(DefaultLayerName);
	}

	/** Try to get the default layer as mutable. Returns nullptr if missing. */
	FUTKLayer* FindDefaultLayer()
	{
		if (!HasTerrain() || DefaultLayerName.IsNone())
			return nullptr;

		return Terrain->FindLayer(DefaultLayerName);
	}
};