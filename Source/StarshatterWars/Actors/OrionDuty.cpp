#include "OrionDuty.h"
#include "../StarshatterWarsCharacter.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Pawn.h"
#include "StarshatterPlayerSubsystem.h"
#include "PlayerCharacter.h"

namespace
{
    const FOrionDoorRule Rooms[] = {
#include "OrionDoorRules.inl"
    };
}

const FOrionDoorRule* FOrionDoorRule::Find(const FVector& LocalSill)
{
    static const auto Index = [] {
        TMap<FIntVector, const FOrionDoorRule*> Map;
        for (const auto& Rule : Rooms)
            Map.Add(Rule.Sill, &Rule);
        return Map;
    }();
    return Index.FindRef(FIntVector(FMath::RoundToInt(LocalSill.X), FMath::RoundToInt(LocalSill.Y),
        FMath::RoundToInt(LocalSill.Z)));
}

const FColor* FOrionDoorRule::BranchTint(FName Branch)
{
    static const TMap<FName, FColor> BranchColors = {
        {TEXT("Engineering"), FColor(255,176,75)}, {TEXT("Research"), FColor(202,164,255)},
        {TEXT("Medical"), FColor(94,255,175)}, {TEXT("Command"), FColor(255,223,110)},
        {TEXT("Security"), FColor(255,114,102)}, {TEXT("Flight"), FColor(136,206,255)},
        {TEXT("Logistics"), FColor(110,236,235)}, {TEXT("MWR"), FColor(253,179,226)}
    };
    return BranchColors.Find(Branch);
}

FName FOrionDoorRule::SignBranch(const FVector& Position, const FString& Label)
{
    // Run only during installation. Match the sill across different label formats.
    if (Label.Contains(TEXT("MEDBAY")) || Label.Contains(TEXT("MEDICAL STORES"))) return TEXT("Medical");
    if (Label.Contains(TEXT("CREW SUPPORT")) || Label.Contains(TEXT("COMMUNAL HEAD"))) return TEXT("Logistics");
    if (Label.Contains(TEXT("CREW BERTH")) || Label == TEXT("MAIN BRIDGE") || Label == TEXT("FLEET OPERATIONS")
        || Label == TEXT("COMMAND GALLERY")) return TEXT("Command");
    if (Label.Contains(TEXT("LOCKER ROOM"))) return TEXT("Security");
    if (Label == TEXT("OBSERVATORY") || Label == TEXT("AFT OBSERVATORY")) return TEXT("Research");
    if (Label.Contains(TEXT("EVA AIRLOCK"))) return TEXT("Security");
    if (Label.StartsWith(TEXT("JUNIOR 11-")) || Label.StartsWith(TEXT("SENIOR 11-"))) return TEXT("Command");
    if (Label.Contains(TEXT("GROPOS"))) return TEXT("Security");
    if (Label.StartsWith(TEXT("REC   /")) || Label.StartsWith(TEXT("ALLIANCE MWR"))) return TEXT("MWR");
    if (Label.StartsWith(TEXT("DECK")) || Label.StartsWith(TEXT("<")) || Label.Contains(TEXT(">")))
        return NAME_None;
    const FOrionDoorRule* Best = nullptr;
    double Distance = FMath::Square(115.);
    for (const auto& Rule : Rooms)
    {
        const double D = FVector::DistSquared(Position, FVector(Rule.Sill) + FVector(0,0,240));
        if (D < Distance)
        {
            Best = &Rule;
            Distance = D;
        }
    }
    return Best ? FName(Best->Branch) : NAME_None;
}

bool UOrionDuty::PostPlayer(UStarshatterPlayerSubsystem& Players, FName Posting)
{
    static const TSet<FName> Departments = {TEXT("Bridge"), TEXT("Flight"), TEXT("Command"), TEXT("Security"),
        TEXT("Engineering"), TEXT("Medical"), TEXT("Research"), TEXT("Logistics")};
    if (!Players.HasLoaded() || !Departments.Contains(Posting)) return false;
    auto& Info=Players.GetMutablePlayerInfo();
    const FName Previous=Info.OrionDutyDepartment;
    Info.OrionDutyDepartment=Posting;
    if ((Previous==TEXT("Bridge")) != (Posting==TEXT("Bridge")))
        if (auto* PC=Players.GetGameInstance()->GetFirstLocalPlayerController())
            if (auto* Pilot=Cast<AStarshatterWarsCharacter>(PC->GetPawn()); Pilot && Pilot->HasOrionPilotBody() && !Pilot->RestoreOrionPilotOutfit())
            {
                Info.OrionDutyDepartment=Previous;
                return false;
            }
    Players.MarkDirty();
    return true;
}

void FOrionDoorRule::Credentials(const APawn& Pawn, int32& Rank, FName& Posting)
{
    Rank = INDEX_NONE;
    Posting = NAME_None;
    if (Pawn.IsPlayerControlled())
    {
        // The local profile must never confer access on a remote player.
        if (Pawn.GetNetMode() != NM_Standalone || !Pawn.IsLocallyControlled()) return;
        auto* Instance = Pawn.GetGameInstance();
        const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
        if (!Players || !Players->HasLoaded()) return;
        const auto& Info = Players->GetPlayerInfo();
        const auto* Pilot = PlayerCharacter::GetCurrentPlayer();
        Rank = Pilot ? Pilot->GetRank() : Info.Rank;
        Posting = Info.OrionDutyDepartment==TEXT("Bridge") ? FName(TEXT("Command")) : Info.OrionDutyDepartment;
        return;
    }
    const auto* Duty = Pawn.FindComponentByClass<UOrionDuty>();
    if (Duty)
    {
        Rank = Duty->Rank;
        Posting = Duty->Department;
    }
}

bool FOrionDoorRule::Allows(const APawn& Pawn) const
{
    if (!*Department) return true;
    int32 Rank;
    FName Posting;
    Credentials(Pawn, Rank, Posting);
    return Admits(Rank, Posting);
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionDutyTest, "Starshatter.Orion.DoorPermissions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOrionDutyTest::RunTest(const FString&)
{
    int32 Restricted = 0;
    for (const auto& Rule : Rooms)
    {
        if (FOrionDoorRule::Find(FVector(Rule.Sill)) != &Rule) AddError(TEXT("Duplicate door"));
        if (!*Rule.Department) continue;
        ++Restricted;
        const FName Duty(Rule.Department);
        TestFalse(TEXT("Rank alone"), Rule.Admits(20, TEXT("Other")));
        TestFalse(TEXT("Assignment alone"), Rule.Admits(Rule.MinimumRank - 1, Duty));
        TestTrue(TEXT("Qualified"), Rule.Admits(Rule.MinimumRank, Duty));
        TestTrue(TEXT("Approach"), Rule.IsEntry(FVector(Rule.Sill) - 100. * Rule.Inward));
        TestFalse(TEXT("Exit"), Rule.IsEntry(FVector(Rule.Sill) + 100. * Rule.Inward));
    }
    TestTrue(TEXT("Restricted compartments"), Restricted > 0);
    return !HasAnyErrors();
}
#endif
