#pragma once

#include "NavigationDlg.h"
#include "AgentsDlg.h"
#include "Widgets/Views/SHeaderRow.h"
#include "OpsTerminalDialogs.generated.h"

class SVerticalBox;
class SScrollBox;

UCLASS(Blueprintable)
class STARSHATTERWARS_API UOpsSystemMapDlg : public UNavigationDlg
{
    GENERATED_BODY()
public:
    UOpsSystemMapDlg() { SetTerminalView(false); }
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API UOpsSectorMapDlg : public UNavigationDlg
{
    GENERATED_BODY()
public:
    UOpsSectorMapDlg() { SetTerminalView(true); }
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API UOpsSortieDlg : public UUserWidget
{
    GENERATED_BODY()
protected:
    TSharedRef<SWidget> RebuildWidget() override;
    void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual bool IsSectorOrderOfBattle() const { return false; }
private:
    EActiveTimerReturnType RefreshRows(double CurrentTime, float DeltaTime);
    TSharedPtr<SVerticalBox> Rows;
    TSharedPtr<SScrollBox> RosterScroll;
    FString SelectedSquadron;
    FString LastSnapshot;
    int32 SortColumn = 5;
    EColumnSortMode::Type SortMode = EColumnSortMode::Descending;
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API UOpsRegionOOBDlg : public UOpsSortieDlg
{
    GENERATED_BODY()
protected:
    bool IsSectorOrderOfBattle() const override { return true; }
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API UOpsMissionDlg : public UAgentsDlg
{
    GENERATED_BODY()
public:
    UOpsMissionDlg() { SetOrionOnly(); }
};
