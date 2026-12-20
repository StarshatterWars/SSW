#include "OrionSortieBoard.h"
#include "MissionUIStyle.h"
#include "NpcPilotCharacter.h"

#include "Engine/GameInstance.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "ShipDesign.h"
#include "OrionShipActor.h"
#include "StarSystem.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "Ship.h"
#include "Sim.h"
#include "SimElement.h"
#include "AwardInfoRegistry.h"
#include "SimEvent.h"
#include "SimRegion.h"
#include "StarshatterPlayerSubsystem.h"

namespace
{
    struct FOrionPilotRoster
    {
        TArray<FSortieRow> Pilots;
        TMap<FString, int32> Assignments;
        TMap<FName, TSoftClassPtr<ANpcPilotCharacter>> Characters;
    };

    const TCHAR* PilotStatusLabel(EOrionPilotStatus Status)
    {
        switch (Status)
        {
        case EOrionPilotStatus::Missing: return TEXT("MISSING");
        case EOrionPilotStatus::Ejected: return TEXT("EJECTED");
        case EOrionPilotStatus::Recovered: return TEXT("RECOVERED");
        case EOrionPilotStatus::KIA: return TEXT("KIA");
        default: return TEXT("ACTIVE");
        }
    }

    void AddCombatLog(const char* Assignment, int32& Kills, int32& Sorties)
    {
        if (ShipStats* Stats = ShipStats::Find(Assignment))
            for (int32 Index = 0; Index < Stats->GetEvents().size(); ++Index)
            {
                const SimEvent* Event = Stats->GetEvents().at(Index);
                if (!Event) continue;
                if (Event->GetEvent() == ESimEvent::LAUNCH) ++Sorties;
                if (Event->GetEvent() == ESimEvent::GUNS_KILL || Event->GetEvent() == ESimEvent::MISSILE_KILL) ++Kills;
            }
    }

    const FOrionPilotRoster& AuthoredOrionRoster()
    {
        static const FOrionPilotRoster Roster = []
        {
            FOrionPilotRoster Data;
            FString Json;
            TSharedPtr<FJsonObject> Root;
            const TArray<TSharedPtr<FJsonValue>>* Pilots = nullptr;
            if (!FFileHelper::LoadFileToString(Json,
                    *(FPaths::ProjectContentDir() / TEXT("GameData/Ships/orion_pilot_roster.json"))) ||
                !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) ||
                !Root || !Root->TryGetArrayField(TEXT("pilots"), Pilots))
                return Data;

            for (const auto& Entry : *Pilots)
            {
                const auto* Pilot = Entry->AsObject().Get();
                FSortieRow Row;
                FString Assignment;
                if (!Pilot || !Pilot->TryGetStringField(TEXT("name"), Row.Pilot) ||
                    !Pilot->TryGetStringField(TEXT("callsign"), Row.Callsign) ||
                    !Pilot->TryGetStringField(TEXT("rank"), Row.Rank) ||
                    !Pilot->TryGetStringField(TEXT("fighter"), Row.Fighter) ||
                    !Pilot->TryGetStringField(TEXT("squadron"), Row.Squadron) ||
                    Row.Pilot.IsEmpty() || Row.Callsign.IsEmpty())
                    continue;
                FString CharacterPath;
                if (Pilot->TryGetStringField(TEXT("character_class"), CharacterPath) && !CharacterPath.IsEmpty())
                    Data.Characters.Add(FName(*Row.Callsign), TSoftClassPtr<ANpcPilotCharacter>(FSoftObjectPath(CharacterPath)));
                const int32 Index = Data.Pilots.Add(MoveTemp(Row));
                if (Pilot->TryGetStringField(TEXT("assignment"), Assignment) && !Assignment.IsEmpty())
                    Data.Assignments.Add(Assignment, Index);
            }
            return Data;
        }();
        return Roster;
    }
}

TSoftClassPtr<ANpcPilotCharacter> ResolveOrionNpcPilotCharacter(FName Callsign)
{
    return AuthoredOrionRoster().Characters.FindRef(Callsign);
}

FName ResolveOrionNpcPilotCallsignForPresenter(const FString& Presenter)
{
    if (Presenter.IsEmpty())
        return NAME_None;

    const FString ClassName = FString::Printf(TEXT("BP_MH_OrionPilot_%s_C"), *Presenter);
    for (const auto& Entry : AuthoredOrionRoster().Characters)
        if (Entry.Value.ToSoftObjectPath().GetAssetName() == ClassName)
            return Entry.Key;
    return NAME_None;
}

static const FSortieRow* FindOrionNpcPilot(FName Callsign)
{
    return AuthoredOrionRoster().Pilots.FindByPredicate([Callsign](const FSortieRow& Entry)
    {
        return FName(*Entry.Callsign) == Callsign;
    });
}

FName ResolveOrionNpcSquadron(FName Callsign)
{
    const auto* Row = FindOrionNpcPilot(Callsign);
    return Row ? FName(*Row->Squadron) : NAME_None;
}

FText ResolveOrionNpcPilotName(FName Callsign)
{
    const auto* Row = FindOrionNpcPilot(Callsign);
    return Row ? FText::FromString(Row->Pilot) : FText::GetEmpty();
}

FName ResolveOrionNpcPilotCallsign(const Ship& Fighter, UGameInstance* Instance)
{
    const FOrionPilotRoster& Roster = AuthoredOrionRoster();
    const int32* Index = Roster.Assignments.Find(UTF8_TO_TCHAR(Fighter.GetName()));
    if (!Index)
        return NAME_None;
    const FName Callsign(*Roster.Pilots[*Index].Callsign);
    const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    const auto* Record = Players && Players->HasLoaded()
        ? Players->GetPlayerInfo().OrionPilotRecords.Find(Callsign) : nullptr;
    return !Record || Record->Status == EOrionPilotStatus::Active ||
        Record->Status == EOrionPilotStatus::Recovered ? Callsign : NAME_None;
}

TArray<FString> ReadOrionRosterSquadrons()
{
    TArray<FString> Squadrons;
    for (const FSortieRow& Pilot : AuthoredOrionRoster().Pilots)
        if (!Pilot.Squadron.IsEmpty())
            Squadrons.AddUnique(Pilot.Squadron);
    Squadrons.Sort();
    return Squadrons;
}

TArray<FSortieRow> ReadOrionSortieBoard(const Ship& Carrier, UGameInstance* Instance)
{
    const FOrionPilotRoster& Roster = AuthoredOrionRoster();
    TArray<FSortieRow> Rows = Roster.Pilots;
    Sim* Simulation = Sim::GetSim();
    if (!Simulation)
        return Rows;

    const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    const Ship* Player = Simulation->GetPlayerShip();
    ListIter<SimRegion> Regions = Simulation->GetRegions();
    while (++Regions)
    {
        ListIter<Ship> Ships = Regions.value()->GetShips();
        while (++Ships)
        {
            Ship* Fighter = Ships.value();
            if (!Fighter || Fighter->GetIFF() != Carrier.GetIFF())
                continue;
            const SimElement* Element = Fighter->GetElement();
            if (Fighter->GetCarrier() != &Carrier && (!Element || Element->GetCarrier() != &Carrier))
                continue;
            const CLASSIFICATION Class = Fighter->GetClassification();
            if (Class != CLASSIFICATION::FIGHTER && Class != CLASSIFICATION::LCA)
                continue;

            const FString Assignment = UTF8_TO_TCHAR(Fighter->GetName());
            const bool bPlayer = Fighter == Player;
            const int32* KnownPilot = Roster.Assignments.Find(Assignment);
            if (KnownPilot && Players && Players->HasLoaded())
            {
                const auto* Record = Players->GetPlayerInfo().OrionPilotRecords.Find(FName(*Rows[*KnownPilot].Callsign));
                if (Record && Record->Status != EOrionPilotStatus::Active && Record->Status != EOrionPilotStatus::Recovered)
                    KnownPilot = nullptr;
            }
            FSortieRow& Row = !bPlayer && KnownPilot ? Rows[*KnownPilot] : Rows.AddDefaulted_GetRef();
            Row.bPlayer = bPlayer;
            if (Row.Callsign.IsEmpty())
                Row.Callsign = Assignment;
            Row.Fighter = UTF8_TO_TCHAR(Fighter->Design() ? Fighter->Design()->DisplayName() : Fighter->GetShipClassName());
            if (Element && Row.Squadron.IsEmpty())
                Row.Squadron = UTF8_TO_TCHAR(Element->GetName().data());
            AddCombatLog(Fighter->GetName(), Row.Kills, Row.Sorties);
            if (Row.bPlayer && Players && Players->HasLoaded())
            {
                const auto& Pilot = Players->GetPlayerInfo();
                Row.Pilot = Pilot.Name;
                Row.Kills += Pilot.PlayerKills;
                if (const auto* History = Pilot.OrionPilotRecords.Find(TEXT("$PLAYER")))
                    Row.Sorties += History->Sorties;
                if (!Pilot.Callsign.IsEmpty())
                    Row.Callsign = Pilot.Callsign;
                const bool bEnsign = Pilot.bStartedAsEnsign || Pilot.bTrainingGraduate || Pilot.HasCompletedMission(1, 103);
                const int32 Rank = bEnsign ? FMath::Max(Pilot.Rank, UAwardInfoRegistry::RankFromName(TEXT("Ensign"))) : Pilot.Rank;
                Row.Rank = UAwardInfoRegistry::RankName(Rank, static_cast<EEMPIRE_NAME>(Pilot.Empire));
            }
        }
    }

    for (FSortieRow& Row : Rows)
    {
        const auto* Record = !Row.bPlayer && !Row.Pilot.IsEmpty() && Players && Players->HasLoaded()
            ? Players->GetPlayerInfo().OrionPilotRecords.Find(FName(*Row.Callsign)) : nullptr;
        Row.Status = PilotStatusLabel(Record ? Record->Status : EOrionPilotStatus::Active);
        if (Record)
        {
            Row.Kills += Record->Kills;
            Row.Sorties += Record->Sorties;
        }
    }

    Rows.Sort([](const FSortieRow& A, const FSortieRow& B)
    {
        if (A.Kills != B.Kills) return A.Kills > B.Kills;
        if (A.Sorties != B.Sorties) return A.Sorties > B.Sorties;
        return A.Pilot < B.Pilot;
    });

    return Rows;
}

void FillOrionRosterTable(SVerticalBox& Table, TConstArrayView<FSortieRow> Rows, bool bPopup)
{
    Table.ClearChildren();
    auto AddRow = [&Table, bPopup](TConstArrayView<FText> Cells, bool bHeader)
    {
        static constexpr float Widths[] = {2.8f, 1.15f, 1.65f, 1.25f, 1.1f, .65f, .8f};
        auto Line = SNew(SHorizontalBox);
        const auto Font = bPopup ? MissionUIStyle::GetRowFont(12) : FCoreStyle::GetDefaultFontStyle(bHeader ? TEXT("Bold") : TEXT("Regular"), 26);
        const FLinearColor Color = bHeader ? FLinearColor(.5f, .8f, .94f) : FLinearColor(.88f, .94f, 1.f);
        for (int32 Index = 0; Index < Cells.Num(); ++Index)
            Line->AddSlot().FillWidth(Widths[Index]).Padding(5.f, 0.f)
            [
                SNew(STextBlock).Text(Cells[Index]).Font(Font).ColorAndOpacity(Color)
                    .Clipping(EWidgetClipping::ClipToBounds)
            ];
        Table.AddSlot().AutoHeight().Padding(10.f, 4.f)[Line];
    };
    const FText Header[] = {INVTEXT("PILOT / RANK"), INVTEXT("CALLSIGN"), INVTEXT("FIGHTER"),
        INVTEXT("UNIT"), INVTEXT("STATUS"), INVTEXT("KILLS"), INVTEXT("SORTIES")};
    if (!bPopup) AddRow(Header, true);
    for (const FSortieRow& Row : Rows)
    {
        const FText Cells[] = {
            Row.Pilot.IsEmpty() ? (Row.bPlayer ? INVTEXT("Player") : INVTEXT("AI Pilot"))
                : FText::FromString(Row.Rank.IsEmpty() ? Row.Pilot : Row.Rank + TEXT(" ") + Row.Pilot),
            FText::FromString(Row.Callsign), FText::FromString(Row.Fighter), FText::FromString(Row.Squadron),
            FText::FromString(Row.Status), FText::AsNumber(Row.Kills), FText::AsNumber(Row.Sorties)
        };
        AddRow(Cells, false);
    }
    if (Rows.IsEmpty())
        Table.AddSlot().AutoHeight().Padding(15.f, 8.f)
            [SNew(STextBlock).Text(INVTEXT("No pilots assigned."))];
}

bool RecordOrionPilotOutcome(UGameInstance& Instance, FName Callsign, const FOrionPilotRecord& Outcome)
{
    auto* Players = Instance.GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!Players || !Players->HasLoaded() || Callsign.IsNone())
        return false;

    auto& Records = Players->GetMutablePlayerInfo().OrionPilotRecords;
    const FOrionPilotRecord* Existing = Records.Find(Callsign);
    if (Existing && Existing->Status == EOrionPilotStatus::KIA)
        return Outcome.Status == EOrionPilotStatus::KIA;

    const TOptional<FOrionPilotRecord> Previous = Existing ? TOptional<FOrionPilotRecord>(*Existing) : TOptional<FOrionPilotRecord>();
    FOrionPilotRecord Updated = Outcome;
    if (Existing)
    {
        Updated.Kills = FMath::Max(Updated.Kills, Existing->Kills);
        Updated.Sorties = FMath::Max(Updated.Sorties, Existing->Sorties);
    }
    Records.Add(Callsign, MoveTemp(Updated));
    if (Players->SaveActivePlayerProgress())
        return true;
    if (Previous)
        Records.Add(Callsign, Previous.GetValue());
    else
        Records.Remove(Callsign);
    return false;
}

void SaveOrionSortieHistory(Ship& Carrier, UGameInstance& Instance)
{
    auto* Players = Instance.GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!Players || !Players->HasLoaded() || !Cast<AOrionShipActor>(Carrier.GetNativePresentation()))
        return;

    auto& Records = Players->GetMutablePlayerInfo().OrionPilotRecords;
    const auto Previous = Records;
    bool bChanged = false;
    for (const FSortieRow& Row : ReadOrionSortieBoard(Carrier, &Instance))
    {
        if ((!Row.bPlayer && Row.Pilot.IsEmpty()) || (Row.Kills == 0 && Row.Sorties == 0))
            continue;
        auto& Record = Records.FindOrAdd(Row.bPlayer ? FName(TEXT("$PLAYER")) : FName(*Row.Callsign));
        const int32 Kills = Row.bPlayer ? Record.Kills : Row.Kills;
        if (Record.Kills == Kills && Record.Sorties == Row.Sorties)
            continue;
        Record.Kills = Kills;
        Record.Sorties = Row.Sorties;
        bChanged = true;
    }
    if (bChanged && !Players->SaveActivePlayerProgress())
        Records = Previous;
}

void RecordOrionFighterLoss(Ship& Fighter, UGameInstance& Instance)
{
    if (Sim* Simulation = Sim::GetSim(); Simulation && Simulation->GetPlayerShip() == &Fighter)
        return;
    const SimElement* Element = Fighter.GetElement();
    const Ship* Carrier = Fighter.GetCarrier();
    if (!Carrier && Element)
        Carrier = Element->GetCarrier();
    if (!Carrier || !Cast<AOrionShipActor>(Carrier->GetNativePresentation()))
        return;

    const auto& Roster = AuthoredOrionRoster();
    const int32* Index = Roster.Assignments.Find(UTF8_TO_TCHAR(Fighter.GetName()));
    const auto* Players = Instance.GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!Index || !Players || !Players->HasLoaded())
        return;

    const FName Callsign(*Roster.Pilots[*Index].Callsign);
    const auto* Previous = Players->GetPlayerInfo().OrionPilotRecords.Find(Callsign);
    if (Previous && Previous->Status != EOrionPilotStatus::Active && Previous->Status != EOrionPilotStatus::Recovered)
        return;

    FOrionPilotRecord Loss = Previous ? *Previous : FOrionPilotRecord();
    AddCombatLog(Fighter.GetName(), Loss.Kills, Loss.Sorties);
    // Orion AI pilots automatically eject on ordinary fighter losses.
    Loss.Status = EOrionPilotStatus::Ejected;
    if (SimRegion* Region = Fighter.GetRegion())
    {
        Loss.Region = UTF8_TO_TCHAR(Region->GetName());
        if (const StarSystem* System = Region->GetSystem())
            Loss.System = UTF8_TO_TCHAR(System->GetName());
    }
    Loss.LastKnownLocation = Fighter.GetLocation();
    RecordOrionPilotOutcome(Instance, Callsign, Loss);
}

TArray<FString> ReadOrionSectorOOB(Ship& Observer)
{
    TArray<FString> Rows;
    SimRegion* Sector = Observer.GetRegion();
    if (!Sector)
        return Rows;

    ListIter<Ship> Ships = Sector->GetShips();
    while (++Ships)
    {
        const Ship* Vessel = Ships.value();
        if (Vessel && !Vessel->IsDead() && Vessel->GetIFF() == Observer.GetIFF() &&
            !Vessel->IsStatic())
            Rows.Add(FString::Printf(TEXT("%s  /  %s"), UTF8_TO_TCHAR(Vessel->GetName()),
                UTF8_TO_TCHAR(Vessel->GetShipClassName())));
    }
    Rows.Sort();
    return Rows;
}
