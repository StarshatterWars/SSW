#pragma once
#include "CoreMinimal.h"
class Ship;
class WeaponDesign;
namespace SSWSalvo
{
    bool HasSalvoCapacity(double Integrity, double Committed, int32 Count, bool Capital, bool Urgent);
    bool AuthorizeAISalvo(Ship* Shooter, Ship* Victim, const WeaponDesign* Round, bool Reassign = false);
}
