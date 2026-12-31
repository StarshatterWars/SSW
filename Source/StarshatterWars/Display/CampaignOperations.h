#pragma once
#include "CoreMinimal.h"
class SWidget;
class UGameInstance;

namespace CampaignOperations
{
    TSharedRef<SWidget> Create(UGameInstance* Game, TFunction<void(int32)> Close);
}
