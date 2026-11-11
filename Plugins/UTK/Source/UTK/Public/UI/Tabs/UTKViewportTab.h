#pragma once

#include "UI/Tabs/UTKTabFactory.h"
#include "Styling/SlateBrush.h"
#include "Widgets/Input/SComboBox.h"

class FUTKViewportTab : public FUTKTabFactory
{
public:
	FUTKViewportTab(TSharedPtr<FUTKEditorApp> InEditor);
	virtual ~FUTKViewportTab();

	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override;

private:
	TWeakPtr<FUTKEditorApp> Editor;

	FDelegateHandle PreviewTargetChangedHandle;

	mutable FSlateBrush PreviewBrush;
	mutable bool bRefreshingOutputSelection = false;

	const FSlateBrush* GetPreviewBrush() const;
	void RefreshOutputPinOptions() const;
	FText GetCurrentOutputSelectionText() const;

	mutable TArray<TSharedPtr<FName>> OutputPinOptions;
	mutable TSharedPtr<FName> CurrentOutputSelection;
	mutable TSharedPtr<SComboBox<TSharedPtr<FName>>> OutputComboBox;
};