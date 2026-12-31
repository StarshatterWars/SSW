#pragma once
#include "AvengerCarrierActor.h"
#include "MentorCarrierActor.generated.h"

UCLASS()
class STARSHATTERWARS_API AMentorCarrierActor : public AAvengerCarrierActor
{
    GENERATED_BODY()
};

UCLASS()
class STARSHATTERWARS_API AVarkeshCarrierActor : public AThroughDeckCarrierActor
{
    GENERATED_BODY()
public:
    AVarkeshCarrierActor();
};
