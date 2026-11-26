#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraphPin.h"
#include "Graph/Modifiers/UTKProcessMask.h"
#include "Graph/Nodes/UTKModifierNodeSettings.h"
#include "Graph/Nodes/UTKNode.h"
#include "Graph/Nodes/UTKNodeFactory.h"
#include "Graph/UTKGraph.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUTKProcessMaskSharedBuffersTest,
	"UTK.Modifiers.ProcessMaskSharedBuffers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUTKProcessMaskSharedBuffersTest::RunTest(const FString& Parameters)
{
	FUTKNodeDefinition Definition;
	if (!FUTKNodeFactory::Get().GetDefinition(
		FName(TEXT("MultiOutputTest")),
		Definition))
	{
		AddError(TEXT("Multi Output Test is not registered."));
		return false;
	}

	TStrongObjectPtr<UUTKNode> Node(
		NewObject<UUTKNode>(GetTransientPackage(), NAME_None, RF_Transient));
	Node->SetDefinition(Definition);

	auto* Settings = Node->GetSettingsTyped<UUTKModifierNodeSettings>();
	if (!Settings)
	{
		AddError(TEXT("Multi Output Test has no modifier settings."));
		return false;
	}

	Settings->Influence = 0.5f;
	Settings->bInvertMask = true;

	struct FOutputCase
	{
		FName Name;
		float Before[2];
		float After[2];
	};

	const FOutputCase Cases[] =
	{
		{ FName(TEXT("Base")), { 0.80f, 0.50f }, { 0.80f, 0.50f } },
		{ FName(TEXT("Low")), { 0.40f, 0.25f }, { 0.15f, 0.03125f } },
		{ FName(TEXT("High")), { 0.64f, 0.25f }, { 0.74f, 0.46875f } },
	};

	const FUTKDomain2D Domain(2, 1);
	const TSharedPtr<FUTKTerrain> Raw = MakeShared<FUTKTerrain>(Domain);
	TArray<FUTKNodeOutput> Outputs;

	for (const FOutputCase& Case : Cases)
	{
		Raw->GetOrCreateLayer(Case.Name).Data->Values =
			{ Case.Before[0], Case.Before[1] };
		Outputs.Emplace(Raw, Case.Name);
	}

	// Separate package, same underlying buffers: a sibling branch holds these.
	const FUTKTerrain Sibling = *Raw;

	const FName MaskName(TEXT("Mask"));
	const TSharedPtr<FUTKTerrain> Mask = MakeShared<FUTKTerrain>(Domain);
	Mask->GetOrCreateLayer(MaskName).Data->Values = { 0.25f, 0.75f };

	FString Error;
	if (!UTKProcessMask::ApplyReference(
		*Node.Get(),
		FUTKNodeInput(Raw, Cases[0].Name),
		FUTKNodeInput(Mask, MaskName),
		Outputs,
		Error))
	{
		AddError(Error);
		return false;
	}

	if (Outputs.Num() != UE_ARRAY_COUNT(Cases))
	{
		AddError(TEXT("Mask composition changed the output count."));
		return false;
	}

	bool bPassed = true;
	const FUTKTerrain& RawView = *Raw;

	auto CheckLayer = [this, &bPassed](
		const FString& Label,
		const FUTKLayer* Layer,
		const float* Expected,
		bool bExact){
		if (!Layer || Layer->Data->Values.Num() != 2)
		{
			AddError(Label + TEXT(": missing or invalid layer."));
			bPassed = false;
			return;
		}

		for (int32 X = 0; X < 2; ++X)
		{
			const float Actual = Layer->Data->Values[X];
			bPassed &= TestTrue(
				FString::Printf(TEXT("%s, texel %d"), *Label, X),
				bExact
				? Actual == Expected[X]
				: FMath::IsNearlyEqual(Actual, Expected[X], 1.0e-6f));
		}
	};

	for (int32 Index = 0; Index < Outputs.Num(); ++Index)
	{
		const FOutputCase& Case = Cases[Index];
		const FString Name = Case.Name.ToString();

		CheckLayer(TEXT("Final ") + Name,
			Outputs[Index].FindDefaultLayer(),
			Case.After,
			false);
		CheckLayer(TEXT("Raw ") + Name,
			RawView.FindLayer(Case.Name),
			Case.Before,
			true);
		CheckLayer(TEXT("Sibling ") + Name,
			Sibling.FindLayer(Case.Name),
			Case.Before,
			true);
	}

	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUTKProcessMaskPinMigrationTest,
	"UTK.Modifiers.ProcessMaskPinMigration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUTKProcessMaskPinMigrationTest::RunTest(const FString& Parameters)
{
	FUTKNodeDefinition ConstantDefinition;
	FUTKNodeDefinition LegacyDefinition;

	if (!FUTKNodeFactory::Get().GetDefinition(
			FName(TEXT("Constant")),
			ConstantDefinition)
		|| !FUTKNodeFactory::Get().GetDefinition(
			FName(TEXT("MultiOutputTest")),
			LegacyDefinition))
	{
		AddError(TEXT("Required UTK prototype definitions are missing."));
		return false;
	}

	// Simulate the old pin layout locally; leave the registry untouched.
	const int32 Removed = LegacyDefinition.Pins.RemoveAll(
		[](const FUTKNodePinDefinition& Pin){
			return Pin.Role == EUTKNodePinRole::ProcessMask;
		});

	if (!TestEqual(TEXT("The current definition has one process Mask"), Removed, 1))
		return false;

	TStrongObjectPtr<UUTKGraph> Original(
		NewObject<UUTKGraph>(GetTransientPackage(), NAME_None, RF_Transient));

	auto AddNode = [&Original](const FUTKNodeDefinition& Definition){
		UUTKNode* Node = NewObject<UUTKNode>(
			Original.Get(),
			NAME_None,
			RF_Transient);
		Node->SetDefinition(Definition);
		Node->AllocateDefaultPins();
		Original->AddNode(Node, false, false);
		return Node;
	};

	UUTKNode* Source = AddNode(ConstantDefinition);
	UUTKNode* Legacy = AddNode(LegacyDefinition);

	const FName ResultName(TEXT("Result"));
	const FName InName(TEXT("In"));
	const FName MaskName(TEXT("Mask"));

	UEdGraphPin* SourceOut = Source->FindPin(ResultName, EGPD_Output);
	UEdGraphPin* LegacyIn = Legacy->FindPin(InName, EGPD_Input);
	auto* OriginalSettings = Legacy->GetSettingsTyped<UUTKModifierNodeSettings>();

	if (!SourceOut || !LegacyIn || !OriginalSettings
		|| Legacy->FindPin(MaskName, EGPD_Input))
	{
		AddError(TEXT("The legacy test graph has an unexpected pin or settings layout."));
		return false;
	}

	SourceOut->MakeLinkTo(LegacyIn, false);
	OriginalSettings->Influence = 0.375f;
	OriginalSettings->bInvertMask = true;

	const FName CopyName = MakeUniqueObjectName(
		GetTransientPackage(),
		UUTKGraph::StaticClass(),
		FName(TEXT("UTKLegacyCopy")));

	TStrongObjectPtr<UUTKGraph> Copy(
		DuplicateObject(Original.Get(), GetTransientPackage(), CopyName));

	if (!Copy.IsValid())
	{
		AddError(TEXT("Could not duplicate the legacy test graph."));
		return false;
	}

	auto FindCopiedNode = [&Copy](const FGuid& Id) -> UUTKNode*{
		for (UEdGraphNode* GraphNode : Copy->Nodes)
		{
			if (GraphNode && GraphNode->NodeGuid == Id)
				return Cast<UUTKNode>(GraphNode);
		}
		return nullptr;
	};

	UUTKNode* CopySource = FindCopiedNode(Source->NodeGuid);
	UUTKNode* CopyMulti = FindCopiedNode(Legacy->NodeGuid);

	if (!CopySource || !CopyMulti)
	{
		AddError(TEXT("The duplicated graph is missing one or both original node IDs."));
		return false;
	}

	bool bPassed = true;
	bPassed &= TestEqual(TEXT("Only Mask was added"),
		CopyMulti->Pins.Num(),
		Legacy->Pins.Num() + 1);

	for (const UEdGraphPin* OldPin : Legacy->Pins)
	{
		const UEdGraphPin* CopyPin = CopyMulti->FindPin(
			OldPin->PinName,
			OldPin->Direction);

		bPassed &= TestTrue(
			FString::Printf(TEXT("Preserved pin ID: %s"), *OldPin->PinName.ToString()),
			CopyPin && CopyPin->PinId == OldPin->PinId);
	}

	const UEdGraphPin* CopyOut = CopySource->FindPin(ResultName, EGPD_Output);
	const UEdGraphPin* CopyIn = CopyMulti->FindPin(InName, EGPD_Input);
	const UEdGraphPin* CopyMask = CopyMulti->FindPin(MaskName, EGPD_Input);

	bPassed &= TestTrue(TEXT("Source output pin ID was preserved"),
		CopyOut && CopyOut->PinId == SourceOut->PinId);
	bPassed &= TestTrue(TEXT("Link connects copied pins in both directions"),
		CopyOut && CopyIn
		&& CopyOut->LinkedTo.Num() == 1 && CopyOut->LinkedTo[0] == CopyIn
		&& CopyIn->LinkedTo.Num() == 1 && CopyIn->LinkedTo[0] == CopyOut);
	bPassed &= TestTrue(TEXT("The new Mask pin is disconnected"),
		CopyMask && CopyMask->LinkedTo.IsEmpty());
	bPassed &= TestFalse(TEXT("The original still has no Mask pin"),
		Legacy->FindPin(MaskName, EGPD_Input) != nullptr);

	const auto* CopySettings = CopyMulti->GetSettingsTyped<UUTKModifierNodeSettings>();
	bPassed &= TestTrue(TEXT("The copy owns independent settings with preserved values"),
		CopySettings && CopySettings != OriginalSettings
		&& CopySettings->GetOuter() == CopyMulti
		&& CopySettings->Influence == 0.375f && CopySettings->bInvertMask);

	const int32 PinCount = CopyMulti->Pins.Num();
	CopyMulti->AllocateDefaultPins();
	bPassed &= TestTrue(TEXT("Allocating pins again keeps the existing Mask pin"),
		CopyMask && CopyMulti->Pins.Num() == PinCount
		&& CopyMulti->FindPin(MaskName, EGPD_Input) == CopyMask);

	return bPassed;
}

#endif // WITH_DEV_AUTOMATION_TESTS