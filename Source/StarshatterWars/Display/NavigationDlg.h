#pragma once
#include "CoreMinimal.h"
#include "InMissionPanelBase.h"
#include "NavigationDestination.h"
#include "NavigationDlg.generated.h"

class UMissionNavDlg;

// Blueprint shell uses PanelTitle (TextBlock) and RuntimeHost (SizeBox),
// exactly like EngineeringDlg and WeaponsDlg.
UCLASS(Blueprintable)
class STARSHATTERWARS_API UNavigationDlg : public UInMissionPanelBase
{
    GENERATED_BODY()
public:
    void SetTerminalView(bool bRegion) { TerminalRegionView = bRegion; }
    void RefreshTerminalMap();
    void SetMapPresentationActive(bool bActive);
    TSharedRef<SWidget> MakeWallDisplay();
    FText BrowseChart(const FNavigationDestination& Destination,bool bSetRoute);

private:
    bool bMapPresentationActive = true;
    TOptional<bool> TerminalRegionView;
    FText ChartStatus;
protected:
    // Retained for old Blueprint serialization; live content is always enabled.
    UPROPERTY(EditDefaultsOnly, Category="Navigation")
    bool bFrameOnly = false;

    UPROPERTY(EditDefaultsOnly, Category="Navigation")
    TSubclassOf<UMissionNavDlg> NavigationMapClass;
    UPROPERTY(Transient) TObjectPtr<UMissionNavDlg> NavigationMap;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> SystemTitleText;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> SectorTitleText;
    virtual void NativeConstruct() override;
    void UpdateLocationTitles();
    virtual TSharedRef<SWidget> CreatePanelContent() override;
    virtual bool UsesFlightPanelStyle() const override { return true; }
    virtual bool UsesCheckmarkFooter() const override { return false; }
    virtual FText GetPanelCaption() const override;
    virtual void NativeDestruct() override;
    virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
};
