#pragma once

#include "Blueprint/UserWidget.h"
#include "OrionAnimationMenu.generated.h"

UCLASS()
class UOrionAnimationMenu : public UUserWidget
{
    GENERATED_BODY()

public:
    void Open(bool bEquipment);
    void Close();
    bool IsEquipmentWheel() const { return bEquipmentWheel; }

protected:
    TSharedRef<SWidget> RebuildWidget() override;
    FReply NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
    void NativeDestruct() override;

private:
    bool bOwnsInputMode = false;
    bool bPreviousShowCursor = false;
    bool bEquipmentWheel = false;
};
