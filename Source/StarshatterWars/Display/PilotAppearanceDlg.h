#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "PilotAppearanceDlg.generated.h"

class UBorder;
class UWidget;

UCLASS()
class STARSHATTERWARS_API UPilotAppearanceDlg : public UUserWidget
{
    GENERATED_BODY()

public:
    void SetAppearancePanel(UWidget* Panel);
    static TSharedRef<SWidget> WrapPreview(const TSharedRef<SWidget>& Preview,
        TFunction<bool()> CanInteract, TFunction<bool()> CanShapeBody,
        TFunction<void(FVector2D, bool)> OnDrag, TFunction<void(float)> OnZoom);
    FSimpleDelegate OnDone;

protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;
    virtual FReply NativeOnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;

private:
    UFUNCTION()
    void CloseEditor();

    UPROPERTY(Transient)
    TObjectPtr<UBorder> Host;
};
