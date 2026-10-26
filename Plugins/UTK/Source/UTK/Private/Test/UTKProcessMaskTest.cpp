#include "Graph/Modifiers/UTKProcessMask.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUTKProcessMaskMathTest,
	"UTK.Modifiers.ProcessMaskMath",
	EAutomationTestFlags::EditorContext
	| EAutomationTestFlags::EngineFilter)

bool FUTKProcessMaskMathTest::RunTest(const FString& Parameters)
{
	bool bPassed = true;

	auto ExpectNear =
		[this, &bPassed](
		const TCHAR* Description,
		float Actual,
		float Expected){
		bPassed &= TestTrue(
			Description,
			FMath::IsNearlyEqual(Actual, Expected, 1.0e-6f));
	};

	ExpectNear(
		TEXT("Disconnected mask provides full coverage"),
		UTKProcessMask::ComputeWeight(0.0f, 1.0f, false, false),
		1.0f);

	ExpectNear(
		TEXT("Disconnected mask ignores inversion"),
		UTKProcessMask::ComputeWeight(0.0f, 1.0f, false, true),
		1.0f);

	ExpectNear(
		TEXT("Influence works without a mask"),
		UTKProcessMask::ComputeWeight(0.0f, 0.5f, false, false),
		0.5f);

	ExpectNear(
		TEXT("Connected mask is clamped"),
		UTKProcessMask::ComputeWeight(2.0f, 0.5f, true, false),
		0.5f);

	const float Weight =
		UTKProcessMask::ComputeWeight(0.25f, 0.5f, true, true);

	ExpectNear(
		TEXT("Inversion happens before influence"),
		Weight,
		0.375f);

	ExpectNear(
		TEXT("Primary output blends against its reference"),
		UTKProcessMask::Composite(0.8f, 0.64f, Weight, false),
		0.74f);

	ExpectNear(
		TEXT("Weighted output scales toward zero"),
		UTKProcessMask::Composite(0.8f, 0.4f, Weight, true),
		0.15f);

	ExpectNear(
		TEXT("Zero weight returns the reference"),
		UTKProcessMask::Composite(0.8f, 0.64f, 0.0f, false),
		0.8f);

	ExpectNear(
		TEXT("Zero weight clears weighted outputs"),
		UTKProcessMask::Composite(0.8f, 0.4f, 0.0f, true),
		0.0f);

	ExpectNear(
		TEXT("Full weight preserves the raw result"),
		UTKProcessMask::Composite(0.8f, 0.64f, 1.0f, false),
		0.64f);

	return bPassed;
}

#endif