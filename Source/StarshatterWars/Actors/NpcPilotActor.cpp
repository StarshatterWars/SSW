#include "NpcPilotActor.h"
#include "NpcPilotCharacter.h"
#include "OrionSortieBoard.h"
#include "Components/SceneComponent.h"
#include "Engine/GameInstance.h"
#include "StarshatterPlayerSubsystem.h"

ANpcPilotActor::ANpcPilotActor()
{
    PrimaryActorTick.bCanEverTick = false;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("PilotRoot"));
}

void ANpcPilotActor::Initialize(FName InCallsign)
{
    check(Callsign.IsNone());
    Callsign = InCallsign;
}

TSoftClassPtr<ANpcPilotCharacter> ANpcPilotActor::GetOnFootCharacterClass() const
{
    return ResolveOrionNpcPilotCharacter(Callsign);
}

int32 ANpcPilotActor::GetRecordedSorties() const
{
    const UGameInstance* Instance = GetGameInstance();
    const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    const auto* Record = Players && Players->HasLoaded()
        ? Players->GetPlayerInfo().OrionPilotRecords.Find(Callsign) : nullptr;
    return Record ? Record->Sorties : 0;
}

ENpcPilotRating ANpcPilotActor::CombatRatingForSorties(int32 Sorties)
{
    if (Sorties >= 30) return ENpcPilotRating::Ace;
    if (Sorties >= 15) return ENpcPilotRating::Veteran;
    if (Sorties >= 5) return ENpcPilotRating::Regular;
    return ENpcPilotRating::Green;
}

ENpcPilotRating ANpcPilotActor::GetCombatRating() const
{
    return CombatRatingForSorties(GetRecordedSorties());
}
