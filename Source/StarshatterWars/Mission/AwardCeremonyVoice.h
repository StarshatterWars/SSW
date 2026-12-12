#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPtr.h"

class UAudioComponent;
class USoundBase;
enum class EEMPIRE_NAME : uint8;

namespace AwardCeremonyVoice
{
    struct FRecording
    {
        FString Caption;
        TSoftObjectPtr<USoundBase> Sound;
    };

    const FRecording* Find(EEMPIRE_NAME Empire, bool bRank, int32 Id);
    UAudioComponent* Play(UObject* Context, EEMPIRE_NAME Empire, bool bRank, int32 Id);
}
