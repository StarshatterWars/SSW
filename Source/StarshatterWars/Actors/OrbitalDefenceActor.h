#pragma once

#include "ShipActor.h"
#include "OrbitalDefenceActor.generated.h"

/** The GOD model is already at SSW scale. Its position is local to the homeworld region. */
UCLASS()
class STARSHATTERWARS_API AOrbitalDefenceActor : public AShipActor
{
    GENERATED_BODY()
public:
    AOrbitalDefenceActor();
};
