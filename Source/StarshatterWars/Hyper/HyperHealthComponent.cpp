#include "HyperHealthComponent.h"

#include "GameFramework/Actor.h"
#include "Net/UnrealNetwork.h"
#include "Engine/World.h"
#include "TimerManager.h"

UHyperHealthComponent::UHyperHealthComponent()
{
    bWantsInitializeComponent = true;
    SetIsReplicatedByDefault(true);
}

void UHyperHealthComponent::InitializeComponent()
{
    Super::InitializeComponent();
    if (GetOwner()->HasAuthority())
    {
        MaxHealth = FMath::IsFinite(MaxHealth) ? FMath::Max(1.f, MaxHealth) : 100.f;
        CurrentHealth = MaxHealth;
    }
}

void UHyperHealthComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UHyperHealthComponent, MaxHealth);
    DOREPLIFETIME(UHyperHealthComponent, CurrentHealth);
}

void UHyperHealthComponent::SetCurrentHealth(float Health)
{
    const float Previous = CurrentHealth;
    CurrentHealth = FMath::Clamp(Health, 0.f, MaxHealth);
    OnRep_Health(Previous);
}

void UHyperHealthComponent::OnRep_Health(float PreviousHealth)
{
    if (PreviousHealth == CurrentHealth)
        return;

    if (CurrentHealth < PreviousHealth && GetWorld())
    {
        LastDamage = PreviousHealth - CurrentHealth;
        LastDamageTime = GetWorld()->GetTimeSeconds();
    }
    if (PreviousHealth > 0.f && CurrentHealth == 0.f)
        OnHealthDepleted.Broadcast();
    OnHealthChanged.Broadcast(PreviousHealth, CurrentHealth);
}

float UHyperHealthComponent::ApplyDamage(float Amount)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !FMath::IsFinite(Amount) || Amount <= 0.f)
        return 0.f;

    const float Applied = FMath::Min(Amount, CurrentHealth);
    SetCurrentHealth(CurrentHealth - Applied);
    if (UWorld* World = GetWorld(); Applied > 0.f && World)
    {
        if (CurrentHealth > 0.f)
            World->GetTimerManager().SetTimer(RecoveryTimer, this, &UHyperHealthComponent::Regenerate, 2.f, true, 8.f);
        else
            World->GetTimerManager().ClearTimer(RecoveryTimer);
    }
    return Applied;
}

float UHyperHealthComponent::Heal(float Amount)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !FMath::IsFinite(Amount) || Amount <= 0.f || CurrentHealth <= 0.f)
        return 0.f;

    const float Restored = FMath::Min(Amount, MaxHealth - CurrentHealth);
    SetCurrentHealth(CurrentHealth + Restored);
    return Restored;
}

float UHyperHealthComponent::GetRecentDamage() const
{
    const UWorld* World = GetWorld();
    const double Age = World ? World->GetTimeSeconds() - LastDamageTime : 4.0;
    return FMath::Clamp(LastDamage / 35.f, 0.f, 1.f) * static_cast<float>(FMath::Clamp(1.0 - Age / 4.0, 0.0, 1.0));
}

void UHyperHealthComponent::Regenerate()
{
    Heal(MaxHealth * .01f);
    if (CurrentHealth >= MaxHealth || CurrentHealth <= 0.f)
        GetWorld()->GetTimerManager().ClearTimer(RecoveryTimer);
}

void UHyperHealthComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (UWorld* World = GetWorld())
        World->GetTimerManager().ClearTimer(RecoveryTimer);
    Super::EndPlay(Reason);
}

void UHyperHealthComponent::SetHealthFraction(float Fraction)
{
    if (GetOwner() && GetOwner()->HasAuthority() && FMath::IsFinite(Fraction))
        SetCurrentHealth(FMath::Clamp(Fraction, 0.f, 1.f) * MaxHealth);
}
