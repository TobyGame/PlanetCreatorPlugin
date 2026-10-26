#include "Graph/Modifiers/UTKProcessMask.h"

#include "GlobalShader.h"
#include "Graph/Compute/UTKGpuKernelIds.h"
#include "Graph/Compute/UTKGpuKernelRegistry.h"
#include "RenderGraphUtils.h"
#include "RHI.h"
#include "ShaderParameterStruct.h"

class FUTKProcessMaskCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FUTKProcessMaskCS);
	SHADER_USE_PARAMETER_STRUCT(FUTKProcessMaskCS, FGlobalShader)

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER(FIntPoint, OutputSize)
		SHADER_PARAMETER(float, Influence)
		SHADER_PARAMETER(uint32, InvertMask)
		SHADER_PARAMETER(uint32, HasMask)
		SHADER_PARAMETER(uint32, WeightedOutput)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReferenceTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, RawTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, MaskTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutputTexture)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

IMPLEMENT_GLOBAL_SHADER(
	FUTKProcessMaskCS,
	"/Plugin/UTK/Private/UTK/Kernels/UTKProcessMask.usf",
	"ProcessMaskCS",
	SF_Compute);

namespace
{
	bool EmitProcessMask(const FUTKGpuKernelEmitContext& Context, FString& OutError)
	{
		if (Context.Inputs.Num() != 3
			|| Context.Outputs.Num() != 1
			|| !Context.Inputs[0]
			|| !Context.Inputs[1]
			|| !Context.Outputs[0])
		{
			OutError = TEXT("ProcessMask requires reference, raw result, an optional mask slot, and one output.");
			return false;
		}

		FRDGTextureRef Output = Context.Outputs[0];
		const FIntPoint OutputSize = Output->Desc.Extent;

		auto MatchesTexture = [OutputSize](FRDGTextureRef Texture){
			return Texture && Texture->Desc.Extent == OutputSize &&
				(Texture->Desc.Format == PF_R32_FLOAT || Texture->Desc.Format == PF_R16F);
		};

		if (!MatchesTexture(Output)
			|| !MatchesTexture(Context.Inputs[0])
			|| !MatchesTexture(Context.Inputs[1])
			|| (Context.Inputs[2] && !MatchesTexture(Context.Inputs[2])))
		{
			OutError = TEXT("ProcessMask requires same-sized scalar float textures.");
			return false;
		}

		for (FRDGTextureRef Input : Context.Inputs)
		{
			if (Input == Output)
			{
				OutError = TEXT("PrecessMask cannot write into an input texture.");
				return false;
			}
		}

		const FUTKPackedParameter* Influence = Context.Operation.Parameters.Find(TEXT("Influence"));
		const FUTKPackedParameter* InvertMask = Context.Operation.Parameters.Find(TEXT("InvertMask"));
		const FUTKPackedParameter* WeightedOutput = Context.Operation.Parameters.Find(TEXT("WeightedOutput"));

		if (!Influence
			|| Influence->Type != EUTKParameterType::Float
			|| !FMath::IsFinite(Influence->FloatValue.X)
			|| !InvertMask
			|| InvertMask->Type != EUTKParameterType::Bool
			|| !WeightedOutput
			|| WeightedOutput->Type != EUTKParameterType::Bool)
		{
			OutError = TEXT("ProcessMask has invalid or missing parameters.");
			return false;
		}

		FUTKProcessMaskCS::FParameters* Parameters = Context.GraphBuilder.AllocParameters<FUTKProcessMaskCS::FParameters>();

		Parameters->OutputSize = OutputSize;
		Parameters->Influence = FMath::Clamp(Influence->FloatValue.X, 0.0f, 1.0f);

		Parameters->InvertMask = InvertMask->IntegerValue != 0 ? 1u : 0u;
		Parameters->WeightedOutput = WeightedOutput->IntegerValue != 0 ? 1u : 0u;

		Parameters->HasMask = Context.Inputs[2] ? 1u : 0u;
		Parameters->ReferenceTexture = Context.Inputs[0];
		Parameters->RawTexture = Context.Inputs[1];

		// Bind a valid resource even when the optional mask is disconnected.
		// HasMask prevents this fallback texture from affecting the output.
		Parameters->MaskTexture = Context.Inputs[2] ? Context.Inputs[2] : Context.Inputs[1];

		Parameters->OutputTexture = Context.GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Output));

		TShaderMapRef<FUTKProcessMaskCS> ComputeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));

		ClearUnusedGraphResources(ComputeShader, Parameters);

		if (!Parameters->ReferenceTexture
			|| !Parameters->RawTexture
			|| !Parameters->MaskTexture
			|| !Parameters->OutputTexture)
		{
			OutError = TEXT("ProcessMask shader is missing a required texture binding.");
			return false;
		}

		FComputeShaderUtils::AddPass(
			Context.GraphBuilder,
			RDG_EVENT_NAME("UTK Process Mask"),
			ComputeShader,
			Parameters,
			FComputeShaderUtils::GetGroupCount(OutputSize, FIntPoint(8, 8)));

		return true;
	}
}

void UTKProcessMask::RegisterGpuKernel()
{
	FUTKGpuKernelRegistry::Get().RegisterKernel(UTKGpuKernelIds::PointwiseProcessMask(), &EmitProcessMask);
}