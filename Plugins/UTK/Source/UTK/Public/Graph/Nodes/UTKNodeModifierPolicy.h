#pragma once

#include "CoreMinimal.h"


struct FUTKNodeDefinition;


/**
 * Native node-definition metadata
 * 
 * Describes modifier capabilities and output roles.
 * Editable settings and GPU resources belong elsewhere.
 * 
 * Unlisted outputs remain raw.
 */
struct UTK_API FUTKNodeModifierPolicy
{
	/** Required scalar input providing the original terrain */
	FName ReferenceInputPin = NAME_None;

	/** Scalar output receiving the stack and reference composite */
	FName PrimaryOutputPin = NAME_None;

	/** Scalar outputs multiplied by the final influence weight */
	TArray<FName> WeightedOutputPins;

	static FUTKNodeModifierPolicy Terrain(FName InReferenceInputPin, FName InPrimaryOutputPin)
	{
		FUTKNodeModifierPolicy Policy;
		Policy.ReferenceInputPin = InReferenceInputPin;
		Policy.PrimaryOutputPin = InPrimaryOutputPin;
		return Policy;
	}

	FUTKNodeModifierPolicy& WeightedOutput(FName InOutputPin)
	{
		WeightedOutputPins.Add(InOutputPin);
		return *this;
	}

	static const FName& GetMaskPinName()
	{
		static const FName Name(TEXT("Mask"));
		return Name;
	}

	/**
	 * Partial configuration must also pass validation.
	 * This is not an execution enable/disable switch.
	 */
	bool IsConfigured() const
	{
		return !ReferenceInputPin.IsNone() || !PrimaryOutputPin.IsNone() || !WeightedOutputPins.IsEmpty();
	}

	bool Validate(const FUTKNodeDefinition& NodeDefinition, FString& OutError) const;
};