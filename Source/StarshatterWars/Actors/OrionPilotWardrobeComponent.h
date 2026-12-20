#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OrionPilotWardrobeComponent.generated.h"

class USkeletalMesh;
class USkeletalMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;

UENUM(BlueprintType)
enum class EOrionPilotGarment : uint8
{
    Helmet, Gloves, Trousers, Boots, Backpack, Jacket, Jumpsuit, FlightArmor, SquadronPatch, NameTape
};

UENUM(BlueprintType)
enum class EOrionPilotHelmetState : uint8
{
    Stowed, Carried, Worn
};

UCLASS(ClassGroup=(Orion), meta=(BlueprintSpawnableComponent))
class STARSHATTERWARS_API UOrionPilotWardrobeComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintCallable, Category="Orion|Wardrobe")
    void BindPoseSource(USkeletalMeshComponent* Body);

    UFUNCTION(BlueprintCallable, Category="Orion|Wardrobe")
    bool SetGarment(EOrionPilotGarment Slot, USkeletalMesh* Mesh);
    bool HasGarment(EOrionPilotGarment Slot) const { return Garments.Contains(Slot); }

    void SetGarmentMaterial(EOrionPilotGarment Slot, class UMaterialInterface* Material);

    UFUNCTION(BlueprintCallable, Category="Orion|Wardrobe")
    bool SetHelmetState(EOrionPilotHelmetState State);
    bool SetWornHelmetMesh(UStaticMesh* Mesh, USkeletalMeshComponent* Face);

    UFUNCTION(BlueprintPure, Category="Orion|Wardrobe")
    EOrionPilotHelmetState GetHelmetState() const { return HelmetState; }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Orion|Wardrobe")
    TObjectPtr<UStaticMesh> CarryHelmetMesh;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Orion|Wardrobe")
    FName CarrySocket = TEXT("hand_l");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Orion|Wardrobe")
    FTransform CarryOffset;

protected:
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    void UpdateHelmetVisibility();
    void RestoreScalpHair();
    TArray<TWeakObjectPtr<USceneComponent>> HiddenScalpHair;

    UPROPERTY(Transient)
    TObjectPtr<USkeletalMeshComponent> PoseSource;

    UPROPERTY(Transient)
    TMap<EOrionPilotGarment, TObjectPtr<USkeletalMeshComponent>> Garments;

    UPROPERTY(Transient)
    TObjectPtr<UStaticMeshComponent> CarriedHelmet;

    UPROPERTY(Transient)
    TObjectPtr<UStaticMeshComponent> WornHelmet;

    UPROPERTY(Transient)
    EOrionPilotHelmetState HelmetState = EOrionPilotHelmetState::Stowed;
};
