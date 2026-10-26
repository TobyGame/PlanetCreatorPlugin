#pragma once

#include "CoreMinimal.h"
#include "Graph/Nodes/UTKNodeSettings.h"
#include "UTKModifierNodeSettings.generated.h"


UCLASS()
class UTK_API UUTKModifierNodeSettings : public UUTKNodeSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Modifiers", meta=(ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float Influence = 1.0f;

	UPROPERTY(EditAnywhere, Category="Modifiers", meta=(DisplayName = "Invert Mask", ToolTip = "Invert  a connected process mask. Ignored when Mask is disconetted"))
	bool bInvertMask = false;
};