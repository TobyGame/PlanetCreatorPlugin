#include "Graph/Operators/UTKPrototypeGpuKernels.h"

#include "GlobalShader.h"
#include "Graph/Compute/UTKGpuKernelIds.h"
#include "Graph/Compute/UTKGpuKernelRegistry.h"
#include "RenderGraphUtils.h"
#include "RHI.h"
#include "ShaderParameterStruct.h"


namespace
{
	constexpr int32 ThreadGroupSizeX = 8;
	constexpr int32 ThreadGroupSizeY = 8;

	const FUTKPackedParameter* FindParameter(const FUTKComputePlanOperation& Operation, FName Name)
	{
		return Operation.Parameters.Find(Name);
	}

	bool ReadFloatParameter(const FUTKComputePlanOperation& Operation, FName Name, float& OutValue, FString& OutError)
	{
		const FUTKPackedParameter* Parameter = FindParameter(Operation, Name);

		if (!Parameter || Parameter->Type != EUTKParameterType::Float)
		{
			OutError = FString::Printf(TEXT("Missing float parameter '%s'."), *Name.ToString());
			return false;
		}

		OutValue = Parameter->FloatValue.X;
		return true;
	}

	bool ReadBoolParameter(const FUTKComputePlanOperation& Operation, FName Name, bool& OutValue, FString& OutError)
	{
		const FUTKPackedParameter* Parameter = FindParameter(Operation, Name);

		if (!Parameter || Parameter->Type != EUTKParameterType::Bool)
		{
			OutError = FString::Printf(TEXT("Missing bool parameter '%s'."), *Name.ToString());
			return false;
		}

		OutValue = Parameter->IntegerValue != 0;
		return true;
	}
}

class FUTKPrototypeConstantCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FUTKPrototypeConstantCS);
	SHADER_USE_PARAMETER_STRUCT(FUTKPrototypeConstantCS, FGlobalShader);

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER(FIntPoint, OutputSize)
		SHADER_PARAMETER(float, Value)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutputTexture)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(
			Parameters.Platform,
			ERHIFeatureLevel::SM5);
	}
};

class FUTKPrototypeLerpCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FUTKPrototypeLerpCS);
	SHADER_USE_PARAMETER_STRUCT(FUTKPrototypeLerpCS, FGlobalShader);

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER(FIntPoint, OutputSize)
		SHADER_PARAMETER(float, Ratio)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputA)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputB)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutputTexture)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

class FUTKPrototypeMultiOutputCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FUTKPrototypeMultiOutputCS);
	SHADER_USE_PARAMETER_STRUCT(FUTKPrototypeMultiOutputCS, FGlobalShader);

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER(FIntPoint, OutputSize)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutputBase)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutputLow)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutputHigh)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

IMPLEMENT_GLOBAL_SHADER(
	FUTKPrototypeConstantCS,
	"/Plugin/UTK/Private/UTK/Kernels/UTKGenerator.usf",
	"ConstantCS",
	SF_Compute);

IMPLEMENT_GLOBAL_SHADER(
	FUTKPrototypeLerpCS,
	"/Plugin/UTK/Private/UTK/Kernels/UTKPointwise.usf",
	"LerpCS",
	SF_Compute);

IMPLEMENT_GLOBAL_SHADER(
	FUTKPrototypeMultiOutputCS,
	"/Plugin/UTK/Private/UTK/Kernels/UTKPointwise.usf",
	"MultiOutputCS",
	SF_Compute);

namespace
{
	FIntPoint ResolveOutputSize(FRDGTextureRef OutputTexture)
	{
		return OutputTexture ? OutputTexture->Desc.Extent : FIntPoint::ZeroValue;
	}

	FIntVector ResolveGroupCount(const FIntPoint& OutputSize)
	{
		return FComputeShaderUtils::GetGroupCount(OutputSize, FIntPoint(ThreadGroupSizeX, ThreadGroupSizeY));
	}

	bool EmitConstant(const FUTKGpuKernelEmitContext& Context, FString& OutError)
	{
		if (Context.Inputs.Num() != 0 || Context.Outputs.Num() != 1 || !Context.Outputs[0])
		{
			OutError = TEXT("Constant requires no inputs and one output.");
			return false;
		}

		float Value = 0.0f;

		if (!ReadFloatParameter(Context.Operation, TEXT("Value"), Value, OutError))
			return false;

		const FIntPoint OutputSize = ResolveOutputSize(Context.Outputs[0]);

		FUTKPrototypeConstantCS::FParameters* Parameters = Context.GraphBuilder.AllocParameters<FUTKPrototypeConstantCS::FParameters>();

		Parameters->OutputSize = OutputSize;
		Parameters->Value = Value;
		Parameters->OutputTexture = Context.GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Context.Outputs[0]));

		TShaderMapRef<FUTKPrototypeConstantCS> ComputeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));

		ClearUnusedGraphResources(ComputeShader, Parameters);

		if (!Parameters->OutputTexture)
		{
			OutError = TEXT("Constant shader is missing its required OutputTexture binding.");
			return false;
		}

		FComputeShaderUtils::AddPass(Context.GraphBuilder,
			RDG_EVENT_NAME("UTK Prototype Constant"),
			ComputeShader,
			Parameters,
			ResolveGroupCount(OutputSize));

		return true;
	}

	bool EmitLerp(const FUTKGpuKernelEmitContext& Context, FString& OutError)
	{
		if (Context.Inputs.Num() != 2 || Context.Outputs.Num() != 1 || !Context.Inputs[0] || !Context.Inputs[1] || !Context.Outputs[0])
		{
			OutError = TEXT("Lerp requires two inputs and one output.");
			return false;
		}

		float Ratio = 0.5f;
		bool bSwapInputs = false;

		if (!ReadFloatParameter(Context.Operation, TEXT("Ratio"), Ratio, OutError))
			return false;

		if (!ReadBoolParameter(Context.Operation, TEXT("SwapInputs"), bSwapInputs, OutError))
			return false;

		FRDGTextureRef InputA = Context.Inputs[0];
		FRDGTextureRef InputB = Context.Inputs[1];

		if (bSwapInputs)
			Swap(InputA, InputB);

		const FIntPoint OutputSize = ResolveOutputSize(Context.Outputs[0]);

		FUTKPrototypeLerpCS::FParameters* Parameters = Context.GraphBuilder.AllocParameters<FUTKPrototypeLerpCS::FParameters>();

		Parameters->OutputSize = OutputSize;
		Parameters->Ratio = Ratio;
		Parameters->InputA = InputA;
		Parameters->InputB = InputB;
		Parameters->OutputTexture = Context.GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Context.Outputs[0]));

		TShaderMapRef<FUTKPrototypeLerpCS> ComputeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));

		ClearUnusedGraphResources(ComputeShader, Parameters);

		if (!Parameters->InputA || !Parameters->InputB || !Parameters->OutputTexture)
		{
			OutError = TEXT("Lerp shader is missing one or more required texture bindings.");
			return false;
		}

		FComputeShaderUtils::AddPass(Context.GraphBuilder,
			RDG_EVENT_NAME("UTK Prototype Lerp"),
			ComputeShader,
			Parameters,
			ResolveGroupCount(OutputSize));

		return true;
	}

	bool EmitMultiOutput(const FUTKGpuKernelEmitContext& Context, FString& OutError)
	{
		if (Context.Inputs.Num() != 1 || Context.Outputs.Num() != 3 || !Context.Inputs[0] || !Context.Outputs[0] || !Context.Outputs[1] || !Context.Outputs[2])
		{
			OutError = TEXT("Multi Output requires one input and three outputs.");
			return false;
		}

		const FIntPoint OutputSize = ResolveOutputSize(Context.Outputs[0]);

		FUTKPrototypeMultiOutputCS::FParameters* Parameters = Context.GraphBuilder.AllocParameters<FUTKPrototypeMultiOutputCS::FParameters>();

		Parameters->OutputSize = OutputSize;
		Parameters->InputTexture = Context.Inputs[0];

		Parameters->OutputBase = Context.GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Context.Outputs[0]));
		Parameters->OutputLow = Context.GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Context.Outputs[1]));
		Parameters->OutputHigh = Context.GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Context.Outputs[2]));

		TShaderMapRef<FUTKPrototypeMultiOutputCS> ComputeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));

		ClearUnusedGraphResources(ComputeShader, Parameters);

		if (!Parameters->InputTexture || !Parameters->OutputBase || !Parameters->OutputLow || !Parameters->OutputHigh)
		{
			OutError = TEXT("Multi Output shader is missing one or more required texture bindings.");
			return false;
		}

		FComputeShaderUtils::AddPass(Context.GraphBuilder,
			RDG_EVENT_NAME("UTK Prototype Multi Output"),
			ComputeShader,
			Parameters,
			ResolveGroupCount(OutputSize));

		return true;
	}
}

void RegisterPrototypeGpuKernels()
{
	FUTKGpuKernelRegistry& Registry = FUTKGpuKernelRegistry::Get();

	Registry.RegisterKernel(UTKGpuKernelIds::GeneratorConstant(), &EmitConstant);
	Registry.RegisterKernel(UTKGpuKernelIds::PointwiseLerp(), &EmitLerp);
	Registry.RegisterKernel(UTKGpuKernelIds::PointwiseMultiOutput(), &EmitMultiOutput);
}