#pragma once

#include "../SSWCharacterActor.h"
#include "NpcPilotCharacter.generated.h"

/** Parent for on-foot MetaHuman pilot Blueprints. */
UCLASS(Blueprintable)
class STARSHATTERWARS_API ANpcPilotCharacter : public ASSWCharacterActor
{
    GENERATED_BODY()

public:
    ANpcPilotCharacter();

    // Assign the assembled MetaHuman body and locomotion AnimBP to the inherited Mesh.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pilot")
    FName Callsign;

    UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Pilot")
    TObjectPtr<UAnimSequence> PresentationAnimation;

protected:
    void BeginPlay() override;
};
