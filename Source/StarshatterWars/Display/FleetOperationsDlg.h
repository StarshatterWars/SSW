#pragma once

#include "Blueprint/UserWidget.h"
#include "FleetOperationsDlg.generated.h"

class Ship;
class UTaskforceDlg;
enum class RadioMessageAction : uint8;

UCLASS(Blueprintable)
class STARSHATTERWARS_API UFleetOperationsDlg : public UUserWidget
{
    GENERATED_BODY()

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

    TSet<FGuid> WatchedHulls;

    UPROPERTY(Transient)
    TObjectPtr<UTaskforceDlg> TaskforcePanel;

    TArray<FString> OrderHistory;
    FString DestinationSystem;
    FString DestinationRegion;
    FText TransitStatus;
    FText RepairStatus;
    FText EscortStatus;
};
