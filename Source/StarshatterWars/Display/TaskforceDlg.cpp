#include "TaskforceDlg.h"

#include "Campaign.h"
#include "Combatant.h"
#include "CombatGroup.h"
#include "CombatUnit.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "MissionUIStyle.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Ship.h"
#include "Sim.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogTaskforceDlg, Log, All);

namespace
{
struct FTaskforceRow
{
    FString Fleet;
    FString TaskForce;
    FString Formation;
    FString Unit;
    FString Region;
    FString Readiness;
};

// Keys are FleetId/FormationType/FormationId from the Alliance OOB.
const TSharedPtr<FJsonObject>& GetAllianceTaskForces()
{
    static const TSharedPtr<FJsonObject> Assignments = []()
    {
        const FString Path = FPaths::ProjectContentDir() / TEXT("GameData/Campaigns/AllianceTaskForces.json");
        FString Json;
        TSharedPtr<FJsonObject> Table;
        if (!FFileHelper::LoadFileToString(Json, *Path)
            || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Table) || !Table)
        {
            UE_LOG(LogTaskforceDlg, Warning, TEXT("Could not load fleet task-force assignments from %s"), *Path);
        }
        return Table;
    }();
    return Assignments;
}

FString DirectTaskForce(CombatGroup& Group)
{
    const FString GroupName = UTF8_TO_TCHAR(Group.GetName().data());
    if (GroupName.StartsWith(TEXT("Task Force ")))
        return GroupName;
    FString TaskForce;
    const CombatGroup* Parent = Group.GetParent();
    if (TaskForce.IsEmpty() && Group.GetIFF() == 1 && Parent && Parent->GetType() == ECOMBATGROUP_TYPE::FLEET)
    {
        const auto& Table = GetAllianceTaskForces();
        const FString Key = FString::Printf(TEXT("%d/%s/%d"), Parent->GetID(),
            *StaticEnum<ECOMBATGROUP_TYPE>()->GetNameStringByValue(static_cast<int64>(Group.GetType())),
            Group.GetID());
        const TSharedPtr<FJsonObject>* Entry = nullptr;
        FString ExpectedName;
        if (Table && Table->TryGetObjectField(Key, Entry) && Entry && Entry->IsValid()
            && (*Entry)->TryGetStringField(TEXT("Formation"), ExpectedName)
            && GroupName.Equals(ExpectedName, ESearchCase::IgnoreCase))
        {
            (*Entry)->TryGetStringField(TEXT("TaskForce"), TaskForce);
        }
    }

    return TaskForce;
}

void CollectFleetRows(CombatGroup& Group, int32 FriendlyIFF,
    const FString& ParentFleet, const FString& ParentTaskForce, TArray<FTaskforceRow>& Rows)
{
    if (Group.GetIFF() != FriendlyIFF)
        return;

    const FString GroupName = UTF8_TO_TCHAR(Group.GetName().data());
    const FString Fleet = Group.GetType() == ECOMBATGROUP_TYPE::FLEET
        ? FString(UTF8_TO_TCHAR(Group.GetDescription())) : ParentFleet;
    const FString AssignedTaskForce = DirectTaskForce(Group);
    const FString TaskForce = AssignedTaskForce.IsEmpty() ? ParentTaskForce : AssignedTaskForce;

    const bool bFleetGroup = Group.IsStarshipGroup() || Group.IsFighterGroup()
        || Group.GetType() == ECOMBATGROUP_TYPE::LCA_SQUADRON
        || (!Fleet.IsEmpty() && Group.GetType() == ECOMBATGROUP_TYPE::SUPPORT);
    if (bFleetGroup)
    {
        const FString Formation = UTF8_TO_TCHAR(Group.GetDescription());
        ListIter<CombatUnit> Unit = Group.GetUnits();
        while (++Unit)
        {
            if (Unit->GetIFF() != FriendlyIFF)
                continue;
            const Text Region = Unit->GetRegion();
            Rows.Add({Fleet, TaskForce, Formation, UTF8_TO_TCHAR(Unit->GetName().data()),
                Region.length() ? UTF8_TO_TCHAR(Region.data()) : UTF8_TO_TCHAR(Group.GetRegion().data()),
                FString::Printf(TEXT("%d / %d ready"), Unit->ReadyCount(), Unit->GetCount())});
        }
    }

    ListIter<CombatGroup> Child = Group.GetComponents();
    while (++Child)
        CollectFleetRows(*Child.value(), FriendlyIFF, Fleet, TaskForce, Rows);
}

TArray<FTaskforceRow> ReadTaskforceRows(Ship& Observer)
{
    TArray<FTaskforceRow> Rows;
    Campaign* Story = Campaign::GetCampaign();
    if (!Story)
        return Rows;

    const int32 FriendlyIFF = Observer.GetIFF();
    if (FriendlyIFF <= 0)
        return Rows;

    ListIter<Combatant> Side = Story->GetCombatants();
    while (++Side)
    {
        if (Side->GetIFF() == FriendlyIFF && Side->GetForce())
            CollectFleetRows(*Side->GetForce(), FriendlyIFF, FString(), FString(), Rows);
    }
    Rows.StableSort([](const FTaskforceRow& A, const FTaskforceRow& B)
    {
        if (A.Fleet != B.Fleet)
            return A.Fleet < B.Fleet;
        if (A.TaskForce.IsEmpty() != B.TaskForce.IsEmpty())
            return !A.TaskForce.IsEmpty();
        return A.TaskForce < B.TaskForce;
    });
    return Rows;
}
}

namespace
{
TSharedRef<SWidget> FleetColumns(const FString& Formation, const FString& Unit,
    const FString& Region, const FString& Readiness, bool bHeader = false)
{
    auto Columns = SNew(SHorizontalBox);
    const FString* Values[] = { &Formation, &Unit, &Region, &Readiness };
    constexpr float Widths[] = { 3.f, 2.f, 2.f, 1.5f };
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Values); ++Index)
    {
        Columns->AddSlot().FillWidth(Widths[Index]).Padding(8, 3)
        [
            SNew(STextBlock)
            .Text(FText::FromString(*Values[Index]))
            .Font(MissionUIStyle::GetRowFont(bHeader ? 12 : 13))
            .ColorAndOpacity(bHeader ? FLinearColor(.52f, .79f, .93f) : FLinearColor::White)
            .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
        ];
    }
    return Columns;
}
}

TSharedRef<SWidget> UTaskforceDlg::RebuildWidget()
{
    auto Panel = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 12, 4)
        [FleetColumns(TEXT("FORMATION"), TEXT("UNIT"), TEXT("REGION"), TEXT("READINESS"), true)]
        + SVerticalBox::Slot().FillHeight(1)
        [SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(Rows, SVerticalBox)]];
    LastSnapshot.Reset();
    RefreshRows(0, 0);
    Panel->RegisterActiveTimer(1.f, FWidgetActiveTimerDelegate::CreateUObject(this, &UTaskforceDlg::RefreshRows));
    return Panel;
}

void UTaskforceDlg::ReleaseSlateResources(bool bReleaseChildren)
{
    Super::ReleaseSlateResources(bReleaseChildren);
    Rows.Reset();
}

EActiveTimerReturnType UTaskforceDlg::RefreshRows(double, float)
{
    if (!Rows)
        return EActiveTimerReturnType::Stop;

    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    const TArray<FTaskforceRow> Fleet = Player ? ReadTaskforceRows(*Player) : TArray<FTaskforceRow>();
    FString Snapshot;
    for (const auto& Row : Fleet)
        Snapshot += Row.Fleet + TEXT("|") + Row.TaskForce + TEXT("|") + Row.Formation
            + TEXT("|") + Row.Unit + TEXT("|") + Row.Region + TEXT("|") + Row.Readiness + TEXT("\n");
    if (Fleet.IsEmpty())
        Snapshot = TEXT("No allied fleet units are available in this campaign.");
    if (Snapshot == LastSnapshot)
        return EActiveTimerReturnType::Continue;

    LastSnapshot = MoveTemp(Snapshot);
    Rows->ClearChildren();
    if (Fleet.IsEmpty())
    {
        Rows->AddSlot().AutoHeight().Padding(8)
            [SNew(STextBlock).Text(FText::FromString(LastSnapshot))];
        return EActiveTimerReturnType::Continue;
    }

    FString LastFleet;
    FString LastTaskForce;
    bool bFirst = true;
    for (const auto& Row : Fleet)
    {
        const bool bNewFleet = bFirst || LastFleet != Row.Fleet;
        if (bNewFleet)
        {
            Rows->AddSlot().AutoHeight().Padding(8, 14, 8, 4)
            [
                SNew(STextBlock).Font(MissionUIStyle::GetRowFont(16))
                .Text(Row.Fleet.IsEmpty() ? INVTEXT("Independent formations") : FText::FromString(Row.Fleet))
            ];
            LastFleet = Row.Fleet;
        }
        if (bNewFleet || LastTaskForce != Row.TaskForce)
        {
            Rows->AddSlot().AutoHeight().Padding(16, 6, 8, 4)
            [
                SNew(STextBlock).Font(MissionUIStyle::GetRowFont(13))
                .ColorAndOpacity(FLinearColor(.52f, .79f, .93f))
                .Text(Row.TaskForce.IsEmpty() ? INVTEXT("Unassigned to a task force") : FText::FromString(Row.TaskForce))
            ];
            LastTaskForce = Row.TaskForce;
            bFirst = false;
        }
        Rows->AddSlot().AutoHeight()[FleetColumns(Row.Formation, Row.Unit, Row.Region, Row.Readiness)];
    }
    return EActiveTimerReturnType::Continue;
}

FString ResolveFleetTaskForce(CombatGroup* Group)
{
    for (; Group; Group = Group->GetParent())
    {
        FString Name = DirectTaskForce(*Group);
        if (!Name.IsEmpty())
            return Name;
    }
    return {};
}
