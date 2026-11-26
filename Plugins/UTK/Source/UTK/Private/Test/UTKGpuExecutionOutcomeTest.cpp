#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Graph/Compute/UTKGpuComputeExecutor.h"
#include "Graph/Compute/UTKGpuKernelIds.h"
#include "RenderingThread.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FUTKGpuExecutionOutcomeTest,
	"UTK.Execution.RenderOutcome",
	EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::NonNullRHI
		| EAutomationTestFlags::EngineFilter)

bool FUTKGpuExecutionOutcomeTest::RunTest(const FString& Parameters)
{
	TSharedPtr<FUTKGpuComputeResult> Result;
	FString Error;

	const bool bAcceptedEmpty = FUTKGpuComputeExecutor::Execute(
		MakeShared<FUTKComputePlan>(), Result, Error);

	bool bPassed = TestTrue(
		TEXT("An invalid plan is rejected with an error and no result"),
		!bAcceptedEmpty && !Result.IsValid() && !Error.IsEmpty());

	auto CheckConstantPlan = [this](bool bIncludeValue) -> bool
	{
		const TSharedRef<FUTKComputePlan> Plan = MakeShared<FUTKComputePlan>();

		FUTKFieldDescriptor Descriptor;
		Descriptor.Domain = FUTKDomain2D(3, 5);
		Descriptor.ValueType = EUTKFieldType::Scalar;
		Descriptor.Lifetime = EUTKFieldLifetime::Persistent;
		Descriptor.DebugLabel = TEXT("ExecutionOutcomeTest");

		const FUTKLogicalFieldHandle Field = Plan->CreateField(Descriptor);
		const FGuid NodeGuid = FGuid::NewGuid();

		FUTKComputePlanOperation Operation;
		Operation.SourceNodeGuid = NodeGuid;
		Operation.SourceNodeType = FName(TEXT("Constant"));
		Operation.OperatorId = FName(TEXT("UTK.Internal.Prototype.Constant"));
		Operation.GpuKernelId = UTKGpuKernelIds::GeneratorConstant();
		Operation.KernelFamily = EUTKExecutionFamily::ProceduralGenerator;
		Operation.Outputs.Add(Field);

		if (bIncludeValue)
		{
			FUTKPackedParameter& Value = Operation.Parameters.Values.Emplace_GetRef();
			Value.Name = FName(TEXT("Value"));
			Value.Type = EUTKParameterType::Float;
			Value.FloatValue.X = 0.4f;
		}

		if (Plan->AddOperation(MoveTemp(Operation)) == INDEX_NONE)
		{
			AddError(TEXT("Could not add the test Constant operation."));
			return false;
		}

		FUTKComputePlanRequestOutput Request;
		Request.NodeGuid = NodeGuid;
		Request.OutputPinName = FName(TEXT("Result"));
		Request.Field = Field;
		Plan->AddRequestedOutput(Request);

		if (!bIncludeValue)
		{
			AddExpectedErrorPlain(TEXT("Failed to emit GPU operation"));
			AddExpectedErrorPlain(TEXT("GPU compute plan stopped"));
		}

		TSharedPtr<FUTKGpuComputeResult> LocalResult;
		FString LocalError;

		if (!FUTKGpuComputeExecutor::Execute(Plan, LocalResult, LocalError)
			|| !LocalResult.IsValid())
		{
			AddError(FString::Printf(TEXT("Plan was not queued: %s"), *LocalError));
			return false;
		}

		// Test only: wait for the render command that publishes the outcome.
		FlushRenderingCommands();

		const FUTKGpuRenderOutcome Outcome = LocalResult->GetRenderOutcome();

		if (bIncludeValue)
		{
			return TestTrue(
				TEXT("The render graph executed without an error"),
				Outcome.Status == EUTKGpuRenderStatus::RenderGraphExecuted
					&& Outcome.Error.IsEmpty());
		}

		return TestTrue(
			TEXT("The queued plan reports the kernel's render-side failure"),
			Outcome.Status == EUTKGpuRenderStatus::RenderFailed
				&& Outcome.Error.Contains(TEXT("Missing float parameter 'Value'")));
	};

	bPassed &= CheckConstantPlan(true);
	bPassed &= CheckConstantPlan(false);
	return bPassed;
}

#endif // WITH_DEV_AUTOMATION_TESTS