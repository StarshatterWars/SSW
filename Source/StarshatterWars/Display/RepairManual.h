#pragma once

#include "CoreMinimal.h"

class SWidget;
class UGameInstance;

namespace RepairManual
{
    TSharedRef<SWidget> Build(UGameInstance* Instance, const FString& Context = {}, const FString& Filter = {});
}
