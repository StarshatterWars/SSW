#include "OrionCabinControl.h"

#include "Components/SceneComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

AOrionCabinControl::AOrionCabinControl()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Fixture")));
    Water = CreateDefaultSubobject<UNiagaraComponent>(TEXT("Water"));
    Water->SetupAttachment(GetRootComponent());
    Water->SetAbsolute(false, false, true);
    Water->SetAutoActivate(false);
    static ConstructorHelpers::FObjectFinder<UNiagaraSystem> Spray(TEXT(
        "/Game/Models/Orion/LaunchBay/Briefing/NS_OrionFixtureWater.NS_OrionFixtureWater"));
    Water->SetAsset(Spray.Object);
    static ConstructorHelpers::FObjectFinder<USoundBase> Flush(TEXT(
        "/Game/Models/Orion/LaunchBay/Briefing/S_OrionHeadFlush.S_OrionHeadFlush"));
    FlushSound = Flush.Object;
    static ConstructorHelpers::FObjectFinder<USoundBase> Start(TEXT(
        "/Game/VattalusAssets/Common/SoundEffects/S_ShowerOn_Cue.S_ShowerOn_Cue"));
    static ConstructorHelpers::FObjectFinder<USoundBase> Stop(TEXT(
        "/Game/VattalusAssets/Common/SoundEffects/S_ShowerOff_Cue.S_ShowerOff_Cue"));
    WaterOn = Start.Object;
    WaterOff = Stop.Object;

    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Lit(TEXT(
        "/Game/Models/Orion/LaunchBay/Briefing/M_BriefingWallIndicator.M_BriefingWallIndicator"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Unlit(TEXT(
        "/Game/Models/Orion/LaunchBay/Briefing/M_BriefingWallVent.M_BriefingWallVent"));
    LightOn = Lit.Object;
    LightOff = Unlit.Object;
    SwitchButton = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("LightSwitch"));
    SwitchButton->SetupAttachment(GetRootComponent());
    SwitchButton->SetStaticMesh(Cube.Object);
    SwitchButton->SetRelativeScale3D(FVector(.16, .035, .105));
    SwitchButton->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SwitchButton->SetCanEverAffectNavigation(false);
    SwitchButton->SetVisibility(false);
    SwitchLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("LightSwitchLabel"));
    SwitchLabel->SetupAttachment(GetRootComponent());
    SwitchLabel->SetRelativeLocation(FVector(0, 2, 0));
    SwitchLabel->SetRelativeRotation(FRotator(0, 90, 0));
    SwitchLabel->SetHorizontalAlignment(EHTA_Center);
    SwitchLabel->SetVerticalAlignment(EVRTA_TextCenter);
    SwitchLabel->SetWorldSize(1.8f);
    SwitchLabel->SetText(INVTEXT("LIGHTS"));
    SwitchLabel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SwitchLabel->SetVisibility(false);
}

void AOrionCabinControl::Configure(EOrionCabinControl InFixture)
{
    Fixture = InFixture;
    const bool bShower = Fixture == EOrionCabinControl::Shower;
    Water->SetRelativeLocation(FVector(0, 0, bShower ? 90.0 : 9.0));
    Water->SetRelativeRotation(FRotator(180, 0, 0));
    Water->SetWorldScale3D(bShower ? FVector(.12, .12, .65) : FVector(.025, .025, .14));
}

void AOrionCabinControl::ConfigureLights(const TArray<UStaticMeshComponent*>& Fixtures,
    const TArray<TObjectPtr<UPointLightComponent>>& RoomLights)
{
    Fixture = EOrionCabinControl::Lights;
    CabinPointLights = RoomLights;
    for (UStaticMeshComponent* Part : Fixtures)
        CabinLights.Add(Part);
    SwitchButton->SetMaterial(0, LightOn);
    SwitchButton->SetVisibility(true);
    SwitchLabel->SetVisibility(true);
}

bool AOrionCabinControl::CanUse(const ACharacter& Character, double& DistanceSquared) const
{
    const FVector Eye = Character.GetPawnViewLocation();
    const FVector Delta = GetActorLocation() - Eye;
    DistanceSquared = Delta.SizeSquared();
    if (DistanceSquared > FMath::Square(145.0) ||
        FVector::DotProduct(Character.GetControlRotation().Vector(), Delta.GetSafeNormal()) < .65)
        return false;

    FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionCabinControl), true, &Character);
    FHitResult Hit;
    return !GetWorld()->LineTraceSingleByChannel(Hit, Eye, GetActorLocation(), ECC_Visibility, Query)
        || (Hit.GetActor() == GetOwner() && FVector::DistSquared(Hit.Location, GetActorLocation()) < FMath::Square(28.0));
}

void AOrionCabinControl::Use()
{
    if (Fixture == EOrionCabinControl::Lights)
    {
        bLightsOn = !bLightsOn;
        for (UPointLightComponent* Light : CabinPointLights)
            if (IsValid(Light))
                Light->SetVisibility(bLightsOn);
        UMaterialInterface* Lens = bLightsOn ? LightOn.Get() : LightOff.Get();
        if (Lens)
        {
            SwitchButton->SetMaterial(0, Lens);
            for (UStaticMeshComponent* Part : CabinLights)
                if (IsValid(Part))
                    Part->SetMaterial(Part->GetMaterialIndex(TEXT("Indicator")), Lens);
        }
        return;
    }
    if (Fixture == EOrionCabinControl::Toilet)
    {
        if (!GetWorldTimerManager().IsTimerActive(StopTimer) && FlushSound)
        {
            UGameplayStatics::PlaySoundAtLocation(this, FlushSound, GetActorLocation(), .7f);
            GetWorldTimerManager().SetTimer(StopTimer, this, &AOrionCabinControl::StopWater, 3.45f);
        }
        return;
    }
    if (bWaterRunning)
    {
        StopWater();
        return;
    }

    bWaterRunning = true;
    Water->Activate(true);
    if (WaterOn)
        UGameplayStatics::PlaySoundAtLocation(this, WaterOn, GetActorLocation(), .5f);
    GetWorldTimerManager().SetTimer(StopTimer, this, &AOrionCabinControl::StopWater, 30.f);
}

void AOrionCabinControl::StopWater()
{
    GetWorldTimerManager().ClearTimer(StopTimer);
    if (!bWaterRunning)
        return;
    bWaterRunning = false;
    Water->Deactivate();
    if (WaterOff)
        UGameplayStatics::PlaySoundAtLocation(this, WaterOff, GetActorLocation(), .5f);
}
