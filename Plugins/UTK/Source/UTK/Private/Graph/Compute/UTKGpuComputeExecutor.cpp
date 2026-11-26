#include "Graph/Compute/UTKGpuComputeExecutor.h"

#include "Core/UTKLogger.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Graph/Compute/UTKGpuFieldFormat.h"
#include "Graph/Compute/UTKGpuKernelRegistry.h"
#include "RenderGraphBuilder.h"
#include "RHICommandList.h"
#include "Misc/ScopeLock.h"

namespace
{
	struct FUTKPreparedGpuOperation
	{
		int32 OperationIndex = INDEX_NONE;

		FUTKGpuKernelEmitFunction EmitFunction = nullptr;
	};

	FRDGTextureDesc CreateTransientTextureDescription(const FUTKFieldDescriptor& FieldDescriptor, EPixelFormat PixelFormat)
	{
		return FRDGTextureDesc::Create2D(
			FIntPoint(FieldDescriptor.Domain.Width, FieldDescriptor.Domain.Height),
			PixelFormat,
			FClearValueBinding::Black,
			TexCreate_ShaderResource | TexCreate_UAV);
	}

	bool ValidateProducerOrder(const FUTKComputePlan& Plan, FString& OutError)
	{
		const TArray<FUTKFieldDescriptor>& Fields = Plan.GetFields();

		const TArray<FUTKComputePlanOperation>& Operations = Plan.GetOperations();

		TSet<int32> ProducedFields;

		for (int32 OperationIndex = 0; OperationIndex < Operations.Num(); ++OperationIndex)
		{
			const FUTKComputePlanOperation& Operation = Operations[OperationIndex];

			for (const FUTKLogicalFieldHandle Input : Operation.Inputs)
			{
				/*
				 * Invalid handles represent disconnected optional inputs.
				 */
				if (!Input.IsValid())
					continue;

				if (!Fields.IsValidIndex(Input.Index))
				{
					OutError = FString::Printf(TEXT("Operation %d (%s) references invalid input field %d."), OperationIndex, *Operation.OperatorId.ToString(), Input.Index);
					return false;
				}

				if (!ProducedFields.Contains(Input.Index))
				{
					OutError = FString::Printf(TEXT("Operation %d (%s) reads field %d before any operation produces it."), OperationIndex, *Operation.OperatorId.ToString(), Input.Index);
					return false;
				}
			}

			for (const FUTKLogicalFieldHandle Output : Operation.Outputs)
			{
				if (!Output.IsValid() || !Fields.IsValidIndex(Output.Index))
				{
					OutError = FString::Printf(TEXT("Operation %d (%s) has an invalid output field."), OperationIndex, *Operation.OperatorId.ToString());
					return false;
				}

				if (ProducedFields.Contains(Output.Index))
				{
					OutError = FString::Printf(TEXT("Logical field %d has more than one producer."), Output.Index);
					return false;
				}

				ProducedFields.Add(Output.Index);
			}
		}

		return true;
	}
}

FUTKGpuRenderOutcome FUTKGpuComputeResult::GetRenderOutcome() const
{
	FScopeLock Lock(&SharedOutcome->Mutex);
	return SharedOutcome->Value;
}

bool FUTKGpuComputeExecutor::Execute(const TSharedRef<FUTKComputePlan>& Plan, TSharedPtr<FUTKGpuComputeResult>& OutResult, FString& OutError)
{
	check(IsInGameThread());

	OutResult.Reset();
	OutError.Reset();

	if (!Plan->IsValid(&OutError))
		return false;

	if (!ValidateProducerOrder(*Plan, OutError))
	{
		UE_LOG(LogUTKEditor, Error, TEXT("[UTK] Invalid GPU operation order: %s"), *OutError);
		return false;
	}

	const TArray<FUTKFieldDescriptor>& Fields = Plan->GetFields();
	const TArray<FUTKComputePlanOperation>& Operations = Plan->GetOperations();

	TArray<FUTKPreparedGpuOperation> PreparedOperations;
	PreparedOperations.Reserve(Operations.Num());

	for (int32 OperationIndex = 0; OperationIndex < Operations.Num(); ++OperationIndex)
	{
		const FUTKComputePlanOperation& Operation = Operations[OperationIndex];

		FUTKGpuKernelEmitFunction EmitFunction = FUTKGpuKernelRegistry::Get().FindKernel(Operation.GpuKernelId);

		if (!EmitFunction)
		{
			OutError = FString::Printf(TEXT("No GPU kernel '%s' is registered for operator '%s'."), *Operation.GpuKernelId.ToString(), *Operation.OperatorId.ToString());
			return false;
		}

		FUTKPreparedGpuOperation& Prepared = PreparedOperations.Emplace_GetRef();

		Prepared.OperationIndex = OperationIndex;
		Prepared.EmitFunction = EmitFunction;
	}

	TSharedPtr<FUTKGpuComputeResult> Result = MakeShared<FUTKGpuComputeResult>();

	TArray<TSharedPtr<FUTKGpuFieldSurface>> PersistentSurfaces;
	PersistentSurfaces.SetNum(Fields.Num());

	TArray<FTextureRenderTargetResource*> PersistentResources;
	PersistentResources.SetNumZeroed(Fields.Num());

	for (int32 FieldIndex = 0; FieldIndex < Fields.Num(); ++FieldIndex)
	{
		const FUTKFieldDescriptor& Field = Fields[FieldIndex];

		if (Field.Lifetime != EUTKFieldLifetime::Persistent)
			continue;

		FString SurfaceError;

		const FName DebugName(*FString::Printf(TEXT("UTK_Field_%d_%s"), FieldIndex, *Field.DebugLabel));

		TSharedPtr<FUTKGpuFieldSurface> Surface = FUTKGpuFieldSurface::Create(Field, DebugName, SurfaceError);

		if (!Surface.IsValid() || !Surface->IsValid())
		{
			OutError = FString::Printf(TEXT("Failed to create persistent GPU field %d: %s"), FieldIndex, *SurfaceError);
			return false;
		}

		UTextureRenderTarget2D* RenderTarget = Surface->GetRenderTarget();

		if (!RenderTarget)
		{
			OutError = TEXT("A persistent UTK GPU surface has no render target.");
			return false;
		}

		FTextureRenderTargetResource* Resource = RenderTarget->GameThread_GetRenderTargetResource();

		if (!Resource)
		{
			OutError = TEXT("Failed to resolve a persistent UTK render-target resource.");
			return false;
		}

		PersistentSurfaces[FieldIndex] = Surface;
		PersistentResources[FieldIndex] = Resource;

		Result->SetPersistentField(FUTKLogicalFieldHandle(FieldIndex), Surface);
	}

	OutResult = Result;


	ENQUEUE_RENDER_COMMAND(UTKExecuteComputePlan)(
		[
			Plan,
			SharedOutcome = Result->SharedOutcome,
			PreparedOperations = MoveTemp(PreparedOperations),
			PersistentSurfaces = MoveTemp(PersistentSurfaces),
			PersistentResources = MoveTemp(PersistentResources)
		](FRHICommandListImmediate& RHICmdList) mutable{
			/*
			 * PersistentSurfaces is captured intentionally to ensure the
			 * UTextureRenderTarget2D objects remain alive until execution.
			 */
			(void)PersistentSurfaces;

			auto PublishOutcome = [&SharedOutcome](EUTKGpuRenderStatus Status, FString Error){
				FScopeLock Lock(&SharedOutcome->Mutex);
				SharedOutcome->Value.Status = Status;
				SharedOutcome->Value.Error = MoveTemp(Error);
			};

			FRDGBuilder GraphBuilder(RHICmdList);

			const TArray<FUTKFieldDescriptor>& RenderFields = Plan->GetFields();
			const TArray<FUTKComputePlanOperation>& RenderOperations = Plan->GetOperations();

			TArray<FRDGTextureRef> FieldTextures;
			FieldTextures.SetNumZeroed(RenderFields.Num());

			bool bResourceCreationFailed = false;

			for (int32 FieldIndex = 0; FieldIndex < RenderFields.Num(); ++FieldIndex)
			{
				const FUTKFieldDescriptor& Field = RenderFields[FieldIndex];

				EPixelFormat PixelFormat = PF_Unknown;
				FString FormatError;

				if (!UTKGpuFieldFormat::ResolvePixelFormat(Field, PixelFormat, FormatError))
				{
					UE_LOG(LogUTKEditor, Error, TEXT("[UTK] GPU Field format failure at field %d: %s"), FieldIndex, *FormatError);
					bResourceCreationFailed = true;
					break;
				}

				const FString DebugName = FString::Printf(TEXT("UTK_RDG_Field_%d_%s"), FieldIndex, *Field.DebugLabel);

				/*
 				* RDG retains the resource-name pointer for graph validation and debugging.
 				* Store the FString in the graph allocator so its character buffer remains
 				* valid through GraphBuilder.Execute().
 				*/
				FString* StableDebugName = GraphBuilder.AllocObject<FString>(DebugName);

				const TCHAR* StableDebugNamePtr = **StableDebugName;

				if (Field.Lifetime == EUTKFieldLifetime::Persistent)
				{
					FTextureRenderTargetResource* Resource = PersistentResources.IsValidIndex(FieldIndex) ?
						PersistentResources[FieldIndex] : nullptr;

					if (!Resource)
					{
						bResourceCreationFailed = true;
						break;
					}

					FTextureRHIRef TextureRHI = Resource->GetRenderTargetTexture();

					if (!TextureRHI.IsValid())
					{
						bResourceCreationFailed = true;
						break;
					}

					FieldTextures[FieldIndex] = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(TextureRHI, StableDebugNamePtr));
				}
				else
				{
					const FRDGTextureDesc TextureDescriptor = CreateTransientTextureDescription(Field, PixelFormat);
					FieldTextures[FieldIndex] = GraphBuilder.CreateTexture(TextureDescriptor, StableDebugNamePtr);
				}

				if (!FieldTextures[FieldIndex])
				{
					bResourceCreationFailed = true;
					break;
				}
			}

			if (bResourceCreationFailed)
			{
				UE_LOG(LogUTKEditor, Error, TEXT("[UTK] Failed to create GPU compute-plan fields."));
				GraphBuilder.Execute();
				PublishOutcome(EUTKGpuRenderStatus::RenderFailed, TEXT("Failed to create GPU compute-plan fields."));
				return;
			}

			FString EmissionError;
			bool bEmissionFailed = false;

			for (const FUTKPreparedGpuOperation& Prepared : PreparedOperations)
			{
				if (!RenderOperations.IsValidIndex(Prepared.OperationIndex) || !Prepared.EmitFunction)
				{
					UE_LOG(LogUTKEditor, Error, TEXT("[UTK] Invalid prepared GPU operation at index %d."), Prepared.OperationIndex);
					bEmissionFailed = true;
					break;
				}

				const FUTKComputePlanOperation& Operation = RenderOperations[Prepared.OperationIndex];

				TArray<FRDGTextureRef, TInlineAllocator<8>> InputTextures;

				TArray<FRDGTextureRef, TInlineAllocator<8>> OutputTextures;

				InputTextures.Reserve(Operation.Inputs.Num());
				OutputTextures.Reserve(Operation.Outputs.Num());

				bool bBindingFailed = false;

				for (const FUTKLogicalFieldHandle Input : Operation.Inputs)
				{
					if (!Input.IsValid())
					{
						/*
						 * Disconnected optional input slot.
						 */
						InputTextures.Add(nullptr);
						continue;
					}

					if (!FieldTextures.IsValidIndex(Input.Index) || !FieldTextures[Input.Index])
					{
						UE_LOG(LogUTKEditor, Error, TEXT("[UTK] Operator %s could not bind input field %d."), *Operation.OperatorId.ToString(), Input.Index);

						bBindingFailed = true;
						break;
					}

					InputTextures.Add(FieldTextures[Input.Index]);
				}

				if (bBindingFailed)
				{
					bEmissionFailed = true;
					break;
				}

				for (const FUTKLogicalFieldHandle Output : Operation.Outputs)
				{
					if (!Output.IsValid() || !FieldTextures.IsValidIndex(Output.Index) || !FieldTextures[Output.Index])
					{
						UE_LOG(LogUTKEditor, Error, TEXT("[UTK] Operator %s could not bind output field %d."), *Operation.OperatorId.ToString(), Output.Index);
						bBindingFailed = true;
						break;
					}

					OutputTextures.Add(FieldTextures[Output.Index]);
				}

				if (bBindingFailed)
				{
					bEmissionFailed = true;
					break;
				}

				const FUTKGpuKernelEmitContext EmitContext
				{
					GraphBuilder,
					Operation,
					InputTextures,
					OutputTextures
				};

				FString EmitError;

				UE_LOG(LogUTKEditor, Verbose, TEXT("[UTK] Emitting GPU operation %d: Operator=%s Kernel=%s"), Prepared.OperationIndex, *Operation.OperatorId.ToString(), *Operation.GpuKernelId.ToString());

				if (!Prepared.EmitFunction(EmitContext, EmitError))
				{
					UE_LOG(LogUTKEditor, Error, TEXT("[UTK] Failed to emit GPU operation %d (%s): %s"), Prepared.OperationIndex, *Operation.OperatorId.ToString(), EmitError.IsEmpty() ? TEXT("Unknown emitter error.") : *EmitError);

					EmissionError = FString::Printf(TEXT("Operation %d  (%s): %s"), Prepared.OperationIndex, *Operation.OperatorId.ToString(), EmitError.IsEmpty() ? TEXT("Unknown emitter error.") : *EmitError);

					/*
					 * Do not add any downstream passes. They could otherwise read fields
					 * whose producer pass was never registered.
					 */
					bEmissionFailed = true;
					break;
				}
			}

			/*
			 * Execute the valid prefix even if emission failed. This keeps the builder
			 * lifecycle correct while preventing unproduced resources from being read.
			 */
			GraphBuilder.Execute();

			if (bEmissionFailed)
			{
				UE_LOG(LogUTKEditor, Error, TEXT("[UTK] GPU compute plan stopped because an operation could not be emitted."));
				
				if (EmissionError.IsEmpty())
					EmissionError = TEXT("A GPU operation could not be prepared or bound.");
				
				PublishOutcome(EUTKGpuRenderStatus::RenderFailed, MoveTemp(EmissionError));
				return;
			}
			
			PublishOutcome(EUTKGpuRenderStatus::RenderGraphExecuted, FString());
		});

	UE_LOG(LogUTKEditor, Log, TEXT("[UTK] Submitted GPU compute plan: %d operations, %d fields, %d persistent."), Operations.Num(), Fields.Num(), Plan->GetPersistentFieldCount());
	
	return true;
}