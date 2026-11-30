#pragma once

#include "Blueprint/UserWidget.h"
#include "OrionLoadoutPanel.generated.h"

class UMissionWeaponDlg;
class UShipBriefingPreview;

UCLASS(Blueprintable)
class STARSHATTERWARS_API UOpsLoadoutDlg : public UUserWidget
{
    GENERATED_BODY()
public:
    void SetEditor(UMissionWeaponDlg* Editor) { Model = Editor; }
protected:
    TSharedRef<SWidget> RebuildWidget() override;
    void ReleaseSlateResources(bool bReleaseChildren) override;
private:
    EActiveTimerReturnType RefreshPreview(double, float);
    UPROPERTY(Transient)
    TObjectPtr<UMissionWeaponDlg> Model;
    UPROPERTY(Transient)
    TObjectPtr<UShipBriefingPreview> Preview;
};
