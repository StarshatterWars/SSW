#include "OpsTerminalDialogs.h"

#include "OrionSortieBoard.h"
#include "MissionUIStyle.h"
#include "Widgets/Input/SButton.h"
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
        auto Filters = SNew(SHorizontalBox);
        TArray<FString> Squadrons = ReadOrionRosterSquadrons();
        Squadrons.Insert(FString(), 0);
        for (const FString& Squadron : Squadrons)
            Filters->AddSlot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
            [
                SNew(SButton)
                .ButtonColorAndOpacity_Lambda([this, Squadron]()
                {
                    return SelectedSquadron == Squadron ? MissionUIStyle::RowSelectedBG : MissionUIStyle::RowBG;
                })
                .OnClicked_Lambda([this, Squadron]()
                {
                    SelectedSquadron = Squadron;
                    LastSnapshot.Reset();
                    RefreshRows(0, 0);
                    if (RosterScroll)
                        RosterScroll->ScrollToStart();
                    return FReply::Handled();
                })
                [
                    SNew(STextBlock)
                    .Text(Squadron.IsEmpty() ? INVTEXT("All") : FText::FromString(Squadron))
                    .Font(MissionUIStyle::GetRowFont(12))
                ]
            ];
        Panel->AddSlot().AutoHeight().Padding(10.f, 6.f)[Filters];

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
        [SAssignNew(RosterScroll, SScrollBox) + SScrollBox::Slot()[SAssignNew(Rows, SVerticalBox)]];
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
    if (!SelectedSquadron.IsEmpty())
        Live.RemoveAll([this](const FSortieRow& Row)
        {
            return !Row.Squadron.Equals(SelectedSquadron, ESearchCase::IgnoreCase);
        });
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
    RosterScroll.Reset();
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionSortieSquadronButtonsTest, "Starshatter.Presentation.Orion.SortieSquadronButtons",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionSortieSquadronButtonsTest::RunTest(const FString& Parameters)
{
    const auto Options = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr, true,
        ERHIFeatureLevel::Num, &Options);
    if (!TestNotNull(TEXT("Sortie popup fixture world"), World))
        return false;

    const auto Inspect = [](UUserWidget& Popup)
    {
        Popup.Initialize();
        TSet<FString> Labels;
        TArray<TSharedRef<SWidget>> Pending{Popup.TakeWidget()};
        while (!Pending.IsEmpty())
        {
            const TSharedRef<SWidget> Widget = Pending.Pop();
            if (Widget->GetType() == TEXT("STextBlock"))
                Labels.Add(StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString());
            FChildren* Children = Widget->GetChildren();
            for (int32 Index = 0; Index < Children->Num(); ++Index)
                Pending.Add(Children->GetChildAt(Index));
        }
        Popup.ReleaseSlateResources(true);
        return Labels;
    };

    TStrongObjectPtr<UOpsSortieDlg> Sorties(NewObject<UOpsSortieDlg>(World));
    const auto SortieLabels = Inspect(*Sorties);
    TestTrue(TEXT("Sortie popup shows the All filter"), SortieLabels.Contains(TEXT("All")));
    const TArray<FString> Squadrons = ReadOrionRosterSquadrons();
    TestEqual(TEXT("Orion roster has four squadrons"), Squadrons.Num(), 4);
    for (const FString& Squadron : Squadrons)
        TestTrue(FString::Printf(TEXT("Sortie popup shows %s"), *Squadron), SortieLabels.Contains(Squadron));

    TStrongObjectPtr<UOpsRegionOOBDlg> OOB(NewObject<UOpsRegionOOBDlg>(World));
    TestFalse(TEXT("OOB popup has no squadron filters"), Inspect(*OOB).Contains(TEXT("All")));
    World->DestroyWorld(false);
    return true;
}
#endif
