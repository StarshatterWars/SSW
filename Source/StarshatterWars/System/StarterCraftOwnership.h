#pragma once
#include "GameStructs.h"

namespace StarterCraftOwnership
{
    bool Normalize(FS_PlayerGameInfo& Pilot);

    inline bool VisibleInHangar(const FPlayerHangarShip& Hull,FGuid Active)
    {return !Hull.bLost && !Hull.bSold && (!Hull.bAssigned || Hull.HullId==Active);}
}
