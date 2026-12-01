#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "SSWCharacterActor.generated.h"

class UAnimSequence;

UCLASS(Abstract, Blueprintable)
class STARSHATTERWARS_API ASSWCharacterActor : public ACharacter
{
    GENERATED_BODY()

public:
    // MeshAnchor is the desired world transform of the character's skeletal mesh.
    UFUNCTION(BlueprintCallable, Category = "Character|Actions")
    bool BeginPoseAction(FName Action, UAnimSequence* Animation, const FTransform& MeshAnchor, bool bLoop = false);

    UFUNCTION(BlueprintCallable, Category = "Character|Actions")
    void EndPoseAction();

    UFUNCTION(BlueprintPure, Category = "Character|Actions")
    FName GetActivePoseAction() const { return ActivePoseAction; }

protected:
    void UnPossessed() override;

private:
    FName ActivePoseAction;
    FTransform SavedMeshTransform;
    uint8 SavedMovementMode = 0;
    uint8 SavedCustomMovementMode = 0;
    uint8 SavedAnimationMode = 0;
};
