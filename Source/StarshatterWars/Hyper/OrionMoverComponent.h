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
    UFUNCTION()
    void CarryRider(const FMoverTimeStep& TimeStep, FMoverSyncState& Sync, FMoverAuxStateContext& Aux);
    friend class FOrionWalkCameraCollisionTest;
    bool bPreviousJump = false;
};
