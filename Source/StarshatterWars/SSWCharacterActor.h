#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "SSWCharacterActor.generated.h"

class UAnimMontage;
class UAnimSequence;
class UTexture2D;
class UMeshComponent;

USTRUCT(BlueprintType)
struct FStarshatterEmote
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Emote")
    FName Id;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Emote")
    FText Label;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Emote")
    TObjectPtr<UTexture2D> Icon;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Emote")
    TObjectPtr<UAnimMontage> Montage;
};

USTRUCT(BlueprintType)
struct FStarshatterEmoteSlice
{
    GENERATED_BODY()

    // Matches an entry in Emotes unless a sequence is assigned.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Emote")
    FName Action;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Emote")
    FText Label;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Emote")
    TSoftObjectPtr<UAnimSequence> Sequence;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Emote")
    bool bSeated = false;

    // Ordered images loop in the wheel. A single frame acts as a static icon.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Emote")
    TArray<TObjectPtr<UTexture2D>> PreviewFrames;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Emote", meta = (ClampMin = "1", ClampMax = "30"))
    float PreviewFramesPerSecond = 8.f;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FStarshatterEmoteChanged, FName, Emote, bool, bPlaying);

UCLASS(Abstract, Blueprintable)
class STARSHATTERWARS_API ASSWCharacterActor : public ACharacter
{
    GENERATED_BODY()

public:
    ASSWCharacterActor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

    // UE 5.8 carries this in FRepMovement for simulated proxies.
    bool ShouldReplicateAcceleration() const override { return true; }

    // MeshAnchor is the desired world transform of the character's skeletal mesh.
    UFUNCTION(BlueprintCallable, Category = "Character|Actions")
    virtual bool BeginPoseAction(FName Action, UAnimSequence* Animation, const FTransform& MeshAnchor,
                                 bool bLoop = false, float StartTime = 0.f);

    UFUNCTION(BlueprintCallable, Category = "Character|Actions")
    bool TryPlayAnimationAction(FName Action, UAnimSequence* Animation, bool bSeated);

    UFUNCTION(BlueprintCallable, Category = "Character|Actions")
    virtual void EndPoseAction();

    UFUNCTION(BlueprintPure, Category = "Character|Actions")
    FName GetActivePoseAction() const { return ActivePoseAction; }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Character|Wardrobe")
    FLinearColor OutfitTint = FLinearColor::White;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Character|Wardrobe")
    FName OutfitTintMaterialSlot;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Character|Wardrobe")
    FName OutfitTintParameter = TEXT("UniformTint");

    UFUNCTION(BlueprintCallable, Category = "Character|Wardrobe")
    bool ApplyOutfitTint(UMeshComponent* GarmentMesh) const;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character|Emotes")
    TArray<FStarshatterEmote> Emotes;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character|Emotes", meta = (ClampMin = "3", ClampMax = "12"))
    int32 EmoteSlicesPerRing = 8;

    // Entries are arranged clockwise from the top. An empty list uses the built-in actions.
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Character|Emotes")
    TArray<FStarshatterEmoteSlice> EmoteSlices;

    UPROPERTY(BlueprintAssignable, Category = "Character|Emotes")
    FStarshatterEmoteChanged OnEmoteChanged;

    UFUNCTION(BlueprintCallable, Category = "Character|Emotes")
    bool TryPlayEmote(FName EmoteId);

    UFUNCTION(BlueprintCallable, Category = "Character|Emotes")
    void CancelEmote();

    UFUNCTION(BlueprintPure, Category = "Character|Emotes")
    FName GetActiveEmote() const { return ActiveEmote; }

protected:
    bool ApplyOutfitTintToMesh(UMeshComponent& Garment, FLinearColor Tint) const;
    void BeginPlay() override;
    void EndPlay(const EEndPlayReason::Type Reason) override;
    void UnPossessed() override;

private:
    void HandleEmoteEnded(UAnimMontage* Montage, bool bInterrupted);

    FName ActiveEmote;

    UPROPERTY(Transient)
    TObjectPtr<UAnimMontage> ActiveEmoteMontage;

    FName ActivePoseAction;

    UPROPERTY(Transient)
    TObjectPtr<UAnimSequence> ActivePoseAnimation;

    FTimerHandle AnimationActionTimer;
    FTransform SavedMeshTransform;
    uint8 SavedMovementMode = 0;
    uint8 SavedCustomMovementMode = 0;
    uint8 SavedAnimationMode = 0;
};
