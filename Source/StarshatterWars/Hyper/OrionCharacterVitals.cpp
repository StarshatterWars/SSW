#include "../StarshatterWarsCharacter.h"
#include "../OrionCharacterMovement.h"
#include "../System/SSWRuntimeSubsystem.h"
#include "HyperPlanetClimate.h"

#include "Engine/GameInstance.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HyperDamageComponent.h"
#include "HyperHealthComponent.h"
#include "EngineUtils.h"
#include "OrionOfficerQuarters.h"
#include "OrionPilotWardrobeComponent.h"
#include "Engine/StaticMesh.h"
#include "GalaxyTrafficSubsystem.h"
#include "GuildCareerProgression.h"
#include "LedgerCommandAI.h"
#include "Sim.h"
#include "Ship.h"
#include "StarshatterPlayerSubsystem.h"

void AStarshatterWarsCharacter::UpdateOrionVitals()
{
    if (!IsPlayerControlled() || !IsLocallyControlled())
        return;
    auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!Players)
        return;

    const auto* Runtime = GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();
    const auto* Ground = Runtime ? Runtime->GetActiveGroundClimate() : nullptr;
    if (!Ground && !Tags.Contains(TEXT("OrionReadyingPawn")))
    {
        HideHyperConditionOverlay();
        return;
    }
    FS_PlayerGameInfo& Profile = Players->GetMutablePlayerInfo();
    OrionResolvedAmbientCelsius = Ground ? float(Ground->TemperatureCelsius) : OrionAmbientCelsius;
    float RoomWetness = Ground ? Ground->RainExposure() : 0.f;
    bool bByTreatmentBed = false;
    const FVector Position = GetActorLocation();
    double NearestClimate = TNumericLimits<double>::Max();
    for (TActorIterator<AOrionOfficerQuarters> It(GetWorld()); It; ++It)
    {
        const auto& Room = *It;
        const FVector Local = Room->GetActorTransform().InverseTransformPosition(Position);
        const FVector Offset = Local - Room->ClimateCenter;
        const double Distance = Offset.SizeSquared();
        if (!Room->ClimateHalfExtent.IsNearlyZero() && Distance < NearestClimate &&
            FBox(-Room->ClimateHalfExtent, Room->ClimateHalfExtent).IsInsideOrOn(Offset))
        {
            NearestClimate = Distance;
            OrionResolvedAmbientCelsius = Room->RoomTemperatureCelsius;
            RoomWetness = FMath::Clamp(Room->RoomWetness, 0.f, 1.f);
        }
        if (HasAuthority() && !bByTreatmentBed && HyperHealth->GetHealthFraction() < 1.f &&
            (Room->GetClass()->GetName().Contains(TEXT("Medbay")) ||
                Room->GetClass()->GetName().Contains(TEXT("MedicalTriage"))))
        {
            for (const auto& Prop : Room->Furnishings)
            {
                if (!Prop.Mesh || !Prop.Mesh->GetName().Contains(TEXT("Bed")) ||
                    Prop.Mesh->GetName().Contains(TEXT("Scanner")))
                    continue;
                const FVector Bed = Prop.Transform.TransformPosition(Prop.Mesh->GetBounds().Origin);
                if (FVector::DistSquared(Local, Bed) < FMath::Square(135.0))
                {
                    bByTreatmentBed = true;
                    break;
                }
            }
        }
    }
    if (bByTreatmentBed)
    {
        if (HyperHealth->GetCurrentHealth() <= 0.f)
            HyperHealth->SetHealthFraction(.01f);
        HyperHealth->Heal(4.f);
    }

    const bool bSuit = PilotWardrobe->HasGarment(EOrionPilotGarment::FlightArmor) &&
        PilotWardrobe->GetHelmetState() == EOrionPilotHelmetState::Worn;
    const bool bJumpsuit = PilotWardrobe->HasGarment(EOrionPilotGarment::Jumpsuit);
    const float Protection = bSuit ? .72f : bJumpsuit ? .2f : 0.f;
    OrionWetness = GetCharacterMovement()->IsSwimming() ? 1.f
        : FMath::Max(RoomWetness * (1.f - Protection), OrionWetness - .017f);
    const float EffectiveCelsius = FMath::Lerp(OrionResolvedAmbientCelsius, 21.f, Protection)
        - 3.f * OrionWetness * (1.f - Protection);
    // These thresholds and stamina penalties come from Hyper's attribute defaults and state-effect table.
    constexpr float VeryCold = -1.f;
    constexpr float Cold = 7.f;
    constexpr float Hot = 28.f;
    constexpr float VeryHot = 35.f;
    const float ThermalStaminaPenalty = EffectiveCelsius <= VeryCold ? 3.f : EffectiveCelsius <= Cold ? 1.f
        : EffectiveCelsius >= VeryHot ? 4.f : EffectiveCelsius >= Hot ? 2.f : 0.f;
    const bool bResting = GetActivePoseAction() == TEXT("Sleep");
    const float Exertion = FMath::Clamp(static_cast<float>((GetVelocity().Size2D() - 210.) / 240.), 0.f, 1.f);
    const float DexterityEfficiency = 1.f - 0.01f * GuildCareerProgression::Attributes(Profile).Dexterity;
    const float StaminaChange = bResting ? 2.5f : 1.1f - 4.3f * Exertion * DexterityEfficiency;
    Profile.PilotStamina = FMath::Clamp(Profile.PilotStamina + StaminaChange - ThermalStaminaPenalty, 0.f, 100.f);
    if (auto* Gait = Cast<UOrionCharacterMovement>(GetCharacterMovement()))
        Gait->SetExhaustion(Profile.PilotStamina);
    const float Fatigue = (100.f - Profile.PilotStamina) * .01f;
    const float Injury = 1.f - HyperHealth->GetHealthFraction();
    const float RestingPulse = bResting ? 58.f : 68.f;
    OrionPulse = FMath::Lerp(OrionPulse, RestingPulse + 92.f * Exertion + 24.f * Fatigue + 30.f * Injury, .25f);
    OrionSystolic = FMath::Lerp(OrionSystolic, 118.f + 30.f * Exertion - 36.f * Injury, .25f);
    OrionDiastolic = FMath::Lerp(OrionDiastolic, 76.f + 8.f * Exertion - 20.f * Injury, .25f);

    Profile.PilotFood = FMath::Max(0.f, Profile.PilotFood - .003f - .004f * Exertion);
    Profile.PilotHydration = FMath::Max(0.f, Profile.PilotHydration - .004f - .008f * Exertion);
    const float Exposure = EffectiveCelsius < Cold ? (Cold - EffectiveCelsius) * .08f : -.4f;
    Profile.PilotColdExposure = FMath::Clamp(Profile.PilotColdExposure + Exposure, 0.f, 100.f);
    OrionLocalCold = Profile.PilotColdExposure * .01f;
    const float HeatRate = EffectiveCelsius > Hot ? (EffectiveCelsius - Hot) * .0008f : -.015f;
    OrionHeat = FMath::Clamp(OrionHeat + HeatRate, 0.f, 1.f);
    OrionSickness = FMath::Max(FMath::Max(0.f, OrionSickness - .005f),
        FMath::Clamp((15.f - FMath::Min(Profile.PilotFood, Profile.PilotHydration)) / 15.f, 0.f, 1.f));
    Profile.PilotStimLoad = FMath::Max(0.f, Profile.PilotStimLoad - 1.f / 180.f);
    const float StimStress = FMath::Clamp(Profile.PilotStimLoad - 1.f, 0.f, 1.f);
    OrionSickness = FMath::Max(OrionSickness, StimStress);
    if (HasAuthority())
    {
        if (Profile.PilotStimLoad >= 2.f)
            HyperDamage->ApplyEnvironmentalDamage(2.f);
        const float Hazard = FMath::Max(OrionLocalCold, OrionHeat);
        const bool bExtremeTemperature = EffectiveCelsius <= VeryCold || EffectiveCelsius >= VeryHot;
        if (bExtremeTemperature && Hazard >= .60f)
            HyperDamage->ApplyEnvironmentalDamage(FMath::Lerp(.5f, 2.f, (Hazard - .60f) / .40f));
    }
    ShowHyperConditionOverlay();
}

void AStarshatterWarsCharacter::Landed(const FHitResult& Hit)
{
    const double ImpactSpeed = FVector::DotProduct(GetVelocity(), GetCharacterMovement()->GetGravityDirection());
    Super::Landed(Hit);
    HyperDamage->ApplyLandingImpact(ImpactSpeed);
}

void AStarshatterWarsCharacter::SetOrionSickness(float Severity)
{
    if (FMath::IsFinite(Severity))
        OrionSickness = FMath::Clamp(Severity, 0.f, 1.f);
}

void AStarshatterWarsCharacter::SetOrionAmbientTemperature(float Celsius)
{
    if (FMath::IsFinite(Celsius))
    {
        OrionAmbientCelsius = Celsius;
        OrionResolvedAmbientCelsius = Celsius;
    }
}

void AStarshatterWarsCharacter::RestoreOrionNutrition(float Food, float Hydration)
{
    if (!IsPlayerControlled() || !IsLocallyControlled() || !FMath::IsFinite(Food) || !FMath::IsFinite(Hydration))
        return;
    if (auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr)
    {
        FS_PlayerGameInfo& Profile = Players->GetMutablePlayerInfo();
        Profile.PilotFood = FMath::Clamp(Profile.PilotFood + FMath::Max(0.f, Food), 0.f, 100.f);
        Profile.PilotHydration = FMath::Clamp(Profile.PilotHydration + FMath::Max(0.f, Hydration), 0.f, 100.f);
    }
}

void AStarshatterWarsCharacter::SetOrionHealthFraction(float HealthFraction)
{
    HyperHealth->SetHealthFraction(HealthFraction);
}

FText AStarshatterWarsCharacter::GetOrionVital(EOrionVital Vital) const
{
    const auto Percent = [](float Value)
    {
        return FText::Format(INVTEXT("{0}%"), FMath::RoundToInt(Value));
    };
    switch (Vital)
    {
    case EOrionVital::Pressure:
        return FText::Format(INVTEXT("{0}/{1} mmHg"), FMath::RoundToInt(OrionSystolic), FMath::RoundToInt(OrionDiastolic));
    case EOrionVital::Pulse:
        return FText::Format(INVTEXT("{0} BPM"), FMath::RoundToInt(OrionPulse));
    case EOrionVital::Temperature:
        return FText::Format(INVTEXT("{0} C"), FMath::RoundToInt(OrionResolvedAmbientCelsius));
    case EOrionVital::Health:
        return Percent(HyperHealth->GetHealthFraction() * 100.f);
    default:
        break;
    }

    const auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!Players)
        return FText::GetEmpty();
    const auto& Profile = Players->GetPlayerInfo();
    switch (Vital)
    {
    case EOrionVital::Stamina: return Percent(Profile.PilotStamina);
    case EOrionVital::Hunger: return Percent(100.f - Profile.PilotFood);
    case EOrionVital::Hydration: return Percent(Profile.PilotHydration);
    case EOrionVital::Cold: return Percent(Profile.PilotColdExposure);
    default: return FText::GetEmpty();
    }
}

void AStarshatterWarsCharacter::InitializeOrionHealthProfile()
{
    if (bHasOrionHealthProfile || !HasAuthority() || !Tags.Contains(TEXT("OrionReadyingPawn")))
        return;
    auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!Players)
        return;

    HyperHealth->SetHealthFraction(Players->GetPlayerInfo().PilotHealthFraction);
    bHasOrionHealthProfile = true;
    HyperHealth->OnHealthChanged.AddUniqueDynamic(this, &AStarshatterWarsCharacter::HandleOrionHealthChanged);
}

void AStarshatterWarsCharacter::HandleOrionHealthChanged(float, float)
{
    if (!bHasOrionHealthProfile || !IsLocallyControlled())
        return;
    auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!Players)
        return;

    Players->GetMutablePlayerInfo().PilotHealthFraction = HyperHealth->GetHealthFraction();
    if (!GetWorldTimerManager().IsTimerActive(OrionHealthSaveTimer))
        GetWorldTimerManager().SetTimer(OrionHealthSaveTimer, this, &AStarshatterWarsCharacter::SaveOrionHealthProfile, 5.f, false);
}

void AStarshatterWarsCharacter::SaveOrionHealthProfile()
{
    if (!bHasOrionHealthProfile || !GetWorld())
        return;
    GetWorldTimerManager().ClearTimer(OrionHealthSaveTimer);
    if (auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr)
        Players->SaveActivePlayerProgress();
}

bool AStarshatterWarsCharacter::CanUseOrionStaminaAid(FName Item) const
{
    if ((Item != TEXT("stim") && Item != TEXT("stamina pack")) || !HasAuthority() || !IsLocallyControlled()
        || GetNetMode() != NM_Standalone || HyperHealth->GetCurrentHealth() <= 0.f)
        return false;
    const auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    Sim* Simulation = Sim::GetSim();
    const Ship* Craft = Simulation ? Simulation->GetPlayerShip() : nullptr;
    return Players && Craft && Players->GetPlayerInfo().PilotStamina < 55.f &&
        FEconomyLedger::Available(Simulation->ReadEconomy(), Craft->GetCargoInventoryKey(), Item) >= 1.;
}

bool AStarshatterWarsCharacter::UseOrionStaminaAid(FName Item)
{
    if (bStaminaAidPending || !CanUseOrionStaminaAid(Item))
        return false;

    auto* Domain = GetGameInstance()->GetSubsystem<UGalaxyTrafficSubsystem>();
    if (!Domain)
        return false;

    const FName Hold = Sim::GetSim()->GetPlayerShip()->GetCargoInventoryKey();
    FNativeLedgerCommand Command;
    Command.Action = ELedgerCommand::ConsumeStaminaAid;
    Command.Receipt = FGuid::NewGuid();
    Command.Source = Hold;
    Command.Item = Item;
    Command.Quantity = 1.;

    const TWeakObjectPtr<AStarshatterWarsCharacter> Weak(this);
    bStaminaAidPending = true;
    FText Reason;
    const bool Queued = Domain->QueueLedgerCommand(MoveTemp(Command), INVTEXT("Use stamina aid"),
        [Weak, Item, Hold](FText& Error)
        {
            Sim* Simulation = Sim::GetSim();
            const Ship* Craft = Simulation ? Simulation->GetPlayerShip() : nullptr;
            if (Weak.IsValid() && Craft && Craft->GetCargoInventoryKey() == Hold && Weak->CanUseOrionStaminaAid(Item))
                return true;
            Error = INVTEXT("Stamina or available cargo changed.");
            return false;
        },
        [Weak, Item]()
        {
            if (!Weak.IsValid())
                return false;

            auto* Players = Weak->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
            auto& Profile = Players->GetMutablePlayerInfo();
            const float BeforeStamina = Profile.PilotStamina;
            const float BeforeLoad = Profile.PilotStimLoad;
            const bool bPack = Item == TEXT("stamina pack");
            Profile.PilotStamina = FMath::Min(100.f, BeforeStamina + (bPack ? 36.f : 24.f));
            Profile.PilotStimLoad = FMath::Min(4.f, BeforeLoad + (bPack ? .75f : 1.f));
            Sim::GetSim()->GetPlayerShip()->ApplyCargoInventoryToManifest();
            if (Players->SaveActivePlayerProgress())
                return true;

            Profile.PilotStamina = BeforeStamina;
            Profile.PilotStimLoad = BeforeLoad;
            return false;
        },
        [Weak](bool bSaved, const FText& Feedback, FGuid)
        {
            if (!Weak.IsValid())
                return;
            Weak->bStaminaAidPending = false;
            if (!bSaved)
                if (Sim* Simulation = Sim::GetSim())
                    if (Ship* Craft = Simulation->GetPlayerShip())
                        Craft->ApplyCargoInventoryToManifest();
            Weak->ShowOrionInteraction(bSaved ? INVTEXT("Stamina aid used") : Feedback);
        }, Reason);
    if (!Queued)
    {
        bStaminaAidPending = false;
        ShowOrionInteraction(Reason);
    }
    return Queued;
}
