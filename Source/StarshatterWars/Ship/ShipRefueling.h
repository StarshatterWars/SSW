#pragma once

#include "CoreMinimal.h"

class Ship;
class UGameInstance;
struct FEconomyState;

namespace ShipRefueling
{
    double TankTonnes(const Ship& Craft);
    FText FuelUse(const Ship& Craft);
    double FillTank(FEconomyState& State, FName Store, FName Item, double Capacity, double& Percent);
    double PrepareFighter(Ship& Carrier, Ship& Fighter);
    FText Request(UGameInstance* Instance, bool bReplenishAviation);
}
