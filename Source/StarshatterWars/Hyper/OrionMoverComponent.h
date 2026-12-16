#pragma once

#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "OrionMoverComponent.generated.h"

UCLASS(Transient)
class UOrionMoverComponent : public UCharacterMoverComponent
{
    GENERATED_BODY()

public:
    UOrionMoverComponent();
    void ProduceInput(int32 DeltaTimeMS, FMoverInputCmdContext* Cmd) override;

protected:
    void BeginPlay() override;

private:
    UFUNCTION()
    void MirrorCharacterState(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);
    void OnPostSimulate(const FMoverTimeStep& TimeStep, const FMoverTickStartData& Start, FMoverTickEndData& End) override;
    void ApplyDeckCarry(const FMoverTimeStep& TimeStep, FMoverTickEndData& End);
    friend class FOrionWalkCameraCollisionTest;
    bool bPreviousJump = false;
};
