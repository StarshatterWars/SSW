#include "OrionKeypadLockComponent.h"
#include "GameFramework/Actor.h"

UOrionKeypadLockComponent::UOrionKeypadLockComponent()
{
    PrimaryComponentTick.bCanEverTick = false;
}

bool UOrionKeypadLockComponent::Configure(const FString& Identifier)
{
    if (bProcessing)
        return false;
    FString Candidate;
    for (TCHAR C : Identifier)
        if (C >= TEXT('0') && C <= TEXT('9'))
            Candidate.AppendChar(C);
    if (Candidate.Len() != 4)
        return false;
    Code = MoveTemp(Candidate);
    Entry.Reset();
    return true;
}

void UOrionKeypadLockComponent::SetEntry(const FString& Digits)
{
    if (bProcessing)
        return;
    FString Clean;
    for (TCHAR C : Digits)
        if (C >= TEXT('0') && C <= TEXT('9') && Clean.Len() < 4)
            Clean.AppendChar(C);
    Entry = MoveTemp(Clean);
}

bool UOrionKeypadLockComponent::AppendDigit(int32 Digit)
{
    if (bProcessing || Digit < 0 || Digit > 9)
        return false;
    if (Entry.Len() == 4)
        Entry.Reset();
    Entry.AppendChar(TEXT('0') + Digit);
    return true;
}

void UOrionKeypadLockComponent::ChangeLockState(bool bNewLocked)
{
    if (bLocked == bNewLocked)
        return;
    bLocked = bNewLocked;
    OnLockStateChanged.Broadcast(bLocked);
}

bool UOrionKeypadLockComponent::TryUnlock(TFunctionRef<bool()> Interact)
{
    if (bProcessing || Entry.Len() != 4)
        return false;
    TGuardValue<bool> Guard(bProcessing, true);
    const bool bMatch = IsConfigured() && Entry == Code && GetOwner() && GetOwner()->HasAuthority();
    Entry.Reset();
    bool bAccepted = false;
    if (bMatch)
    {
        ChangeLockState(false);
        bAccepted = Interact();
        ChangeLockState(true);
    }
    OnUnlockResult.Broadcast(bAccepted);
    return bAccepted;
}
