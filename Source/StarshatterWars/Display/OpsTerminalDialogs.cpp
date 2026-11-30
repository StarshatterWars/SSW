#include "OpsTerminalDialogs.h"

#include "OrionSortieBoard.h"
#include "MissionUIStyle.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Ship.h"
#include "Sim.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> UOpsSortieDlg::RebuildWidget()
{
    auto Panel = SNew(SVerticalBox);
    if (IsSectorOrderOfBattle())
        Panel->AddSlot().AutoHeight().Padding(10)
            [SNew(STextBlock).Text(INVTEXT("ALLIED SHIPS IN THIS SECTOR"))];
    else
    {
        const FText Titles[] = {INVTEXT("PILOT / RANK"), INVTEXT("CALLSIGN"), INVTEXT("FIGHTER"),
            INVTEXT("UNIT"), INVTEXT("STATUS"), INVTEXT("KILLS"), INVTEXT("SORTIES")};
        const float Widths[] = {2.8f, 1.15f, 1.65f, 1.25f, 1.1f, .65f, .8f};
        auto Header = SNew(SHeaderRow);
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(Titles); ++Index)
            Header->AddColumn(SHeaderRow::Column(FName(*FString::FromInt(Index))).FillWidth(Widths[Index])
                .DefaultLabel(Titles[Index])
                .SortMode_Lambda([this, Index]() { return Index == SortColumn ? SortMode : EColumnSortMode::None; })
                .OnSort_Lambda([this, Index](EColumnSortPriority::Type, const FName&, EColumnSortMode::Type Mode)
                {
                    SortColumn = Index;
                    SortMode = Mode;
                    LastSnapshot.Reset();
                    RefreshRows(0, 0);
                })
                [SNew(STextBlock).Text(Titles[Index]).Font(MissionUIStyle::GetRowFont(12))]);
        Panel->AddSlot().AutoHeight()[Header];
    }
    Panel->AddSlot().FillHeight(1)
        [SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(Rows, SVerticalBox)]];
    LastSnapshot.Reset();
    RefreshRows(0, 0);
    Panel->RegisterActiveTimer(1.f, FWidgetActiveTimerDelegate::CreateUObject(this, &UOpsSortieDlg::RefreshRows));
    return Panel;
}

EActiveTimerReturnType UOpsSortieDlg::RefreshRows(double, float)
{
    if (!Rows)
        return EActiveTimerReturnType::Stop;

    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (IsSectorOrderOfBattle())
    {
        const TArray<FString> Ships = Player ? ReadOrionSectorOOB(*Player) : TArray<FString>();
        FString Snapshot = FString::Join(Ships, TEXT("\n"));
        if (Ships.IsEmpty()) Snapshot = TEXT("No allied ships in this sector.");
        if (Snapshot != LastSnapshot)
        {
            LastSnapshot = MoveTemp(Snapshot);
            Rows->ClearChildren();
            Rows->AddSlot().AutoHeight().Padding(10)
            [SNew(STextBlock).Text(FText::FromString(LastSnapshot))];
        }
        return EActiveTimerReturnType::Continue;
    }

    TArray<FSortieRow> Live = Player && Player->GetCarrier()
        ? ReadOrionSortieBoard(*Player->GetCarrier(), GetGameInstance()) : TArray<FSortieRow>();
    FString Snapshot;
    for (const auto& Row : Live)
        Snapshot += FString::Printf(TEXT("%s|%s|%s|%s|%s|%s|%d|%d\n"), *Row.Pilot, *Row.Callsign, *Row.Rank, *Row.Fighter, *Row.Squadron, *Row.Status, Row.Kills, Row.Sorties);
    if (Live.IsEmpty())
        Snapshot = TEXT("No pilots assigned");
    if (Snapshot == LastSnapshot)
        return EActiveTimerReturnType::Continue;
    LastSnapshot = MoveTemp(Snapshot);

    Live.StableSort([this](const FSortieRow& A, const FSortieRow& B)
    {
        const FSortieRow& L = SortMode == EColumnSortMode::Descending ? B : A;
        const FSortieRow& R = SortMode == EColumnSortMode::Descending ? A : B;
        switch (SortColumn)
        {
        case 0: return L.Pilot.Compare(R.Pilot, ESearchCase::IgnoreCase) < 0;
        case 1: return L.Callsign.Compare(R.Callsign, ESearchCase::IgnoreCase) < 0;
        case 2: return L.Fighter.Compare(R.Fighter, ESearchCase::IgnoreCase) < 0;
        case 3: return L.Squadron.Compare(R.Squadron, ESearchCase::IgnoreCase) < 0;
        case 4: return L.Status.Compare(R.Status, ESearchCase::IgnoreCase) < 0;
        case 6: return L.Sorties < R.Sorties;
        default: return L.Kills < R.Kills;
        }
    });
    FillOrionRosterTable(*Rows, Live, true);
    return EActiveTimerReturnType::Continue;
}

void UOpsSortieDlg::ReleaseSlateResources(bool bReleaseChildren)
{
    Super::ReleaseSlateResources(bReleaseChildren);
    Rows.Reset();
}
