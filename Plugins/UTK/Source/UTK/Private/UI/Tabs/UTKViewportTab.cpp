#include "UI/Tabs/UTKViewportTab.h"
#include "Graph/Nodes/UTKNode.h"
#include "UI/Toolkit/UTKEditorApp.h"
#include "UI/Viewport/SUTK3DViewport.h"
#include "Templates/UnrealTemplate.h"

FUTKViewportTab::FUTKViewportTab(TSharedPtr<FUTKEditorApp> InEditor)
	: FUTKTabFactory(FName("ViewportTab"), InEditor), Editor(InEditor)
{
	if (InEditor.IsValid())
	{
		PreviewTargetChangedHandle = InEditor->OnPreviewTargetChanged().AddLambda([this](){
			this->RefreshOutputPinOptions();
		});
	}
}

FUTKViewportTab::~FUTKViewportTab()
{
	TSharedPtr<FUTKEditorApp> PinnedEditor = Editor.Pin();

	if (PinnedEditor.IsValid() && PreviewTargetChangedHandle.IsValid())
	{
		PinnedEditor->OnPreviewTargetChanged().Remove(PreviewTargetChangedHandle);
		PreviewTargetChangedHandle.Reset();
	}

	OutputComboBox.Reset();
	CurrentOutputSelection.Reset();
	OutputPinOptions.Reset();
}

const FSlateBrush* FUTKViewportTab::GetPreviewBrush() const
{
	TSharedPtr<FUTKEditorApp> PinnedEditor = Editor.Pin();

	UTexture2D* Texture = PinnedEditor.IsValid() ? PinnedEditor->GetPreviewTexture() : nullptr;

	if (Texture)
	{
		if (PreviewBrush.GetResourceObject() != Texture)
		{
			PreviewBrush = FSlateBrush();
			PreviewBrush.SetResourceObject(Texture);
			PreviewBrush.ImageSize = FVector2D(Texture->GetSizeX(), Texture->GetSizeY());
		}

		return &PreviewBrush;
	}

	return nullptr;
}

FText FUTKViewportTab::GetCurrentOutputSelectionText() const
{
	if (CurrentOutputSelection.IsValid())
		return FText::FromName(*CurrentOutputSelection);

	return FText::FromString(TEXT("<no outputs>"));
}

void FUTKViewportTab::RefreshOutputPinOptions() const
{
	if (bRefreshingOutputSelection)
		return;

	TGuardValue<bool> RefreshGuard(bRefreshingOutputSelection, true);

	// Suppress callbacks during the entire programmatic synchronization.
	if (OutputComboBox.IsValid())
		OutputComboBox->ClearSelection();

	OutputPinOptions.Reset();
	CurrentOutputSelection.Reset();

	TSharedPtr<FUTKEditorApp> PinnedEditor = Editor.Pin();

	if (PinnedEditor.IsValid())
	{
		const FUTKPreviewTarget ResolvedTarget = PinnedEditor->ResolvePreviewTarget();

		if (ResolvedTarget.Node)
		{
			for (const FUTKNodePinDefinition& Pin : ResolvedTarget.Node->GetDefinition().Pins)
			{
				if (Pin.bInput || Pin.DefaultLayerName.IsNone())
					continue;

				TSharedPtr<FName> Item = MakeShared<FName>(Pin.Name);
				OutputPinOptions.Add(Item);

				if (Pin.Name == ResolvedTarget.OutputPinName)
					CurrentOutputSelection = Item;
			}
		}
	}

	if (OutputComboBox.IsValid())
	{
		OutputComboBox->RefreshOptions();

		if (CurrentOutputSelection.IsValid())
			OutputComboBox->SetSelectedItem(CurrentOutputSelection);
		else
			OutputComboBox->ClearSelection();
	}
}

TSharedRef<SWidget> FUTKViewportTab::CreateTabBody(const FWorkflowTabSpawnInfo& Info) const
{
	TSharedPtr<FUTKEditorApp> PinnedEditor = Editor.Pin();
	RefreshOutputPinOptions();

	return SNew(SBorder)
		.Padding(4.0f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 0.4f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("Preview Output")))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(8.0f, 0.0f)
				.VAlign(VAlign_Center)
				[
					SAssignNew(OutputComboBox, SComboBox<TSharedPtr<FName>>)
					.OptionsSource(&OutputPinOptions)
					.InitiallySelectedItem(CurrentOutputSelection)
					.OnGenerateWidget_Lambda([](TSharedPtr<FName> Item){
						const FText Text = Item.IsValid()
							? FText::FromName(*Item)
							: FText::FromString(TEXT("<None>"));
						return SNew(STextBlock).Text(Text);
					})
					.OnSelectionChanged_Lambda([this, WeakEditor = TWeakPtr<FUTKEditorApp>(PinnedEditor)](TSharedPtr<FName> NewItem, ESelectInfo::Type SelectInfo){
						if (bRefreshingOutputSelection || !NewItem.IsValid() || !OutputPinOptions.Contains(NewItem))
							return;

						TSharedPtr<FUTKEditorApp> Ed = WeakEditor.Pin();

						if (!Ed.IsValid())
							return;

						const FUTKPreviewTarget ResolvedTarget = Ed->ResolvePreviewTarget();

						if (!ResolvedTarget.IsValid())
							return;

						// Notification can rebuild the option objects synchronously.
						const FName RequestedOutput = *NewItem;

						if (RequestedOutput == ResolvedTarget.OutputPinName)
							return;

						Ed->SetPreviewOutputPinOverrideForNode(ResolvedTarget.Node, RequestedOutput);

						Ed->EvaluateCurrentSelectionForPreview();
					})
					.Content()
					[
						SNew(STextBlock)
						.Text(this, &FUTKViewportTab::GetCurrentOutputSelectionText)
					]
				]
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SBorder)
				[
					SNew(SUTK3DViewport)
					.EditorApp(Editor)
				]
			]
		];
}