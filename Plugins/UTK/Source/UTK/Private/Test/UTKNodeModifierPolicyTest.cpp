#include "Graph/Nodes/UTKNodeDefinition.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUTKNodeModifierPolicyTest,
	"UTK.Modifiers.Policy",
	EAutomationTestFlags::EditorContext
	| EAutomationTestFlags::EngineFilter)

bool FUTKNodeModifierPolicyTest::RunTest(const FString& Parameters)
{
	// Tests local metadata only; no operator registration is required.
	const FUTKNodeDefinition ValidDefinition =
		FUTKNodeSpecBuilder(TEXT("UTK.Test.ModifierPolicy"))
		.Input(TEXT("Source"), EUTKFieldType::Scalar)
		.Output(TEXT("Result"), EUTKFieldType::Scalar)
		.Output(TEXT("Delta"), EUTKFieldType::Scalar)
		.Output(TEXT("Direction"), EUTKFieldType::Vector2)
		.Operator(TEXT("UTK.Test.DescriptorOnly"))
		.Modifiers(
			FUTKNodeModifierPolicy::Terrain(
				TEXT("Source"),
				TEXT("Result"))
			.WeightedOutput(TEXT("Delta")))
		.Build();

	bool bPassed = true;
	FString Error;

	bPassed &= TestTrue(
		TEXT("A valid policy accepts unlisted vector outputs"),
		ValidDefinition.IsValid(&Error));

	FUTKNodeDefinition Candidate = ValidDefinition;
	Candidate.ModifierPolicy = FUTKNodeModifierPolicy();

	Candidate.Pins.RemoveAll([](const FUTKNodePinDefinition& Pin){
		return Pin.Role == EUTKNodePinRole::ProcessMask;
	});

	bPassed &= TestTrue(
		TEXT("Nodes without modifiers remain valid"),
		Candidate.IsValid(&Error));

	auto ExpectInvalid =
		[this, &bPassed](
		const TCHAR* Description,
		const FUTKNodeDefinition& Definition){
		FString ValidationError;

		bPassed &= TestFalse(
			Description,
			Definition.IsValid(&ValidationError));

		bPassed &= TestFalse(
			TEXT("Rejected definitions provide a diagnostic"),
			ValidationError.IsEmpty());
	};

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy.ReferenceInputPin = NAME_None;
	ExpectInvalid(TEXT("A missing reference is rejected"), Candidate);

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy.PrimaryOutputPin = NAME_None;
	ExpectInvalid(TEXT("A missing primary output is rejected"), Candidate);

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy.ReferenceInputPin = TEXT("Missing");
	ExpectInvalid(TEXT("An unknown reference is rejected"), Candidate);

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy.ReferenceInputPin = TEXT("Result");
	ExpectInvalid(TEXT("An output cannot be the reference"), Candidate);

	Candidate = ValidDefinition;
	Candidate.Pins[0].bRequired = false;
	ExpectInvalid(TEXT("An optional reference is rejected"), Candidate);

	Candidate = ValidDefinition;
	Candidate.Pins[0].FieldType = EUTKFieldType::Any;
	ExpectInvalid(TEXT("An unresolved reference type is rejected"), Candidate);

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy.PrimaryOutputPin = TEXT("Direction");
	ExpectInvalid(TEXT("A vector primary output is rejected"), Candidate);

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy.WeightedOutput(TEXT("Missing"));
	ExpectInvalid(TEXT("An unknown weighted output is rejected"), Candidate);

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy.WeightedOutput(TEXT("Delta"));
	ExpectInvalid(TEXT("Duplicate weighted outputs are rejected"), Candidate);

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy.WeightedOutput(TEXT("Result"));
	ExpectInvalid(TEXT("Primary and weighted roles cannot overlap"), Candidate);

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy.WeightedOutput(TEXT("Direction"));
	ExpectInvalid(TEXT("A vector weighted output is rejected"), Candidate);

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy.WeightedOutput(NAME_None);
	ExpectInvalid(TEXT("Empty weighted output names are rejected"), Candidate);

	Candidate = ValidDefinition;
	Candidate.ModifierPolicy = FUTKNodeModifierPolicy();
	Candidate.ModifierPolicy.WeightedOutput(NAME_None);
	ExpectInvalid(TEXT("Malformed weighted-only policies are rejected"), Candidate);

	return bPassed;
}

#endif