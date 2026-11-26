#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicRHI.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Graph/Compute/UTKGpuFieldSurface.h"
#include "Graph/Nodes/UTKModifierNodeSettings.h"
#include "Graph/Nodes/UTKNode.h"
#include "Graph/Nodes/UTKNodeFactory.h"
#include "Graph/Nodes/UTK_MathNodes.h"
#include "Graph/UTKGraph.h"
#include "Graph/UTKGraphEvaluation.h"
#include "RHITypes.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUTKProcessMaskGpuParityTest,
	"UTK.Modifiers.ProcessMaskGpuParity",
	EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::NonNullRHI
		| EAutomationTestFlags::EngineFilter)

bool FUTKProcessMaskGpuParityTest::RunTest(const FString& Parameters)
{
	if (!GDynamicRHI || RHIGetInterfaceType() != ERHIInterfaceType::D3D12)
	{
		AddError(TEXT("Run this GPU parity test in the D3D12 editor."));
		return false;
	}

	constexpr int32 Width = 17;
	constexpr int32 Height = 13;
	constexpr float Tolerance = 1.0e-5f;

	TStrongObjectPtr<UUTKGraph> Graph(
		NewObject<UUTKGraph>(GetTransientPackage(), NAME_None, RF_Transient));

	auto AddNode = [&Graph](FName TypeId) -> UUTKNode*
	{
		FUTKNodeDefinition Definition;
		if (!FUTKNodeFactory::Get().GetDefinition(TypeId, Definition))
			return nullptr;

		UUTKNode* Node = NewObject<UUTKNode>(Graph.Get(), NAME_None, RF_Transient);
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

	auto* SourceSettings = Source->GetSettingsTyped<UUTKConstantSettings>();
	auto* MaskSettings = MaskSource->GetSettingsTyped<UUTKConstantSettings>();
	auto* ModifierSettings = Multi->GetSettingsTyped<UUTKModifierNodeSettings>();

	UEdGraphPin* SourceOut = Source->FindPin(FName(TEXT("Result")), EGPD_Output);
	UEdGraphPin* MaskOut = MaskSource->FindPin(FName(TEXT("Result")), EGPD_Output);
	UEdGraphPin* InPin = Multi->FindPin(FName(TEXT("In")), EGPD_Input);
	UEdGraphPin* MaskPin = Multi->FindPin(FName(TEXT("Mask")), EGPD_Input);

	if (!SourceSettings || !MaskSettings || !ModifierSettings
		|| !SourceOut || !MaskOut || !InPin || !MaskPin)
	{
		AddError(TEXT("The ProcessMask test graph is missing settings or pins."));
		return false;
	}

	SourceSettings->Value = 0.8f;
	SourceOut->MakeLinkTo(InPin, false);

	FUTKNodeExecutionContext Context(Width, Height, 0);

	auto CheckOutput = [this, Multi, &Context](
		const TCHAR* CaseName, FName OutputName, float Expected) -> bool
	{
		const FString Label = FString::Printf(
			TEXT("%s / %s"), CaseName, *OutputName.ToString());

		const TSharedPtr<FUTKTerrain> Terrain =
			EvaluateNodeOutput(Multi, OutputName, Context);

		if (!Terrain || !Terrain->IsValid())
		{
			AddError(FString::Printf(
				TEXT("%s: evaluation failed: %s"),
				*Label, *Multi->GetDiagnostics().Message));
			return false;
		}

		const FUTKNodePinDefinition* Pin =
			Multi->FindPinDefinition(OutputName, EGPD_Output);
		const FUTKTerrain& Result = *Terrain;
		const FUTKLayer* Layer = Pin ? Result.FindLayer(Pin->DefaultLayerName) : nullptr;

		if (!Layer || !Layer->Data->IsValid()
			|| Layer->Data->Width != Width || Layer->Data->Height != Height
			|| !Layer->GpuSurface || !Layer->GpuSurface->IsValid())
		{
			AddError(FString::Printf(
				TEXT("%s: missing or invalid CPU buffer or GPU surface."), *Label));
			return false;
		}

		UTextureRenderTarget2D* Target = Layer->GpuSurface->GetRenderTarget();
		if (!Target || Target->GetFormat() != PF_R32_FLOAT
			|| Target->SizeX != Width || Target->SizeY != Height)
		{
			AddError(FString::Printf(
				TEXT("%s: expected a 17x13 R32_FLOAT render target."), *Label));
			return false;
		}

		FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
		TArray<FLinearColor> Pixels;
		FReadSurfaceDataFlags ReadFlags(RCM_MinMax);
		ReadFlags.SetLinearToGamma(false);

		// Evaluation enqueued the compute work before this blocking readback.
		if (!Resource || !Resource->ReadLinearColorPixels(Pixels, ReadFlags)
			|| Pixels.Num() != Width * Height)
		{
			AddError(FString::Printf(
				TEXT("%s: readback failed or returned %d pixels."),
				*Label, Pixels.Num()));
			return false;
		}

		for (int32 Index = 0; Index < Pixels.Num(); ++Index)
		{
			const float Cpu = Layer->Data->Values[Index];
			const float Gpu = Pixels[Index].R;

			if (!FMath::IsFinite(Cpu) || !FMath::IsFinite(Gpu)
				|| !FMath::IsNearlyEqual(Cpu, Expected, Tolerance)
				|| !FMath::IsNearlyEqual(Gpu, Expected, Tolerance)
				|| !FMath::IsNearlyEqual(Cpu, Gpu, Tolerance))
			{
				AddError(FString::Printf(
					TEXT("%s at (%d,%d): CPU=%.8g GPU=%.8g expected=%.8g (absolute tolerance %.1g)."),
					*Label, Index % Width, Index / Width, Cpu, Gpu, Expected, Tolerance));
				return false;
			}
		}

		return true;
	};

	struct FMaskCase
	{
		const TCHAR* Name;
		bool bConnected;
		float Mask;
		float Influence;
		bool bInvert;
		float ExpectedHigh;
		float ExpectedLow;
	};

	const FMaskCase Cases[] =
	{
		{ TEXT("No mask, full influence"),  false, 0.25f, 1.0f, false, 0.64f, 0.40f },
		{ TEXT("Quarter mask"),             true,  0.25f, 1.0f, false, 0.76f, 0.10f },
		{ TEXT("Inverted, half influence"), true,  0.25f, 0.5f, true,  0.74f, 0.15f },
		{ TEXT("Connected zero mask"),      true,  0.00f, 1.0f, false, 0.80f, 0.00f },
		{ TEXT("No mask, invert ignored"),  false, 0.25f, 0.5f, true,  0.72f, 0.20f },
	};

	bool bPassed = true;
	bool bMaskConnected = false;

	for (const FMaskCase& Case : Cases)
	{
		if (Case.bConnected != bMaskConnected)
		{
			if (Case.bConnected)
				MaskOut->MakeLinkTo(MaskPin, false);
			else
				MaskOut->BreakLinkTo(MaskPin, false);

			bMaskConnected = Case.bConnected;
		}

		MaskSettings->Value = Case.Mask;
		ModifierSettings->Influence = Case.Influence;
		ModifierSettings->bInvertMask = Case.bInvert;
		++Context.GraphRevision; // Direct fixture edits bypass editor notifications.

		bPassed &= CheckOutput(Case.Name, FName(TEXT("High")), Case.ExpectedHigh);
		bPassed &= CheckOutput(Case.Name, FName(TEXT("Low")), Case.ExpectedLow);
		bPassed &= CheckOutput(Case.Name, FName(TEXT("Base")), 0.80f);
	}

	return bPassed;
}

#endif // WITH_DEV_AUTOMATION_TESTS