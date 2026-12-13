#include "HyperDamageComponent.h"

#include "GameFramework/Actor.h"
#include "HyperHealthComponent.h"

void UHyperDamageComponent::ApplyLandingImpact(double FallingSpeed)
{
    AActor* Owner = GetOwner();
    constexpr double SafeSpeed = 850.0;
    constexpr double DamagePerSpeed = .10;
    if (Owner && Owner->HasAuthority() && FMath::IsFinite(FallingSpeed) && FallingSpeed > SafeSpeed)
        ApplyEnvironmentalDamage(static_cast<float>(FMath::Min((FallingSpeed - SafeSpeed) * DamagePerSpeed, 1000.0)));
}

void UHyperDamageComponent::ApplyEnvironmentalDamage(float Amount)
{
    if (AActor* Owner = GetOwner(); Owner && Owner->CanBeDamaged())
        HandleDamage(Owner, Amount, nullptr, nullptr, nullptr);
}

void UHyperDamageComponent::OnRegister()
{
    Super::OnRegister();
    if (AActor* Owner = GetOwner())
        Owner->OnTakeAnyDamage.AddUniqueDynamic(this, &UHyperDamageComponent::HandleDamage);
}

void UHyperDamageComponent::OnUnregister()
{
    if (AActor* Owner = GetOwner())
        Owner->OnTakeAnyDamage.RemoveDynamic(this, &UHyperDamageComponent::HandleDamage);
    Super::OnUnregister();
}

void UHyperDamageComponent::HandleDamage(AActor* DamagedActor, float Damage, const UDamageType*, AController*, AActor*)
{
    if (UHyperHealthComponent* Health = DamagedActor->FindComponentByClass<UHyperHealthComponent>())
        Health->ApplyDamage(Damage);
}
