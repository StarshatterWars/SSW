#pragma once

#include "BaseScreen.h"
#include "ProductionDlg.generated.h"

UCLASS(Blueprintable)
class STARSHATTERWARS_API UProductionDlg : public UBaseScreen
{
    GENERATED_BODY()

public:
    void ShowBlueprints();
    void ShowCargo();
    bool IsShowingCargo() const;
private:
    TWeakPtr<class SWidgetSwitcher> ProductionPages;
    UPROPERTY(Transient) TObjectPtr<class UBlueprintsDlg> BlueprintBrowser;
    UPROPERTY(Transient) TObjectPtr<class UCargoManifestDlg> CargoBrowser;
    UPROPERTY(Transient) TObjectPtr<class UMiningDronesDlg> MiningBrowser;
protected:
    TSharedRef<SWidget> RebuildWidget() override;
};
