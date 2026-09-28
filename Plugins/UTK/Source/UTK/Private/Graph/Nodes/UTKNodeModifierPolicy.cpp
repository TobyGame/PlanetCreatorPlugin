#include "Graph/Nodes/UTKNodeModifierPolicy.h"
#include "Graph/Nodes/UTKNodeDefinition.h"

bool FUTKNodeModifierPolicy::Validate(const FUTKNodeDefinition& NodeDefinition, FString& OutError) const
{
	OutError.Reset();

	if (!IsConfigured())
		return true;

	auto Fail = [&NodeDefinition, &OutError](const FString& Message){
		OutError = FString::Printf(TEXT("Node '%s' has an invalid modifier policy: %s"), *NodeDefinition.TypeId.ToString(), *Message);
		return false;
	};

	auto FindPin = [&NodeDefinition](FName PinName, bool bInput) -> const FUTKNodePinDefinition*{
		return NodeDefinition.Pins.FindByPredicate([PinName, bInput](const FUTKNodePinDefinition& Pin){
			return Pin.Name == PinName && Pin.bInput == bInput;
		});
	};

	if (ReferenceInputPin.IsNone() || PrimaryOutputPin.IsNone())
		return Fail(TEXT("Both a reference input and a primary output are required."));

	const FUTKNodePinDefinition* ReferencePin = FindPin(ReferenceInputPin, true);

	if (!ReferencePin || ReferencePin->FieldType != EUTKFieldType::Scalar || !ReferencePin->bRequired)
		return Fail(FString::Printf(TEXT("Reference input '%s' must be a required scalar input."), *ReferenceInputPin.ToString()));

	const FUTKNodePinDefinition* PrimaryPin = FindPin(PrimaryOutputPin, false);

	if (!PrimaryPin || PrimaryPin->FieldType != EUTKFieldType::Scalar)
		return Fail(FString::Printf(TEXT("Primary output '%s' must be a scalar output."), *PrimaryOutputPin.ToString()));

	TSet<FName> ClaimedOutputs;
	ClaimedOutputs.Add(PrimaryOutputPin);

	for (const FName OutputPinName : WeightedOutputPins)
	{
		if (OutputPinName.IsNone())
			return Fail(TEXT("Weighted output names cannot be empty."));

		if (ClaimedOutputs.Contains(OutputPinName))
			return Fail(FString::Printf(TEXT("Output '%s' has more than one modifier role."), *OutputPinName.ToString()));

		const FUTKNodePinDefinition* WeightedPin = FindPin(OutputPinName, false);

		if (!WeightedPin || WeightedPin->FieldType != EUTKFieldType::Scalar)
			return Fail(FString::Printf(TEXT("Weighted output '%s' must be a scalar output"), *OutputPinName.ToString()));

		ClaimedOutputs.Add(OutputPinName);
	}

	return true;
}