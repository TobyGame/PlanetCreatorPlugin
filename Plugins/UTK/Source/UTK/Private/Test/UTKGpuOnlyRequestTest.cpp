#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicRHI.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Graph/Compute/UTKGpuNodeOutputRequest.h"
#include "Graph/Nodes/UTKModifierNodeSettings.h"
#include "Graph/Nodes/UTKNode.h"
#include "Graph/Nodes/UTKNodeFactory.h"
#include "Graph/Nodes/UTK_MathNodes.h"
#include "Graph/UTKGraph.h"
#include "Graph/UTKGraphEvaluation.h"
#include "RHITypes.h"
#include "TextureResource.h"
#include "UnrealClient.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUTKGpuOnlyRequestTest,
	"UTK.Execution.GpuOnlyRequest",
	EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::NonNullRHI
		| EAutomationTestFlags::EngineFilter)

bool FUTKGpuOnlyRequestTest::RunTest(const FString& Parameters)
{
	if (!GDynamicRHI || RHIGetInterfaceType() != ERHIInterfaceType::D3D12)
	{
		AddError(TEXT("Run this GPU request test in the D3D12 editor."));
		return false;
	}

	constexpr int32 Width = 17;
	constexpr int32 Height = 13;
	constexpr float Tolerance = 1.0e-5f;

	TStrongObjectPtr<UUTKGraph> Graph(
		NewObject<UUTKGraph>(
			GetTransientPackage(),
			NAME_None,
			RF_Transient));

	auto AddNode = [&Graph](FName TypeId) -> UUTKNode*
	{
		FUTKNodeDefinition Definition;

		if (!FUTKNodeFactory::Get().GetDefinition(TypeId, Definition))
		{
			return nullptr;
		}

		UUTKNode* Node = NewObject<UUTKNode>(
			Graph.Get(),
			NAME_None,
			RF_Transient);

		Node->SetDefinition(Definition);
		Node->AllocateDefaultPins();
		Graph->AddNode(Node, false, false);
		return Node;
	};

	UUTKNode* Source = AddNode(FName(TEXT("Constant")));
	UUTKNode* MaskSource = AddNode(FName(TEXT("Constant")));
	UUTKNode* Multi = AddNode(FName(TEXT("MultiOutputTest")));

	if (!Source || !MaskSource || !Multi)
	{
		AddError(TEXT("Required UTK prototype nodes are not registered."));
		return false;
	}

	auto* SourceSettings =
		Source->GetSettingsTyped<UUTKConstantSettings>();

	auto* MaskSettings =
		MaskSource->GetSettingsTyped<UUTKConstantSettings>();

	auto* ModifierSettings =
		Multi->GetSettingsTyped<UUTKModifierNodeSettings>();

	const FName ResultName(TEXT("Result"));

	UEdGraphPin* SourceOut =
		Source->FindPin(ResultName, EGPD_Output);

	UEdGraphPin* MaskOut =
		MaskSource->FindPin(ResultName, EGPD_Output);

	UEdGraphPin* InputPin =
		Multi->FindPin(FName(TEXT("In")), EGPD_Input);

	UEdGraphPin* MaskPin =
		Multi->FindPin(FName(TEXT("Mask")), EGPD_Input);

	if (!SourceSettings || !MaskSettings || !ModifierSettings
		|| !SourceOut || !MaskOut || !InputPin || !MaskPin)
	{
		AddError(TEXT("The GPU request fixture is missing settings or pins."));
		return false;
	}

	SourceSettings->Value = 0.8f;
	MaskSettings->Value = 0.25f;
	ModifierSettings->Influence = 1.0f;
	ModifierSettings->bInvertMask = false;

	SourceOut->MakeLinkTo(InputPin, false);
	MaskOut->MakeLinkTo(MaskPin, false);

	auto CheckCpuCaches =
		[this, Source, MaskSource, Multi, ResultName](
			const TCHAR* Stage) -> bool
	{
		const bool bEmpty =
			Source->FindCacheEntry(ResultName) == nullptr
			&& MaskSource->FindCacheEntry(ResultName) == nullptr
			&& Multi->FindCacheEntry(FName(TEXT("Base"))) == nullptr
			&& Multi->FindCacheEntry(FName(TEXT("Low"))) == nullptr
			&& Multi->FindCacheEntry(FName(TEXT("High"))) == nullptr;

		return TestTrue(
			FString::Printf(TEXT("%s / CPU output caches are empty"), Stage),
			bEmpty);
	};

	if (!CheckCpuCaches(TEXT("Before requests")))
	{
		return false;
	}

	const FUTKNodeExecutionContext Context(Width, Height, 0);
	FUTKGpuNodeOutputRequest Request;
	FString Error;

	struct FOutputCase
	{
		FName PinName;
		float Expected;
	};

	const FOutputCase Cases[] =
	{
		{ FName(TEXT("High")), 0.76f },
		{ FName(TEXT("Low")),  0.10f },
		{ FName(TEXT("Base")), 0.80f },
	};

	for (const FOutputCase& Case : Cases)
	{
		if (!RequestNodeOutputGpu(
			Multi,
			Case.PinName,
			Context,
			Request,
			Error))
		{
			AddError(FString::Printf(
				TEXT("%s request failed: %s"),
				*Case.PinName.ToString(),
				*Error));

			return false;
		}

		if (!TestTrue(
			TEXT("An accepted request owns its resources"),
			Request.HasResources()))
		{
			return false;
		}

		const FUTKNodePinDefinition* Pin =
			Multi->FindPinDefinition(Case.PinName, EGPD_Output);

		if (!Pin
			|| Request.NodeGuid != Multi->NodeGuid
			|| Request.OutputPinName != Case.PinName
			|| Request.LayerName != Pin->DefaultLayerName)
		{
			AddError(TEXT("The GPU request contains incorrect output identity."));
			return false;
		}

		if (!CheckCpuCaches(TEXT("After GPU request")))
		{
			return false;
		}

		const FUTKFieldDescriptor& Descriptor =
			Request.Surface->GetDescriptor();

		UTextureRenderTarget2D* Target =
			Request.Surface->GetRenderTarget();

		if (Descriptor.Domain.Width != Width
			|| Descriptor.Domain.Height != Height
			|| Descriptor.Lifetime != EUTKFieldLifetime::Persistent
			|| !Target
			|| Target->GetFormat() != PF_R32_FLOAT
			|| Target->SizeX != Width
			|| Target->SizeY != Height)
		{
			AddError(TEXT("Expected a persistent 17x13 R32_FLOAT output."));
			return false;
		}

		FTextureRenderTargetResource* Resource =
			Target->GameThread_GetRenderTargetResource();

		TArray<FLinearColor> Pixels;
		FReadSurfaceDataFlags ReadFlags(RCM_MinMax);
		ReadFlags.SetLinearToGamma(false);

		// Test-only synchronization through the blocking pixel readback.
		if (!Resource
			|| !Resource->ReadLinearColorPixels(Pixels, ReadFlags)
			|| Pixels.Num() != Width * Height)
		{
			AddError(FString::Printf(
				TEXT("%s readback failed or returned %d pixels."),
				*Case.PinName.ToString(),
				Pixels.Num()));

			return false;
		}

		const FUTKGpuRenderOutcome Outcome =
			Request.Execution->GetRenderOutcome();

		if (Outcome.Status != EUTKGpuRenderStatus::RenderGraphExecuted
			|| !Outcome.Error.IsEmpty())
		{
			AddError(FString::Printf(
				TEXT("%s did not execute successfully: %s"),
				*Case.PinName.ToString(),
				*Outcome.Error));

			return false;
		}

		for (int32 Index = 0; Index < Pixels.Num(); ++Index)
		{
			const float Actual = Pixels[Index].R;

			if (!FMath::IsFinite(Actual)
				|| !FMath::IsNearlyEqual(
					Actual,
					Case.Expected,
					Tolerance))
			{
				AddError(FString::Printf(
					TEXT("%s at (%d,%d): GPU=%.8g expected=%.8g."),
					*Case.PinName.ToString(),
					Index % Width,
					Index / Width,
					Actual,
					Case.Expected));

				return false;
			}
		}

		if (!CheckCpuCaches(TEXT("After GPU readback")))
		{
			return false;
		}
	}

	// Reuse the populated request to verify synchronous failure cleanup.
	const bool bAcceptedInvalid = RequestNodeOutputGpu(
		Multi,
		FName(TEXT("MissingOutput")),
		Context,
		Request,
		Error);

	bool bPassed = TestFalse(
		TEXT("An unknown output is rejected"),
		bAcceptedInvalid);

	bPassed &= TestTrue(
		TEXT("A rejected request provides an error"),
		!Error.IsEmpty());

	bPassed &= TestTrue(
		TEXT("A rejected request clears the previous output"),
		!Request.NodeGuid.IsValid()
			&& Request.OutputPinName.IsNone()
			&& Request.LayerName.IsNone()
			&& !Request.Execution.IsValid()
			&& !Request.Surface.IsValid());

	bPassed &= TestTrue(
		TEXT("The input context retains empty legacy result slots"),
		!Context.CompiledPlan.IsValid()
			&& !Context.GpuComputeResult.IsValid());

	bPassed &= CheckCpuCaches(TEXT("After rejected request"));

	return bPassed;
}

#endif // WITH_DEV_AUTOMATION_TESTS