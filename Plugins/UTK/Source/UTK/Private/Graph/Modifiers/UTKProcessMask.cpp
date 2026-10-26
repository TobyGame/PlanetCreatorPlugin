#include "Graph/Modifiers/UTKProcessMask.h"

#include "Graph/Compute/UTKGpuKernelIds.h"
#include "Graph/Nodes/UTKModifierNodeSettings.h"
#include "Graph/Nodes/UTKNode.h"
#include "Graph/Operators/UTKOperatorRegistry.h"

namespace UTKProcessMask
{
	namespace
	{
		struct FSettings
		{
			float Influence = 1.0f;
			bool bInvertMask = false;
		};

		const FName& GetOperatorId()
		{
			static const FName Id(TEXT("UTK.Modifier.ProcessMask"));
			return Id;
		}

		bool ReadSettings(const UUTKNode& Node, FSettings& OutSettings, FString& OutError)
		{
			const UUTKModifierNodeSettings* Settings = Cast<UUTKModifierNodeSettings>(Node.GetSettings());

			if (!Settings || !FMath::IsFinite(Settings->Influence))
			{
				OutError = TEXT("Process masking requires modifier settings with a Influence value.");

				return false;
			}

			OutSettings.Influence = FMath::Clamp(Settings->Influence, 0.0f, 1.0f);

			OutSettings.bInvertMask = Settings->bInvertMask;
			return true;
		}

		bool SameDomain(const FUTKDomain2D& A, const FUTKDomain2D& B)
		{
			return A.Width == B.Width && A.Height == B.Height;
		}

		bool MatchesBuffer(const FUTKLayer* Layer, const FUTKDomain2D& Domain)
		{
			return Layer && Layer->Data->IsValid() && Layer->Data->Width == Domain.Width && Layer->Data->Height == Domain.Height;
		}
	}

	void RegisterOperator()
	{
		FUTKOperatorRegistry::Get().RegisterOperator(
			FUTKOperatorSpecBuilder(GetOperatorId())
			.Family(EUTKExecutionFamily::Pointwise)
			.GpuKernelId(UTKGpuKernelIds::PointwiseProcessMask())
			.Input(EUTKFieldType::Scalar) // Reference
			.Input(EUTKFieldType::Scalar) // Raw result
			.Input(EUTKFieldType::Scalar) // Optional mask
			.Output(EUTKFieldType::Scalar)
			.Parameter(TEXT("Influence"), GET_MEMBER_NAME_CHECKED(UUTKModifierNodeSettings, Influence), EUTKParameterType::Float)
			.Parameter(TEXT("InvertMask"), GET_MEMBER_NAME_CHECKED(UUTKModifierNodeSettings, bInvertMask), EUTKParameterType::Bool)
			.SupportsPointwiseFusion()
			.Build());
	}

	float ComputeWeight(float MaskValue, float Influence, bool bHasMask, bool bInvertMask)
	{
		float Coverage = 1.0f;

		if (bHasMask)
		{
			Coverage = FMath::IsFinite(MaskValue)
				? FMath::Clamp(MaskValue, 0.0f, 1.0f)
				: 0.0f;

			if (bInvertMask)
				Coverage = 1.0f - Coverage;
		}

		return Coverage * FMath::Clamp(Influence, 0.0f, 1.0f);
	}

	float Composite(float Reference, float Raw, float Weight, bool bWeightOutput)
	{
		if (Weight <= 0.0f)
			return bWeightOutput ? 0.0f : Reference;

		if (Weight >= 1.0f)
			return Raw;

		return bWeightOutput ? Raw * Weight : FMath::Lerp(Reference, Raw, Weight);
	}

	bool AppendToPlan(const UUTKNode& Node, FUTKComputePlan& Plan, FUTKLogicalFieldHandle ReferenceField, FUTKLogicalFieldHandle MaskField, TArray<FUTKLogicalFieldHandle>& InOutOutputs, FString& OutError)
	{
		const FUTKNodeDefinition& Definition = Node.GetDefinition();
		const FUTKNodeModifierPolicy& Policy = Definition.ModifierPolicy;

		if (!Policy.IsConfigured())
			return true;

		FSettings Settings;

		if (!ReadSettings(Node, Settings, OutError))
			return false;

		const FUTKFieldDescriptor* ReferenceDescriptor = Plan.GetField(ReferenceField);

		if (!ReferenceDescriptor || !ReferenceDescriptor->IsValid() || ReferenceDescriptor->ValueType != EUTKFieldType::Scalar)
		{
			OutError = TEXT("Process masking requires a scalar reference field.");
			return false;
		}

		// Copy before CreateField can reallocate the plan's descriptor array.
		const FUTKDomain2D Domain = ReferenceDescriptor->Domain;

		auto MatchesField = [&Plan, Domain](FUTKLogicalFieldHandle Field){
			const FUTKFieldDescriptor* Descriptor = Plan.GetField(Field);
			return Descriptor && Descriptor->IsValid() && Descriptor->ValueType == EUTKFieldType::Scalar && SameDomain(Descriptor->Domain, Domain);
		};

		if (MaskField.IsValid() && !MatchesField(MaskField))
		{
			OutError = TEXT("The process Mask must be a scalar field with the same resolution as the reference.");
			return false;
		}

		// Inversion does not apply to a disconnected mask.
		if (!MaskField.IsValid() && Settings.Influence == 1.0f)
			return true;

		const FUTKOperatorDefinition* Operator = FUTKOperatorRegistry::Get().FindOperator(GetOperatorId());

		if (!Operator || Operator->GpuKernelId.IsNone())
		{
			OutError = TEXT("The process-mask operator is not registered.");
			return false;
		}

		FUTKParameterBlock CommonParameters;

		if (!FUTKOperatorParameterPacker::Pack(Node.GetSettings(), Operator->Parameters, CommonParameters, OutError))
			return false;

		FUTKPackedParameter* PackedInfluence = CommonParameters.Find(TEXT("Influence"));

		if (!PackedInfluence)
		{
			OutError = TEXT("The process-mask Influence binding is missing.");
			return false;
		}

		PackedInfluence->FloatValue.X = Settings.Influence;

		int32 OutputIndex = 0;

		for (const FUTKNodePinDefinition& Pin : Definition.Pins)
		{
			if (Pin.bInput)
				continue;

			if (!InOutOutputs.IsValidIndex(OutputIndex))
			{
				OutError = TEXT("Process-mask output count mismatch.");
				return false;
			}

			const int32 CurrentOutputIndex = OutputIndex++;
			const bool bWeighted = Policy.WeightedOutputPins.Contains(Pin.Name);
			const bool bPrimary = Pin.Name == Policy.PrimaryOutputPin;

			if (!bPrimary && !bWeighted)
				continue;

			const FUTKLogicalFieldHandle RawField = InOutOutputs[CurrentOutputIndex];

			if (!MatchesField(RawField))
			{
				OutError = TEXT("A masked output must be scalar and match the reference resolution.");
				return false;
			}

			FUTKFieldDescriptor FinalDescriptor = *Plan.GetField(RawField);
			FinalDescriptor.Lifetime = EUTKFieldLifetime::Transient;
			FinalDescriptor.DebugLabel += TEXT(".ProcessMask");

			const FUTKLogicalFieldHandle FinalField = Plan.CreateField(FinalDescriptor);

			if (!FinalField.IsValid())
			{
				OutError = TEXT("Failed to allocate a process-mask field.");
				return false;
			}

			FUTKComputePlanOperation Operation;
			Operation.SourceNodeGuid = Node.NodeGuid;
			Operation.SourceNodeType = Definition.TypeId;
			Operation.OperatorId = Operator->OperatorId;
			Operation.GpuKernelId = Operator->GpuKernelId;
			Operation.KernelFamily = Operator->ExecutionFamily;
			Operation.Inputs = { ReferenceField, RawField, MaskField };
			Operation.Outputs = { FinalField };
			Operation.Parameters = CommonParameters;
			Operation.DebugLabel = FinalDescriptor.DebugLabel;

			// Compiler-owned output policy, not an editable node property.
			FUTKPackedParameter& WeightedParameter = Operation.Parameters.Values.Emplace_GetRef();

			WeightedParameter.Name = TEXT("WeightedOutput");
			WeightedParameter.Type = EUTKParameterType::Bool;
			WeightedParameter.IntegerValue = bWeighted ? 1 : 0;

			if (Plan.AddOperation(MoveTemp(Operation)) == INDEX_NONE)
			{
				OutError = TEXT("Failed to add a process-mask operation.");
				return false;
			}

			InOutOutputs[CurrentOutputIndex] = FinalField;
		}

		if (OutputIndex != InOutOutputs.Num())
		{
			OutError = TEXT("Process-mask output count mismatch.");
			return false;
		}

		return true;
	}

	bool ApplyReference(const UUTKNode& Node, const FUTKNodeInput& ReferenceInput, const FUTKNodeInput& MaskInput, TArray<FUTKNodeOutput>& InOutOutputs, FString& OutError)
	{
		const FUTKNodeDefinition& Definition = Node.GetDefinition();
		const FUTKNodeModifierPolicy& Policy = Definition.ModifierPolicy;

		if (!Policy.IsConfigured())
			return true;

		FSettings Settings;

		if (!ReadSettings(Node, Settings, OutError))
			return false;

		const FUTKLayer* ReferenceLayer = ReferenceInput.FindDefaultLayer();

		if (!ReferenceLayer)
		{
			OutError = TEXT("The process-mask reference layer is missing.");
			return false;
		}

		const FUTKDomain2D Domain = ReferenceInput.Terrain->Domain;

		if (!MatchesBuffer(ReferenceLayer, Domain))
		{
			OutError = TEXT("The process-mask reference buffer is invalid.");
			return false;
		}

		const bool bHasMask = MaskInput.Terrain.IsValid();
		const FUTKLayer* MaskLayer = MaskInput.FindDefaultLayer();

		if (bHasMask && (!SameDomain(MaskInput.Terrain->Domain, Domain) || !MatchesBuffer(MaskLayer, Domain)))
		{
			OutError = TEXT("The process Mask must contain a valid buffer matching the reference resolution.");
			return false;
		}

		if (!bHasMask && Settings.Influence == 1.0f)
			return true;

		int32 OutputIndex = 0;

		for (const FUTKNodePinDefinition& Pin : Definition.Pins)
		{
			if (Pin.bInput)
				continue;

			if (!InOutOutputs.IsValidIndex(OutputIndex))
			{
				OutError = TEXT("Process-mask output count mismatch.");
				return false;
			}

			FUTKNodeOutput& Output = InOutOutputs[OutputIndex++];
			const bool bWeighted = Policy.WeightedOutputPins.Contains(Pin.Name);
			const bool bPrimary = Pin.Name == Policy.PrimaryOutputPin;

			if (!bPrimary && !bWeighted)
				continue;

			const FUTKLayer* RawLayer = Output.FindDefaultLayer();

			if (!RawLayer || !SameDomain(Output.Terrain->Domain, Domain) || !MatchesBuffer(RawLayer, Domain))
			{
				OutError = TEXT("A process-mask output buffer is invalid.");
				return false;
			}

			// Never modify a buffer shared with raw outputs or other branches.
			TSharedRef<FUTKBuffer2D> FinalBuffer = MakeShared<FUTKBuffer2D>(Domain.Width, Domain.Height);

			for (int32 Index = 0; Index < FinalBuffer->Values.Num(); ++Index)
			{
				const float MaskValue = bHasMask ? MaskLayer->Data->Values[Index] : 1.0f;
				const float Weight = ComputeWeight(MaskValue, Settings.Influence, bHasMask, Settings.bInvertMask);
				FinalBuffer->Values[Index] = Composite(ReferenceLayer->Data->Values[Index], RawLayer->Data->Values[Index], Weight, bWeighted);
			}

			TSharedRef<FUTKTerrain> FinalTerrain = MakeShared<FUTKTerrain>(*Output.Terrain);

			// The new layer has no stale GPU surface attached.
			FinalTerrain->Layers.Add(Output.DefaultLayerName, FUTKLayer(Output.DefaultLayerName, FinalBuffer));

			Output.Terrain = FinalTerrain;
		}

		if (OutputIndex != InOutOutputs.Num())
		{
			OutError = TEXT("Process-mask output count mismatch.");
			return false;
		}

		return true;
	}
}