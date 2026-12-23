#pragma once
#include "CoreMinimal.h"
class SWidget;
namespace FighterPaint
{
    bool Supported(const FString& Family);
    TSharedRef<SWidget> Picker(const FString& Family, TFunction<bool()> Docked, TSharedRef<FText> Feedback);
}
