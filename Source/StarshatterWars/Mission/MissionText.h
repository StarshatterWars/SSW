#pragma once

#include "CoreMinimal.h"

class Campaign;

namespace MissionText
{
    struct FTokens
    {
        FString Rank;
        FString Name;
        FString Group;
        FString Time;
    };

    FString Expand(const FString& Text, const FTokens& Tokens);
    FString Resolve(const FString& Text, Campaign* Context = nullptr, TOptional<double> Time = {});
}
