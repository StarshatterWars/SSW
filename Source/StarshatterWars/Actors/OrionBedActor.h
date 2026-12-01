#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionBedActor.generated.h"

class UAnimSequence;
class AOrionReadyRoomTerminal;

UCLASS(Abstract, Blueprintable)
class STARSHATTERWARS_API AOrionPoseAnchorActor : public AActor
{
    GENERATED_BODY()

public:
    AOrionPoseAnchorActor();

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion|Pose")
    FName PoseAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion|Pose")
    TObjectPtr<UAnimSequence> PoseAnimation;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion|Pose")
    float InteractionDistance = 175.f;
};

UCLASS()
class STARSHATTERWARS_API AOrionBedActor : public AOrionPoseAnchorActor
{
    GENERATED_BODY()

public:
    AOrionBedActor();
};

UCLASS()
class STARSHATTERWARS_API AOrionSeatActor : public AOrionPoseAnchorActor
{
    GENERATED_BODY()

public:
    AOrionSeatActor();

    UPROPERTY(EditInstanceOnly, Category = "Orion|Pose")
    TObjectPtr<AOrionReadyRoomTerminal> LinkedTerminal;
};
