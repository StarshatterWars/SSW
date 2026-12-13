#include "NPCTongitsActor.h"
#include "../Game/OrionTongits.h"

ANPCTongitsActor::ANPCTongitsActor()
{
    PrimaryActorTick.bCanEverTick = false;
    SetReplicates(false);
}

bool ANPCTongitsActor::Join(int32 Seat)
{
    if (Seat < 1 || Seat > 2 || CrewSeat != INDEX_NONE) return false;
    CrewSeat = Seat;
    return true;
}

bool ANPCTongitsActor::TakeTurn(FOrionTongits& Round) const
{
    if (CrewSeat == INDEX_NONE || Round.Seat != CrewSeat || GetNetMode()!=NM_Standalone) return false;
    // A conservative first opponent and a second who fights closer draws.
    return Round.PlayCrewTurn(CrewSeat == 1 ? 12 : 16, CrewSeat == 1 ? 5 : 8);
}
