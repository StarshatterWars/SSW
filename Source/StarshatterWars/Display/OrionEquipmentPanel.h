#pragma once
#include "CoreMinimal.h"

class AStarshatterWarsCharacter;
class SWidget;

namespace OrionEquipment
{
    TSharedRef<SWidget> BuildPanel(AStarshatterWarsCharacter* Pilot, TFunction<void()> Close);
}
