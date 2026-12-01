#include "OrionBedActor.h"

#include "Animation/AnimSequence.h"
#include "Components/SceneComponent.h"
#include "UObject/ConstructorHelpers.h"

AOrionPoseAnchorActor::AOrionPoseAnchorActor()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("PoseMeshAnchor")));
}

AOrionBedActor::AOrionBedActor()
{
    PoseAction = TEXT("Sleep");
    static const ConstructorHelpers::FObjectFinder<UAnimSequence> SleepClip(
        TEXT("/Game/ThirdPerson/Animations/Orion/SSW_A_LaySide_Bed.SSW_A_LaySide_Bed"));
    PoseAnimation = SleepClip.Object;
}

AOrionSeatActor::AOrionSeatActor()
{
    PoseAction = TEXT("Sit");
    InteractionDistance = 135.f;
    static const ConstructorHelpers::FObjectFinder<UAnimSequence> SeatClip(
        TEXT("/Game/ThirdPerson/Animations/Orion/SSW_A_chair_sit_01.SSW_A_chair_sit_01"));
    PoseAnimation = SeatClip.Object;
}
