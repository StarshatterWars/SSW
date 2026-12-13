#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NPCTongitsActor.generated.h"

class FOrionTongits;

UCLASS()
class STARSHATTERWARS_API ANPCTongitsActor : public AActor
{
    GENERATED_BODY()
public:
    ANPCTongitsActor();
    bool Join(int32 Seat);
    bool TakeTurn(FOrionTongits& Round) const;
private:
    int32 CrewSeat = INDEX_NONE;
};
