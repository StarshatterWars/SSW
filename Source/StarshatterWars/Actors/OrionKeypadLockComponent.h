#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OrionKeypadLockComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOrionLockStateChanged, bool, bLocked);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOrionUnlockResult, bool, bAccepted);

/** Native keypad variant of Hyper AC_Lock. Each successful unlock grants one
 * interaction. The receiver owns the duration of the resulting action. */
UCLASS(ClassGroup=(Orion), meta=(BlueprintSpawnableComponent))
class STARSHATTERWARS_API UOrionKeypadLockComponent final : public UActorComponent
{
    GENERATED_BODY()

public:
    UOrionKeypadLockComponent();

    bool Configure(const FString& Identifier);
    void SetEntry(const FString& Digits);
    bool AppendDigit(int32 Digit);
    const FString& GetEntry() const { return Entry; }
    bool IsConfigured() const { return Code.Len() == 4; }

    /** Consume the completed entry even on refusal. No per-frame polling. */
    bool TryUnlock(TFunctionRef<bool()> Interact);

    UFUNCTION(BlueprintPure, Category="Orion|Lock")
    bool IsLocked() const { return bLocked; }

    UPROPERTY(BlueprintAssignable, Category="Orion|Lock")
    FOrionLockStateChanged OnLockStateChanged;

    UPROPERTY(BlueprintAssignable, Category="Orion|Lock")
    FOrionUnlockResult OnUnlockResult;

private:
    void ChangeLockState(bool bNewLocked);
    FString Code;
    FString Entry;
    bool bLocked = true;
    bool bProcessing = false;
};
