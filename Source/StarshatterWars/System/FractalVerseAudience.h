#pragma once

#include "CoreMinimal.h"
#include "SimRegion.h"

// Built for one snapshot on the game thread. Region pointers never outlive that pass.
template<typename TRecipient>
class TFractalVerseAudience
{
    TMap<SimRegion*, TArray<TRecipient>> Groups;
public:
    bool Subscribe(SimRegion* Region, TRecipient Recipient)
    {
        if (!Region || !Region->GetSystem()) return false;
        Groups.FindOrAdd(Region).Add(Recipient);
        return true;
    }

    bool IsEmpty() const { return Groups.IsEmpty(); }

    template<typename TVisit>
    void ForEachRegion(TVisit&& Visit) const
    {
        for (const auto& Pair : Groups) Visit(Pair.Key, &Pair.Value);
    }
};
