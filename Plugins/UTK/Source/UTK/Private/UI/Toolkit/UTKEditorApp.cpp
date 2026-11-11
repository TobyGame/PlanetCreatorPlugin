#include "UI/Toolkit/UTKEditorApp.h"
#include "UI/Toolkit/UTKEditorMode.h"
#include "Modules/ModuleManager.h"
#include "Assets/UTKAsset.h"
#include "Core/UTKLogger.h"
#include "Framework/Commands/GenericCommands.h"
#include "Graph/UTKGraph.h"
#include "Graph/UTKGraphSchema.h"
#include "Graph/Nodes/UTKNodeSettings.h"
#include "Graph/Nodes/UTKNode.h"
#include "Graph/UTKGraphEvaluation.h"
#include "UI/Graph/UTKGraphCommands.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/SoftObjectPtr.h"

#define LOCTEXT_NAMESPACE "UTKEditor"

TWeakPtr<FUTKEditorApp> FUTKEditorApp::LastInstance;

namespace
{
	constexpr TCHAR UTKDefaultNanitePreviewMeshPath[] =
		TEXT("/UTK/UTK_DefaultPlane.UTK_DefaultPlane");

	constexpr TCHAR UTKDefaultNaniteDisplacementMaterialPath[] =
		TEXT("/UTK/MI_UTK_NaniteHeightPreview.MI_UTK_NaniteHeightPreview");

	UStaticMesh* GetDefaultNanitePreviewMesh()
	{
		static TWeakObjectPtr<UStaticMesh> CachedMesh;

		if (!CachedMesh.IsValid())
		{
			const TSoftObjectPtr<UStaticMesh> MeshPtr{ FSoftObjectPath(UTKDefaultNanitePreviewMeshPath) };
			CachedMesh = MeshPtr.LoadSynchronous();

			if (!CachedMesh.IsValid())
			{
				UE_LOG(
					LogUTKEditor,
					Warning,
					TEXT("[UTK] Failed to load default Nanite preview mesh: %s"),
					UTKDefaultNanitePreviewMeshPath);
			}
		}

		return CachedMesh.Get();
	}

	UMaterialInterface* GetDefaultNaniteDisplacementMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> CachedMaterial;

		if (!CachedMaterial.IsValid())
		{
			const TSoftObjectPtr<UMaterialInterface> MaterialPtr{ FSoftObjectPath(UTKDefaultNaniteDisplacementMaterialPath) };
			CachedMaterial = MaterialPtr.LoadSynchronous();

			if (!CachedMaterial.IsValid())
			{
				UE_LOG(
					LogUTKEditor,
					Warning,
					TEXT("[UTK] Failed to load default Nanite displacement material: %s"),
					UTKDefaultNaniteDisplacementMaterialPath);
			}
		}

		return CachedMaterial.Get();
	}
}

void FUTKEditorApp::InitUTKEditor(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, UObject* UTKAsset)
{
	LastInstance = SharedThis(this);

	EditingObject = Cast<UUTKAsset>(UTKAsset);

	if (!EditingObject.Get())
		return;

	GEditor->RegisterForUndo(this);

	if (!FUTKGraphCommands::IsRegistered())
		FUTKGraphCommands::Register();

	// Commands list for the editor
	BindEditorCommands();

	bSuppressChangeNotifications = true;

	InitializeWorkingAsset(EditingObject.Get());

	if (UTKGraph.Get())
	{
		GraphChangedListenerHandle = UTKGraph->AddOnGraphChangedHandler(
			FOnGraphChanged::FDelegate::CreateRaw(this, &FUTKEditorApp::OnWorkingGraphChanged));
	}

	ObjectPropChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(
		this,
		&FUTKEditorApp::OnWorkingObjectPropertyChanged);

	TransactionHandle = FCoreUObjectDelegates::OnObjectTransacted.AddRaw(
		this,
		&FUTKEditorApp::OnObjectTransected);

	InitAssetEditor(
		Mode,
		InitToolkitHost,
		FName("UTKEditorApp"),
		FTabManager::FLayout::NullLayout,
		true,
		true,
		UTKAsset
	);

	AddApplicationMode(TEXT("UTKEditorMode"), MakeShareable(new FUTKEditorMode(SharedThis(this))));
	SetCurrentMode(TEXT("UTKEditorMode"));

	bSuppressChangeNotifications = false;

	CachedGraphConnectionHash = ComputeWorkingGraphConnectionHash();
	bHasCachedGraphConnectionHash = true;

	bWorkingDirty = false;
}

TSharedPtr<FUTKEditorApp> FUTKEditorApp::GetLastInstance()
{
	return LastInstance.Pin();
}

void FUTKEditorApp::SetFocusedNode(UUTKNode* InNode)
{
	if (InNode && (!GetGraph() || !GetGraph()->Nodes.Contains(InNode)))
		return;

	if (FocusedNode.Get() == InNode)
		return;

	FocusedNode = InNode;

	PreviewTargetChanged.Broadcast();

	MarkPreviewSettingsChanged();
	EvaluateCurrentSelectionForPreview();
}

void FUTKEditorApp::MarkGraphDirty()
{
	++GraphRevision;
	bWorkingDirty = true;

	if (bIsClosing)
		return;

	RegenerateMenusAndToolbars();
}

void FUTKEditorApp::MarkPreviewSettingsChanged()
{
	if (bIsClosing)
		return;

	++PreviewRevision;
}

bool FUTKEditorApp::IsNodeFocusedForPreview(const UUTKNode* Node) const
{
	return IsPreviewLockedToNode(Node);
}

bool FUTKEditorApp::IsPreviewLockedToNode(const UUTKNode* Node) const
{
	return FocusedNode.Get() == Node;
}

void FUTKEditorApp::TogglePreviewLockForNode(UUTKNode* InNode)
{
	if (!InNode)
		return;

	// If the same node is already locked, unlock it.
	// Otherwise, move the lock to this node.
	if (FocusedNode.Get() == InNode)
		SetFocusedNode(nullptr);
	else
		SetFocusedNode(InNode);
}

void FUTKEditorApp::TogglePreviewLockForSelectedNode()
{
	if (!SelectedNode.IsValid())
		return;

	TogglePreviewLockForNode(SelectedNode.Get());
}

bool FUTKEditorApp::CanTogglePreviewLockForSelectedNode() const
{
	return SelectedNode.IsValid();
}

bool FUTKEditorApp::IsSelectedNodeLockedForPreview() const
{
	return SelectedNode.IsValid() && IsPreviewLockedToNode(SelectedNode.Get());
}

void FUTKEditorApp::InitializeWorkingAsset(UUTKAsset* InOriginal)
{
	WorkingObject = Cast<UUTKAsset>(StaticDuplicateObject(
		InOriginal,
		GetTransientPackage(),
		NAME_None,
		~RF_Standalone,
		InOriginal->GetClass()));


	if (WorkingObject.Get())
	{
		WorkingObject->SetFlags(RF_Transactional);
		WorkingObject->RefreshPreviewDerivedValues();

		if (!WorkingObject->Graph)
		{
			WorkingObject->Graph = NewObject<UUTKGraph>(WorkingObject.Get(),
				UUTKGraph::StaticClass(),
				NAME_None,
				RF_Transactional);

			WorkingObject->Graph->Schema = UUTKGraphSchema::StaticClass();
		}
		else if (!WorkingObject->Graph->Schema)
		{
			WorkingObject->Graph->Schema = UUTKGraphSchema::StaticClass();
		}

		UTKGraph = WorkingObject->Graph;
		PreviewOutputPinOverrides.Empty();

		CachedGraphConnectionHash = 0;
		bHasCachedGraphConnectionHash = false;
	}

	bWorkingDirty = false;
}

UUTKGraph* FUTKEditorApp::GetGraph() const
{
	return UTKGraph.Get();
}

uint32 FUTKEditorApp::ComputeWorkingGraphConnectionHash() const
{
	if (!UTKGraph.Get())
		return 0;

	TArray<uint32> EdgeHashes;
	EdgeHashes.Reserve(256);

	for (UEdGraphNode* Node : UTKGraph->Nodes)
	{
		if (!Node)
			continue;

		const FGuid NodeGuid = Node->NodeGuid;

		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (!Pin)
				continue;

			if (Pin->Direction != EGPD_Input)
				continue;

			if (Pin->LinkedTo.Num() <= 0 || !Pin->LinkedTo[0])
				continue;

			UEdGraphPin* Linked = Pin->LinkedTo[0];
			UEdGraphNode* UpNode = Linked->GetOwningNode();

			if (!UpNode)
				continue;

			const FGuid UpGuid = UpNode->NodeGuid;

			uint32 H = 0;
			H = HashCombine(H, GetTypeHash(UpGuid));
			H = HashCombine(H, GetTypeHash(Linked->PinName));
			H = HashCombine(H, GetTypeHash(NodeGuid));
			H = HashCombine(H, GetTypeHash(Pin->PinName));

			EdgeHashes.Add(H);
		}
	}

	Algo::Sort(EdgeHashes);

	uint32 FinalHash = 0;
	for (uint32 H : EdgeHashes)
		FinalHash = HashCombine(FinalHash, H);

	return FinalHash;
}

FName FUTKEditorApp::GetPreviewOutputPinOverrideForNode(const UUTKNode* Node) const
{
	if (!Node)
		return NAME_None;

	if (const FName* Found = PreviewOutputPinOverrides.Find(Node->NodeGuid))
		return *Found;

	return NAME_None;
}

void FUTKEditorApp::SetPreviewOutputPinOverrideForNode(const UUTKNode* Node, FName OutputPinName)
{
	if (!Node)
		return;

	if (!OutputPinName.IsNone())
	{
		const FUTKNodePinDefinition* Pin = Node->FindPinDefinition(OutputPinName, EGPD_Output);

		if (!Pin || Pin->DefaultLayerName.IsNone())
			OutputPinName = NAME_None;
	}

	if (GetPreviewOutputPinOverrideForNode(Node) == OutputPinName)
		return;

	if (OutputPinName.IsNone())
		PreviewOutputPinOverrides.Remove(Node->NodeGuid);
	else
		PreviewOutputPinOverrides.Add(Node->NodeGuid, OutputPinName);

	PreviewTargetChanged.Broadcast();
}

FUTKPreviewTarget FUTKEditorApp::ResolvePreviewTarget() const
{
	FUTKPreviewTarget ResolvedTarget;

	UUTKGraph* WorkingGraph = GetGraph();

	if (bIsClosing || !WorkingGraph)
		return ResolvedTarget;

	auto IsInWorgingGraph = [WorkingGraph](UUTKNode* CandidateNode){
		return CandidateNode && WorkingGraph->Nodes.Contains(CandidateNode);
	};

	if (IsInWorgingGraph(FocusedNode.Get()))
		ResolvedTarget.Node = FocusedNode.Get();
	else if (IsInWorgingGraph(SelectedNode.Get()))
		ResolvedTarget.Node = SelectedNode.Get();

	if (!ResolvedTarget.Node)
		return ResolvedTarget;

	const FName OverrideName = GetPreviewOutputPinOverrideForNode(ResolvedTarget.Node);

	const FUTKNodePinDefinition* FallbackPin = nullptr;

	for (const FUTKNodePinDefinition& Pin : ResolvedTarget.Node->GetDefinition().Pins)
	{
		if (Pin.bInput || Pin.DefaultLayerName.IsNone())
			continue;

		if (!FallbackPin)
			FallbackPin = &Pin;

		if (!OverrideName.IsNone() && Pin.Name == OverrideName)
		{
			ResolvedTarget.OutputPinName = Pin.Name;
			ResolvedTarget.LayerName = Pin.DefaultLayerName;
			return ResolvedTarget;
		}
	}

	// Preserve the existing first-declared-output fallback
	if (FallbackPin)
	{
		ResolvedTarget.OutputPinName = FallbackPin->Name;
		ResolvedTarget.LayerName = FallbackPin->DefaultLayerName;
	}

	return ResolvedTarget;
}

FUTKPreviewTerrainMapping FUTKEditorApp::MakePreviewTerrainMapping() const
{
	const UUTKAsset* Asset = GetWorkingAsset();

	const int32 Resolution = GetPreviewResolution();

	const float WidthMeters = Asset ? Asset->PreviewWidthMeters : 5000.0f;
	const float MaxHeightMeters = Asset ? Asset->PreviewMaxHeightMeters : 2500.0f;

	FUTKPreviewTerrainMapping Mapping = FUTKPreviewTerrainMapping::Make(Resolution, WidthMeters, MaxHeightMeters);

	Mapping.PreferredBackend = Asset ? Asset->PreviewBackend : EUTKPreviewBackend::DynamicMesh;

	Mapping.NanitePreviewMesh = GetDefaultNanitePreviewMesh();
	Mapping.NaniteDisplacementMaterial = GetDefaultNaniteDisplacementMaterial();

	return Mapping;
}

FUTKPreviewTerrainMapping FUTKEditorApp::GetPreviewTerrainMapping() const
{
	return MakePreviewTerrainMapping();
}

TSharedPtr<FUTKTerrain> FUTKEditorApp::EvaluatePreview(int32 ResolutionX, int32 ResolutionY, int32 Seed, FName& OutPreviewLayerName)
{
	OutPreviewLayerName = NAME_None;

	const FUTKPreviewTarget ResolvedTarget = ResolvePreviewTarget();

	if (!ResolvedTarget.IsValid())
		return nullptr;

	FUTKNodeExecutionContext Context(ResolutionX, ResolutionY, Seed);

	Context.GraphRevision = GraphRevision;
	Context.PreviewRevision = PreviewRevision;

	OutPreviewLayerName = ResolvedTarget.LayerName;

	return EvaluateNodeOutput(ResolvedTarget.Node, ResolvedTarget.OutputPinName, Context);
}

void FUTKEditorApp::UpdatePreviewTexture(const TSharedPtr<FUTKTerrain>& Terrain, FName LayerName)
{
	if (!Terrain.IsValid() || !Terrain->IsValid())
	{
		PreviewTexture.Reset();
		return;
	}

	const FUTKLayer* Layer = Terrain->FindLayer(LayerName);

	if (!Layer)
	{
		UE_LOG(LogUTKEditor, Error, TEXT("[UTK] 2D preview could not find requested layer '%s'."), *LayerName.ToString());

		PreviewTexture.Reset();
		return;
	}

	const FUTKBuffer2D& Buffer = *Layer->Data;

	if (!Buffer.IsValid())
	{
		UE_LOG(LogUTKEditor, Error, TEXT("[UTK] 2D preview layer '%s' has no valid CPU buffer."), *LayerName.ToString());

		PreviewTexture.Reset();
		return;
	}

	const int32 Width = Buffer.Width;
	const int32 Height = Buffer.Height;

	if (Width <= 0 || Height <= 0)
	{
		PreviewTexture.Reset();
		return;
	}

	float MinValue = TNumericLimits<float>::Max();
	float MaxValue = TNumericLimits<float>::Lowest();

	for (int32 Y = 0; Y < Height; ++Y)
	{
		for (int32 X = 0; X < Width; ++X)
		{
			const float V = Buffer.Get(X, Y);

			MinValue = FMath::Min(MinValue, V);
			MaxValue = FMath::Max(MaxValue, V);
		}
	}

	if (!FMath::IsFinite(MinValue) || !FMath::IsFinite(MaxValue) || MinValue >= MaxValue)
	{
		MinValue = 0.0f;
		MaxValue = 1.0f;
	}

	const float RangeInv = 1.0f / (MaxValue - MinValue);

	const bool bNeedsNewTexture =
		!PreviewTexture.IsValid() ||
		PreviewTexture->GetSizeX() != Width ||
		PreviewTexture->GetSizeY() != Height;

	if (bNeedsNewTexture)
	{
		PreviewTexture.Reset(UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8));

		if (!PreviewTexture.IsValid())
			return;

		PreviewTexture->MipGenSettings = TMGS_NoMipmaps;
		PreviewTexture->SRGB = false;
	}

	FTexture2DMipMap& Mip = PreviewTexture->GetPlatformData()->Mips[0];

	void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
	FColor* Dest = static_cast<FColor*>(Data);

	for (int32 Y = 0; Y < Height; ++Y)
	{
		for (int32 X = 0; X < Width; ++X)
		{
			const float V = Buffer.Get(X, Y);
			const float Normalized = FMath::Clamp((V - MinValue) * RangeInv, 0.0f, 1.0f);
			const uint8 Gray = static_cast<uint8>(Normalized * 255.0f + 0.5f);

			Dest[Y * Width + X] = FColor(Gray, Gray, Gray, 255);
		}
	}

	Mip.BulkData.Unlock();
	PreviewTexture->UpdateResource();
}

void FUTKEditorApp::EvaluateCurrentSelectionForPreview()
{
	const FUTKPreviewTerrainMapping Mapping = MakePreviewTerrainMapping();

	auto BroadcastFlatPreview = [this, &Mapping](){
		PreviewTexture.Reset();
		PreviewTerrainCleared.Broadcast(Mapping);
	};

	UUTKNode* PreviewNode = nullptr;

	const FUTKPreviewTarget ResolvedTarget = ResolvePreviewTarget();

	if (!ResolvedTarget.IsValid())
	{
		BroadcastFlatPreview();
		return;
	}

	const int32 PreviewRes = GetPreviewResolution();
	const int32 PreviewSeed = GetPreviewSeed();

	FName PreviewLayerName(NAME_None);

	TSharedPtr<FUTKTerrain> Terrain =
		EvaluatePreview(PreviewRes, PreviewRes, PreviewSeed, PreviewLayerName);

	if (!Terrain.IsValid() || !Terrain->IsValid())
	{
		BroadcastFlatPreview();
		return;
	}

	if (PreviewLayerName.IsNone())
	{
		BroadcastFlatPreview();
		return;
	}

	const FUTKLayer* PreviewLayer = Terrain->FindLayer(PreviewLayerName);
	if (!PreviewLayer || !PreviewLayer->Data->IsValid())
	{
		BroadcastFlatPreview();
		return;
	}

	UpdatePreviewTexture(Terrain, PreviewLayerName);
	PreviewTerrainChanged.Broadcast(Terrain, PreviewLayerName, Mapping);
}

void FUTKEditorApp::OnWorkingGraphChanged(const FEdGraphEditAction& Action)
{
	if (bIsClosing || bSuppressChangeNotifications) return;

	PreviewTargetChanged.Broadcast();

	const uint32 NewHash = ComputeWorkingGraphConnectionHash();

	const bool bTopologyChanged = !bHasCachedGraphConnectionHash || NewHash != CachedGraphConnectionHash;

	if (!bTopologyChanged)
	{
		MarkGraphDirty();
		return;
	}

	CachedGraphConnectionHash = NewHash;
	bHasCachedGraphConnectionHash = true;

	MarkGraphDirty();

	if (SelectedNode.IsValid() || FocusedNode.IsValid())
		EvaluateCurrentSelectionForPreview();
}

void FUTKEditorApp::OnWorkingObjectPropertyChanged(UObject* Object, struct FPropertyChangedEvent& Event)
{
	if (bIsClosing || bSuppressChangeNotifications) return;

	if (!WorkingObject.Get() || !Object) return;

	const bool bBelongsToWorkingAsset = Object == WorkingObject.Get() || Object->IsIn(WorkingObject.Get());

	if (!bBelongsToWorkingAsset) return;

	bool bShouldReevaluatePreview = false;

	if (UUTKNodeSettings* Settings = Cast<UUTKNodeSettings>(Object))
	{
		if (UUTKNode* Owner = Cast<UUTKNode>(Settings->GetOuter()))
		{
			Owner->InvalidateCache();
		}
		bShouldReevaluatePreview = true;
	}

	if (Object == WorkingObject.Get() && Event.Property)
	{
		const FName PropertyName = Event.Property->GetFName();

		const bool bPreviewPropertyChanged =
			PropertyName == GET_MEMBER_NAME_CHECKED(UUTKAsset, PreviewResolution) ||
			PropertyName == GET_MEMBER_NAME_CHECKED(UUTKAsset, PreviewSeed) ||
			PropertyName == GET_MEMBER_NAME_CHECKED(UUTKAsset, PreviewBackend) ||
			PropertyName == GET_MEMBER_NAME_CHECKED(UUTKAsset, PreviewWidthMeters) ||
			PropertyName == GET_MEMBER_NAME_CHECKED(UUTKAsset, PreviewMaxHeightMeters);

		if (bPreviewPropertyChanged)
		{
			if (UUTKAsset* Asset = Cast<UUTKAsset>(Object))
				Asset->RefreshPreviewDerivedValues();

			MarkPreviewSettingsChanged();
			bShouldReevaluatePreview = true;
		}
	}

	MarkGraphDirty();

	if (bShouldReevaluatePreview)
		EvaluateCurrentSelectionForPreview();
}

void FUTKEditorApp::OnObjectTransected(UObject* Object, const class FTransactionObjectEvent& Event)
{
	if (bIsClosing || bSuppressChangeNotifications) return;

	if (!WorkingObject.Get() || !Object) return;

	if (Object == WorkingObject.Get() || Object->IsIn(WorkingObject.Get()))
	{
		MarkGraphDirty();
	}
}

static void CopyEditableProps(UObject* From, UObject* To)
{
	UClass* Cls = To->GetClass();
	for (TFieldIterator<FProperty> It(Cls, EFieldIterationFlags::IncludeSuper); It; ++It)
	{
		FProperty* Prop = *It;

		const FName PName = Prop->GetFName();
		if (PName == TEXT("Graph")) { continue; }
		if (!Prop->HasAnyPropertyFlags(CPF_Edit)) { continue; }
		if (Prop->HasAnyPropertyFlags(CPF_Transient)) { continue; }

		Prop->CopyCompleteValue_InContainer(To, From);
	}
}

void FUTKEditorApp::ApplyWorkingToOriginal()
{
	if (!EditingObject.Get() || !WorkingObject.Get()) return;

	// Apply changes to the original asset (wrapped in Modify() so Undo/Redo works).
	EditingObject->Modify();

	CopyEditableProps(WorkingObject.Get(), EditingObject.Get());
	EditingObject->RefreshPreviewDerivedValues();

	if (WorkingObject->Graph)
	{
		if (EditingObject->Graph)
		{
			EditingObject->Graph->Modify();
			EditingObject->Graph->ClearFlags(RF_Public | RF_Standalone);
			// Rename returns a value; cast to void to avoid "expression result is not used" warnings.
			EditingObject->Graph->Rename(nullptr,
				GetTransientPackage(),
				REN_DontCreateRedirectors | REN_NonTransactional);
		}

		UUTKGraph* NewGraph = DuplicateObject<UUTKGraph>(WorkingObject->Graph, EditingObject.Get());
		if (NewGraph)
		{
			NewGraph->SetFlags(RF_Transactional);
			if (!NewGraph->Schema)
			{
				NewGraph->Schema = UUTKGraphSchema::StaticClass();
			}
			EditingObject->Graph = NewGraph;
		}
	}

	EditingObject->MarkPackageDirty();

	bWorkingDirty = false;

	if (!bIsClosing)
		RegenerateMenusAndToolbars();
}

void FUTKEditorApp::SaveAsset_Execute()
{
	if (bWorkingDirty)
	{
		ApplyWorkingToOriginal();
	}

	FWorkflowCentricApplication::SaveAsset_Execute();
}

void FUTKEditorApp::BindEditorCommands()
{
	GetToolkitCommands()->MapAction(
		FGenericCommands::Get().Delete,
		FExecuteAction::CreateSP(this, &FUTKEditorApp::DeleteSelectedNodes),
		FCanExecuteAction::CreateSP(this, &FUTKEditorApp::CanDeleteNodes)
	);

	GetToolkitCommands()->MapAction(
		FGenericCommands::Get().Undo,
		FExecuteAction::CreateSP(this, &FUTKEditorApp::Undo)
	);

	GetToolkitCommands()->MapAction(
		FGenericCommands::Get().Redo,
		FExecuteAction::CreateSP(this, &FUTKEditorApp::Redo)
	);

	GetToolkitCommands()->MapAction(
		FUTKGraphCommands::Get().LockPreview,
		FExecuteAction::CreateSP(this, &FUTKEditorApp::TogglePreviewLockForSelectedNode),
		FCanExecuteAction::CreateSP(this, &FUTKEditorApp::CanTogglePreviewLockForSelectedNode)
	);
}

bool FUTKEditorApp::OnRequestClose(EAssetEditorCloseReason InCloseReason)
{
	if (!bWorkingDirty)
	{
		bIsClosing = true;
		bSuppressChangeNotifications = true;
		return true;
	}

	const EAppReturnType::Type Reply = FMessageDialog::Open(
		EAppMsgType::YesNoCancel,
		LOCTEXT("UTK_ClosePrompt", "Save changes to this asset before closing?"));

	switch (Reply)
	{
	case EAppReturnType::Yes:
		bIsClosing = true;
		bSuppressChangeNotifications = true;
		SaveAsset_Execute();
		return true;

	case EAppReturnType::No:
		bIsClosing = true;
		bSuppressChangeNotifications = true;
		return true;

	default:
		// User canceled — do NOT set bIsClosing so the editor remains functional.
		return false;
	}
}

void FUTKEditorApp::OnClose()
{
	bIsClosing = true;
	bSuppressChangeNotifications = true;

	// Clear all delegates to avoid calling into stale objects.
	SelectedNodeChanged.Clear();
	PreviewTerrainChanged.Clear();
	PreviewTerrainCleared.Clear();
	PreviewTargetChanged.Clear();

	if (UTKGraph.Get() && GraphChangedListenerHandle.IsValid())
	{
		UTKGraph->RemoveOnGraphChangedHandler(GraphChangedListenerHandle);
		GraphChangedListenerHandle.Reset();
	}

	if (ObjectPropChangedHandle.IsValid())
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropChangedHandle);
		ObjectPropChangedHandle.Reset();
	}

	if (TransactionHandle.IsValid())
	{
		FCoreUObjectDelegates::OnObjectTransacted.Remove(TransactionHandle);
		TransactionHandle.Reset();
	}

	GEditor->UnregisterForUndo(this);

	// Release widget/UObject references that might prevent proper destruction.
	GraphUI.Reset();
	PreviewTexture.Reset();

	FWorkflowCentricApplication::OnClose();
}

void FUTKEditorApp::GetSaveableObjects(TArray<UObject*>& OutObjects) const
{
	if (!EditingObject.Get())
	{
		return;
	}

	if (bWorkingDirty)
	{
		OutObjects.Add(const_cast<UUTKAsset*>(EditingObject.Get()));
		return;
	}
	if (UPackage* Package = EditingObject->GetOutermost())
	{
		if (Package->IsDirty())
		{
			OutObjects.Add(const_cast<UUTKAsset*>(EditingObject.Get()));
		}
	}
}

void FUTKEditorApp::DeleteSelectedNodes()
{
	if (!GraphUI.IsValid())
		return;

	const FGraphPanelSelectionSet SelectedNodes = GraphUI->GetSelectedNodes();
	if (SelectedNodes.Num() == 0)
		return;

	const FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "UTK_DeleteNode", "Delete Nodes"));
	UTKGraph->Modify();

	for (UObject* NodeObj : SelectedNodes)
	{
		if (UUTKNode* Node = Cast<UUTKNode>(NodeObj))
		{
			Node->Modify();
			Node->DestroyNode();
		}
	}

	GraphUI->ClearSelectionSet();
}

bool FUTKEditorApp::CanDeleteNodes()
{
	return GraphUI.IsValid()
		&& GraphUI->GetSelectedNodes().Num() > 0;

}

void FUTKEditorApp::Undo()
{
	GEditor->UndoTransaction();
	if (GraphUI.IsValid())
	{
		GraphUI->NotifyGraphChanged();
	}
}

void FUTKEditorApp::Redo()
{
	GEditor->RedoTransaction();
	if (GraphUI.IsValid())
	{
		GraphUI->NotifyGraphChanged();
	}
}

void FUTKEditorApp::PostUndo(bool bSuccess)
{
	if (GraphUI.IsValid())
	{
		GraphUI->NotifyGraphChanged();
	}

	if (bSuccess && !bIsClosing && !bSuppressChangeNotifications)
	{
		PreviewTargetChanged.Broadcast();
	}
}

void FUTKEditorApp::PostRedo(bool bSuccess)
{
	if (GraphUI.IsValid())
	{
		GraphUI->NotifyGraphChanged();
	}

	if (bSuccess && !bIsClosing && !bSuppressChangeNotifications)
	{
		PreviewTargetChanged.Broadcast();
	}
}

FText FUTKEditorApp::GetToolkitName() const
{
	const FText BaseName = GetBaseToolkitName();

	if (EditingObject.Get())
	{
		if (bWorkingDirty)
		{
			return FText::FromString(BaseName.ToString() + TEXT(" *"));
		}
		if (UPackage* Package = EditingObject->GetOutermost())
		{
			if (Package->IsDirty())
			{
				return FText::FromString(BaseName.ToString() + TEXT(" *"));
			}
		}
	}

	return BaseName;
}

void FUTKEditorApp::OnGraphSelectionChanged(const TSet<UObject*>& NewSelection)
{
	if (bIsClosing || bSuppressChangeNotifications) return;

	UUTKNode* NewSelectedNode = nullptr;

	if (NewSelection.Num() == 1)
	{
		auto It = NewSelection.begin();
		if (It)
		{
			NewSelectedNode = Cast<UUTKNode>(*It);
		}
	}
	else if (NewSelection.Num() > 1)
	{
		for (UObject* Object : NewSelection)
		{
			if (UUTKNode* AsNode = Cast<UUTKNode>(Object))
			{
				NewSelectedNode = AsNode;
				break;
			}
		}
	}

	UUTKNode* OldNode = SelectedNode.Get();
	SelectedNode = NewSelectedNode;

	if (OldNode != NewSelectedNode)
	{
		SelectedNodeChanged.Broadcast(NewSelectedNode);
		PreviewTargetChanged.Broadcast();
		EvaluateCurrentSelectionForPreview();
	}
}

int32 FUTKEditorApp::GetPreviewResolution() const
{
	if (const UUTKAsset* Asset = GetWorkingAsset())
		return UUTKAsset::NormalizePreviewResolution(Asset->PreviewResolution);

	return 512;
}

int32 FUTKEditorApp::GetPreviewSeed() const
{
	if (UUTKAsset* Asset = GetWorkingAsset())
	{
		return Asset->PreviewSeed;
	}

	return 0;
}

#undef LOCTEXT_NAMESPACE