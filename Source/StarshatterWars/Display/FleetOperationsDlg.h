#pragma once

#include "Blueprint/UserWidget.h"
#include "RadioTraffic.h"
#include "FleetOperationsDlg.generated.h"

template <typename OptionType> class SComboBox;
class Ship;
class UTaskforceDlg;
enum class RadioMessageAction : uint8;
UCLASS(Blueprintable)
class STARSHATTERWARS_API UFleetOperationsDlg : public UUserWidget
{
    GENERATED_BODY()

public:
    TFunction<void(const FFleetRadioReport&)> OpenReportOnMap;
    TFunction<void(const FFleetRadioReport&)> OpenRecovery;
    TFunction<void(FGuid)> OpenRepairFreight;
    TFunction<void(const FString&, const FString&)> OpenRepairManual;
    void ShowCurrentShipRepair();

protected:
    TSharedRef<SWidget> RebuildWidget() override;

private:
    bool CanIssueOrders() const;
    bool CanAcceptRepairEscort() const;
    FReply AcceptRepairEscort();
    FReply IssueOrder(RadioMessageAction Action, bool bEscortConvoy, bool bCapitalOnly = false);
    FReply PrioritizeRepair(FGuid HullId);
    FReply DeployGroup();
    FText DescribeTransit() const;
    FText DescribeReadiness() const;
    FText DescribeOrderHistory() const;
    FText DescribeWatchlist() const;
    FReply ToggleWatchedShip();
    TArray<FGuid> ReadWatchedHulls() const;
    FString WatchlistConfigKey() const;
    Ship* ResolvePowerShip() const;
    FReply SetFleetPower(FVector Shares);
    TSharedRef<SWidget> BuildFleetPowerView();

    TSharedRef<SWidget> BuildReportsView();
    TSharedRef<SWidget> BuildDamageControlView();
    void RefreshReports();
    FText DescribeDamageControl() const;
    Ship* ResolveDamageShip() const;
    FText DescribeShipParts() const;
    bool bShowShipRepair = false;
    FReply AdjustDamagePriority(int32 Direction);
    TArray<TSharedPtr<FFleetRadioReport>> ReportOptions;
    TWeakPtr<SComboBox<TSharedPtr<FFleetRadioReport>>> ReportCombo;
    TSharedPtr<FFleetRadioReport> SelectedReport;
    TOptional<FFleetRadioReport> DamageReport;
    TWeakPtr<class SWidgetSwitcher> FleetViews;
    TMap<int32, FString> LatestShipOrders;
    FGuid FindRepairFreight() const;
    FString DamageShipName;
    FString DamageSystemName;
    FText DamageFeedback;

    FString ReportTaskForce;
    bool bRecoveryReportsOnly = false;
    bool bExcludeRecoveryReports = false;

    UPROPERTY(Transient)
    TObjectPtr<UTaskforceDlg> TaskforcePanel;

    struct FIssuedOrder
    {
        FGuid Hull;
        int32 Identity;
        uint32 Revision;
        RadioMessageAction Action;
        FString Label;
        FString Outcome;
    };
    mutable TArray<FIssuedOrder> Issued;
    double FormationInterval = 1.;
    TArray<FString> OrderHistory;
    FString DestinationSystem;
    FString DestinationRegion;
    FText TransitStatus;
    FText RepairStatus;
    FText EscortStatus;
};
