#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionReadyRoomTerminal.generated.h"

UENUM(BlueprintType)
enum class EOrionReadyRoomScreen : uint8
{
    Loadout,
    Agents,
    System,
    Region,
    Sorties
};

UCLASS()
class STARSHATTERWARS_API AOrionReadyRoomTerminal : public AActor
{
    GENERATED_BODY()

public:
    AOrionReadyRoomTerminal();
    bool Activate(APlayerController& Player) const;

    UPROPERTY(EditAnywhere, Category = "Terminal")
    EOrionReadyRoomScreen Screen = EOrionReadyRoomScreen::Loadout;
};
