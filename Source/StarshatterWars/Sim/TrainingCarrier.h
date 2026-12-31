#pragma once
#include "Ship.h"
#include "ShipDesign.h"

namespace TrainingCarrier
{
    // Fleet carriers (including Archon in the training story) must remain deployable.
    inline bool IsMarakan(const Ship& Hull)
    {
        return Hull.Design() && (FCStringAnsi::Stricmp(Hull.Design()->name,"Varkesh")==0 ||
                                 FCStringAnsi::Stricmp(Hull.Design()->name,"VarkeshFCL")==0);
    }
    inline bool IsPermanent(const Ship& Hull)
    {
        return Hull.Design() && (FCStringAnsi::Stricmp(Hull.Design()->name,"Varkesh")==0 ||
                                 FCStringAnsi::Stricmp(Hull.Design()->name,"Mentor")==0);
    }
    inline bool HasThroughDeck(const Ship& Hull)
    {
        return IsPermanent(Hull) || IsMarakan(Hull) ||
               (Hull.Design() && FCStringAnsi::Stricmp(Hull.Design()->name,"AvengerCVL")==0);
    }
}
