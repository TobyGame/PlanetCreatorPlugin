#pragma once

#include "CoreMinimal.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"
#include "WorkflowOrientedApp/WorkflowCentricApplication.h"
#include "Core/UTKTerrainTypes.h"
#include "Preview/UTKPreviewTerrainTypes.h"

class UUTKAsset;
class UUTKGraph;
class FUTKEditorMode;
class UUTKNode;
class UUTKEditorPreviewSettings;

/** Transient editor-thread snapshot. Does not own data or resources. */
struct FUTKPreviewTarget
{
	UUTKNode* Node = nullptr;
	FName OutputPinName = NAME_None;
	FName LayerName = NAME_None;

	bool IsValid() const
	{
		return Node && !OutputPinName.IsNone() && !LayerName.IsNone();
	}
};

DECLARE_MULTICAST_DELEGATE(FUTKOnPreviewTargetChanged);
DECLARE_MULTICAST_DELEGATE_OneParam(FUTKOnSelectedNodeChanged, UUTKNode*)
DECLARE_MULTICAST_DELEGATE_ThreeParams(FUTKOnPreviewTerrainChanged, const TSharedPtr<FUTKTerrain>&, FName, const FUTKPreviewTerrainMapping&)
DECLARE_MULTICAST_DELEGATE_OneParam(FUTKOnPreviewTerrainCleared, const FUTKPreviewTerrainMapping&)

/**
 * Core class for the UTK Generator Tool Editor
 */
class FUTKEditorApp : public FWorkflowCentricApplication
                      , public FEditorUndoClient
{
public:
	void InitUTKEditor(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, UObject* UTKAsset);

	virtual FName GetToolkitFName() const override { return FName("UTKEditor"); }
	virtual FText GetBaseToolkitName() const override { return FText::FromString("UTK Editor"); }
	virtual FText GetToolkitName() const;
	virtual FString GetWorldCentricTabPrefix() const override { return TEXT("UTKEditor"); }
	virtual FLinearColor GetWorldCentricTabColorScale() const override { return FLinearColor::White; }

	static TSharedPtr<FUTKEditorApp> GetLastInstance();

	UUTKGraph* GetGraph() const;
	UUTKAsset* GetWorkingAsset() const { return WorkingObject.Get(); }
	void SetWorkingGraphUI(TSharedPtr<SGraphEditor> InGrapUI) { GraphUI = InGrapUI; }
	int32 GetPreviewResolution() const;
	int32 GetPreviewSeed() const;
	FUTKPreviewTerrainMapping GetPreviewTerrainMapping() const;

	TSharedPtr<FUTKTerrain> EvaluatePreview(int32 ResolutionX, int32 ResolutionY, int32 Seed, FName& OutPreviewLayerName);
	void UpdatePreviewTexture(const TSharedPtr<FUTKTerrain>& Terrain, FName LayerName);
	UTexture2D* GetPreviewTexture() const { return PreviewTexture.Get(); }
	void EvaluateCurrentSelectionForPreview();
	FName GetPreviewOutputPinOverrideForNode(const UUTKNode* Node) const;
	void SetPreviewOutputPinOverrideForNode(const UUTKNode* Node, FName OutputPinName);
	FUTKPreviewTarget ResolvePreviewTarget() const;

	UUTKNode* GetSelectedNode() const { return SelectedNode.Get(); }

	FUTKOnSelectedNodeChanged& OnSelectedNodeChanged() { return SelectedNodeChanged; }
	FUTKOnPreviewTerrainChanged& OnPreviewTerrainChanged() { return PreviewTerrainChanged; }
	FUTKOnPreviewTerrainCleared& OnPreviewTerrainCleared() { return PreviewTerrainCleared; }
	FUTKOnPreviewTargetChanged& OnPreviewTargetChanged() { return PreviewTargetChanged; }

	void OnGraphSelectionChanged(const TSet<UObject*>& NewSelection);

	virtual void OnClose() override;
	virtual bool OnRequestClose(EAssetEditorCloseReason InCloseReason) override;

	// Deletion logic
	void DeleteSelectedNodes();
	bool CanDeleteNodes();

	// Undo/Redo system
	virtual void Undo();
	virtual void Redo();
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;

	// -------- Evaluation / caching info -----------
	uint64 GetGraphRevision() const { return GraphRevision; }
	uint64 GetPreviewRevision() const { return PreviewRevision; }
	UUTKNode* GetFocusedNode() const { return FocusedNode.Get(); }
	void SetFocusedNode(UUTKNode* InNode);
	void MarkGraphDirty();
	void MarkPreviewSettingsChanged();
	bool IsNodeFocusedForPreview(const UUTKNode* Node) const;

	UUTKNode* GetLockedPreviewNode() const { return FocusedNode.Get(); }
	bool HasLockedPreviewNode() const { return FocusedNode.IsValid(); }
	bool IsPreviewLockedToNode(const UUTKNode* Node) const;

	void TogglePreviewLockForNode(UUTKNode* InNode);
	void TogglePreviewLockForSelectedNode();
	bool CanTogglePreviewLockForSelectedNode() const;
	bool IsSelectedNodeLockedForPreview() const;

private:
	TObjectPtr<UUTKAsset> EditingObject = nullptr;
	TObjectPtr<UUTKAsset> WorkingObject = nullptr;
	TObjectPtr<UUTKGraph> UTKGraph = nullptr;

	TSharedPtr<FUTKEditorMode> UTKEditorMode;
	TSharedPtr<SGraphEditor> GraphUI = nullptr;

	TWeakObjectPtr<UUTKNode> SelectedNode;
	FUTKOnSelectedNodeChanged SelectedNodeChanged;
	FUTKOnPreviewTerrainChanged PreviewTerrainChanged;
	FUTKOnPreviewTerrainCleared PreviewTerrainCleared;
	FUTKOnPreviewTargetChanged PreviewTargetChanged;

	bool bWorkingDirty = false;
	bool bIsClosing = false;

	TMap<FGuid, FName> PreviewOutputPinOverrides;

protected:
	virtual void SaveAsset_Execute() override;
	virtual void GetSaveableObjects(TArray<UObject*>& OutObjects) const override;

	uint64 GraphRevision = 0;
	uint64 PreviewRevision = 0;
	TWeakObjectPtr<UUTKNode> FocusedNode;

	// FUTKEditorApp is not a UObject, so keep the transient texture rooted explicitly.
	TStrongObjectPtr<UTexture2D> PreviewTexture;

	// When true, change/transaction/property notifications are ignored. Used during initialization
	// to avoid marking the working asset dirty because of editor-side transient setup operations.
	bool bSuppressChangeNotifications = false;

	FDelegateHandle GraphChangedListenerHandle;
	FDelegateHandle ObjectPropChangedHandle;
	FDelegateHandle TransactionHandle;

private:
	void InitializeWorkingAsset(UUTKAsset* InOriginal);
	void OnWorkingGraphChanged(const FEdGraphEditAction& Action);
	void OnWorkingObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);
	void OnObjectTransected(UObject* Object, const FTransactionObjectEvent& Event);
	void ApplyWorkingToOriginal();
	uint32 ComputeWorkingGraphConnectionHash() const;
	FUTKPreviewTerrainMapping MakePreviewTerrainMapping() const;
	void BindEditorCommands();

	static TWeakPtr<FUTKEditorApp> LastInstance;
	uint32 CachedGraphConnectionHash = 0;
	bool bHasCachedGraphConnectionHash = false;
};