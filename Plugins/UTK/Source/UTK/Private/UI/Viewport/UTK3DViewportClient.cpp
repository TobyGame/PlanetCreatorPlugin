#include "UI/Viewport/UTK3DViewportClient.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Preview/UTKTerrainPreviewActor.h"
#include "Preview/UTKTerrainPreviewComponent.h"
#include "Settings/EditorViewportSettings.h"


FUTK3DViewportClient::FUTK3DViewportClient(TWeakPtr<FUTKEditorApp> InEditorApp, const TSharedRef<SEditorViewport>& InViewportWidget)
	: FUTKPreviewSceneHolder()
	  , FEditorViewportClient(nullptr, &UTKPreviewScene, InViewportWidget)
	  , EditorApp(InEditorApp)
{
	FEditorViewportClient::SetViewMode(VMI_Lit);

	// Preview guides
	EngineShowFlags.SetGrid(true);
	DrawHelper.bDrawGrid = true;
	DrawHelper.bDrawPivot = false;

	EngineShowFlags.SetSelectionOutline(false);
	EngineShowFlags.SetSelection(false);
	EngineShowFlags.SetModeWidgets(false);
	EngineShowFlags.SetPivot(false);

	// Allow the project's ant-aliasing method, including TAA/TSR.
	EngineShowFlags.SetAntiAliasing(true);
	EngineShowFlags.SetTemporalAA(true);

	EngineShowFlags.SetEyeAdaptation(false);
	EngineShowFlags.SetLocalExposure(false);

	// Keep presentation effect from obscuring the terrain
	EngineShowFlags.SetBloom(false);
	EngineShowFlags.SetMotionBlur(false);

	// Render continuously so temporal rendering can update normally.
	// This does not schedule terrain graph evaluation.
	SetRealtime(true);

	// UE 5.8 uses a continuous camera-speed value.
	FEditorViewportCameraSpeedSettings NewCameraSpeedSettings = GetCameraSpeedSettings();

	NewCameraSpeedSettings.SetUISpeedRange(0.01f, 1.0f);
	NewCameraSpeedSettings.SetCurrentSpeed(0.1f);

	SetCameraSpeedSettings(NewCameraSpeedSettings);

	SetupPreviewScene();
	ApplyDefaultView();
}

FUTK3DViewportClient::~FUTK3DViewportClient()
{
	Viewport = nullptr;

	if (TerrainPreviewActor.IsValid())
	{
		TerrainPreviewActor->Destroy();
		TerrainPreviewActor.Reset();
	}
}

FLinearColor FUTK3DViewportClient::GetBackgroundColor() const
{
	return FLinearColor(0.03f, 0.03f, 0.03f, 1.0f);
}


void FUTK3DViewportClient::FramePreview()
{
	FBoxSphereBounds PreviewBounds;
	if (GetPreviewTerrainBounds(PreviewBounds))
	{
		FrameBounds(PreviewBounds);
		return;
	}

	ApplyDefaultView();
}

void FUTK3DViewportClient::FocusOrigin()
{
	ApplyDefaultView();
}

void FUTK3DViewportClient::ToggleGrid()
{
	const bool bNewState = !DrawHelper.bDrawGrid;

	DrawHelper.bDrawGrid = bNewState;
	EngineShowFlags.SetGrid(bNewState);

	Invalidate();
}

bool FUTK3DViewportClient::IsGridEnabled() const
{
	return DrawHelper.bDrawGrid;
}

void FUTK3DViewportClient::ApplyDefaultView()
{
	SetViewLocation(FVector(-115.0f, -115.0f, 75.f));
	SetViewRotation(FRotator(-28.0f, 45.0f, 0.0f));

	SetLookAtLocation(FVector::ZeroVector);

	Invalidate();
}

bool FUTK3DViewportClient::GetPreviewTerrainBounds(FBoxSphereBounds& OutBounds) const
{
	if (!TerrainPreviewActor.IsValid())
		return false;

	const UUTKTerrainPreviewComponent* PreviewComponent = TerrainPreviewActor->GetPreviewComponent();

	if (!PreviewComponent || !PreviewComponent->HasValidPreview())
		return false;

	const FBoxSphereBounds Bounds = PreviewComponent->GetPreviewBounds();

	if (Bounds.SphereRadius <= KINDA_SMALL_NUMBER)
		return false;

	if (!Bounds.Origin.ContainsNaN() && !Bounds.BoxExtent.ContainsNaN())
	{
		OutBounds = Bounds;
		return true;
	}

	return false;
}

void FUTK3DViewportClient::FrameBounds(const FBoxSphereBounds& Bounds)
{
	const FVector SafeExtent(
		FMath::Max(Bounds.BoxExtent.X, 1.0),
		FMath::Max(Bounds.BoxExtent.Y, 1.0),
		FMath::Max(Bounds.BoxExtent.Z, 1.0));

	FBox FocusBox(
		Bounds.Origin - SafeExtent,
		Bounds.Origin + SafeExtent);

	const double Padding = FMath::Max(5.0, Bounds.SphereRadius * 0.10);
	FocusBox = FocusBox.ExpandBy(Padding);

	FocusViewportOnBox(FocusBox, true);
	SetLookAtLocation(Bounds.Origin);

	Invalidate();
}

void FUTK3DViewportClient::SetupPreviewScene()
{
	if (UTKPreviewScene.DirectionalLight)
	{
		UTKPreviewScene.DirectionalLight->Intensity = 3.0f;
		UTKPreviewScene.DirectionalLight->SetRelativeRotation(FRotator(-45.0f, 45.0f, 0.0f));
	}

	if (UTKPreviewScene.SkyLight)
	{
		UTKPreviewScene.SkyLight->Intensity = 0.5f;
		UTKPreviewScene.SkyLight->bRealTimeCapture = false;
	}

	EnsureTerrainPreviewActor();
}

void FUTK3DViewportClient::SetPreviewTerrain(
	const FUTKTerrain& Terrain,
	FName LayerName,
	const FUTKPreviewTerrainMapping& Mapping)
{
	AUTKTerrainPreviewActor* Actor = EnsureTerrainPreviewActor();
	if (!Actor)
		return;

	UUTKTerrainPreviewComponent* Component = Actor->GetPreviewComponent();
	if (!Component)
		return;

	Component->UpdateFromTerrain(Terrain, LayerName, Mapping);

	Invalidate();
}

void FUTK3DViewportClient::SetFlatPreviewTerrain(const FUTKPreviewTerrainMapping& Mapping)
{
	AUTKTerrainPreviewActor* Actor = EnsureTerrainPreviewActor();
	if (!Actor)
		return;

	UUTKTerrainPreviewComponent* Component = Actor->GetPreviewComponent();
	if (!Component)
		return;

	Component->UpdateFlatPreview(Mapping);

	Invalidate();
}

void FUTK3DViewportClient::ClearPreviewTerrain()
{
	if (TerrainPreviewActor.IsValid())
	{
		if (UUTKTerrainPreviewComponent* Component = TerrainPreviewActor->GetPreviewComponent())
			Component->ClearPreview();
	}

	Invalidate();
}

AUTKTerrainPreviewActor* FUTK3DViewportClient::EnsureTerrainPreviewActor()
{
	if (TerrainPreviewActor.IsValid())
		return TerrainPreviewActor.Get();

	UWorld* PreviewWorld = UTKPreviewScene.GetWorld();
	if (!PreviewWorld)
		return nullptr;

	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags = RF_Transient;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SpawnParams.Name = MakeUniqueObjectName(
		PreviewWorld,
		AUTKTerrainPreviewActor::StaticClass(),
		TEXT("UTKTerrainPreviewActor"));

	AUTKTerrainPreviewActor* NewActor = PreviewWorld->SpawnActor<AUTKTerrainPreviewActor>(
		FVector::ZeroVector,
		FRotator::ZeroRotator,
		SpawnParams);

	if (NewActor)
	{
		NewActor->SetActorLocation(FVector::ZeroVector);
		NewActor->SetActorRotation(FRotator::ZeroRotator);
		TerrainPreviewActor = NewActor;
	}

	return NewActor;
}