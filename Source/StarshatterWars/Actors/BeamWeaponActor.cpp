#include "BeamWeaponActor.h"

#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "WeaponDesignRegistry.h"
#include "Misc/PackageName.h"
#include "XRayBeamActor.h"
#include "GammaBeamActor.h"
#include "GraserBeamActor.h"
#include "ZolonBeamActor.h"
#include "MiningBeamActor.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"
#include "Engine/World.h"
#include "Engine/Engine.h"

ABeamWeaponActor::ABeamWeaponActor()
{
    PrimaryActorTick.bCanEverTick = true;
    SetActorEnableCollision(false);

    Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    SetRootComponent(Root);

    BeamFX = CreateDefaultSubobject<UNiagaraComponent>(TEXT("BeamFX"));
    BeamFX->SetupAttachment(Root);
    BeamFX->SetAutoActivate(false);
    BeamFX->SetAutoDestroy(false);
    BeamFX->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    BeamCore = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BeamCore"));
    BeamCore->SetupAttachment(Root);
    BeamCore->SetAbsolute(true, true, true);
    BeamCore->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    BeamCore->SetGenerateOverlapEvents(false);
    BeamCore->SetCanEverAffectNavigation(false);
    BeamCore->SetCastShadow(false);
    BeamCore->bAffectDistanceFieldLighting = false;
    BeamCore->bVisibleInRayTracing = false;
    BeamCore->SetVisibility(false);

    if (!IsRunningDedicatedServer())
    {
        static ConstructorHelpers::FObjectFinder<UStaticMesh> CoreMesh(
            TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
        static ConstructorHelpers::FObjectFinder<UMaterialInterface> CoreAsset(
            TEXT("/Game/Models/Weapons/Beams/M_StarshatterBeamCore.M_StarshatterBeamCore"));
        BeamCore->SetStaticMesh(CoreMesh.Object);
        BeamCore->SetMaterial(0, CoreAsset.Object);
    }
}

ABeamWeaponActor* ABeamWeaponActor::SpawnBeam(UObject* WorldContextObject, TSubclassOf<ABeamWeaponActor> BeamClass,
    FVector Start, FVector End, AActor* OwnerActor, float UnitsPerMeter)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World && GEngine)
    {
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            if (UWorld* Candidate = Context.World())
            {
                if (Candidate->WorldType == EWorldType::Game || Candidate->WorldType == EWorldType::PIE)
                {
                    World = Candidate;
                    break;
                }
            }
        }
    }
    if (!World) return nullptr;

    TSubclassOf<ABeamWeaponActor> ClassToSpawn = BeamClass ? BeamClass : TSubclassOf<ABeamWeaponActor>(ABeamWeaponActor::StaticClass());
    FActorSpawnParameters Params;
    Params.Owner = OwnerActor;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    ABeamWeaponActor* Beam = World->SpawnActor<ABeamWeaponActor>(ClassToSpawn, Start, FRotator::ZeroRotator, Params);
    if (Beam)
    {
        Beam->PresentationUnitsPerMeter = FMath::IsFinite(UnitsPerMeter) && UnitsPerMeter > 0.0f ? UnitsPerMeter : 1.0f;
        Beam->SetActorScale3D(Beam->GetActorScale3D() * Beam->PresentationUnitsPerMeter);
        Beam->SetBeamPoints(Start, End);
        Beam->SetBeamActive(true);
    }
    return Beam;
}

void ABeamWeaponActor::BeginPlay()
{
    Super::BeginPlay();
    if (BeamSystem && BeamFX)
    {
        BeamFX->SetAsset(BeamSystem);
    }
    ApplyVisual();
}

void ABeamWeaponActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bSimulationControlled && LifeTime > 0.0f)
    {
        Age += DeltaSeconds;
        if (Age >= LifeTime)
        {
            Destroy();
        }
    }
}

void ABeamWeaponActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (BeamFX)
    {
        BeamFX->DeactivateImmediate();
    }
    Super::EndPlay(EndPlayReason);
}

void ABeamWeaponActor::SetBeamPoints(FVector Start, FVector End)
{
    const bool bPointsChanged = BeamStart != Start || BeamEnd != End;
    BeamStart = Start;
    BeamEnd = End;
    if (GetActorLocation() != Start) SetActorLocation(Start);
    ApplyVisual();
    if (bPointsChanged) OnBeamUpdated(Start, End, FVector::Distance(Start, End));
}

void ABeamWeaponActor::SetBeamActive(bool bActive)
{
    bBeamActive = bActive;
    UpdateCoreVisibility();
    if (BeamFX)
    {
        if (bActive && !BeamFX->IsActive()) BeamFX->Activate(true);
        else if(!bActive) BeamFX->Deactivate();
    }
    if (!bActive && bAutoDestroyOnDeactivate)
    {
        Destroy();
    }
}

void ABeamWeaponActor::SetBeamColor(FLinearColor Color)
{
    BeamColor = Color;
    ApplyVisual();
}

void ABeamWeaponActor::SetBeamWidth(float Width)
{
    BeamWidth = Width;
    ApplyVisual();
}

void ABeamWeaponActor::UpdateCoreVisibility()
{
    const bool bEmitting = FMath::Max3(BeamColor.R, BeamColor.G, BeamColor.B) > UE_SMALL_NUMBER;
    BeamCore->SetVisibility(bBeamActive && bEmitting && CoreMaterial != nullptr && !BeamStart.Equals(BeamEnd));
}

void ABeamWeaponActor::ApplyVisual()
{
    if (!BeamFX) return;

    const FVector LocalEnd=BeamFX->GetComponentTransform().InverseTransformPosition(BeamEnd);
    const bool bSystemChanged=!bVisualParametersInitialized || PresentedSystem.Get()!=BeamSystem.Get();
    const bool bEndpointChanged=bSystemChanged || PresentedLocalEnd!=LocalEnd;
    const bool bColorChanged=bSystemChanged || PresentedColor!=BeamColor;
    const bool bWidthChanged=bSystemChanged || PresentedWidth!=BeamWidth || PresentedReferenceWidth!=PackReferenceWidth;
    if(bSystemChanged)
    {
        if(BeamFX->GetAsset()!=BeamSystem.Get()) BeamFX->SetAsset(BeamSystem);
        PackVectorParameters=0;
        if(BeamSystem)
        {
            const TCHAR* Names[]={TEXT("User.beamEnd"),TEXT("User.color"),TEXT("User.colorDeco"),TEXT("User.colorDeco2"),TEXT("User.coreColor")};
            for(uint8 Index=0;Index<UE_ARRAY_COUNT(Names);++Index)
                if(BeamSystem->GetExposedParameters().GetParameterData(FNiagaraVariable(FNiagaraTypeDefinition::GetVec3Def(),FName(Names[Index]))))
                    PackVectorParameters|=uint8(1<<Index);
        }
        BeamFX->SetVariableVec3(TEXT("User.BeamStart"),FVector::ZeroVector);
    }
    if(bEndpointChanged)
    {
        if(PackVectorParameters & 1) BeamFX->SetVariableVec3(TEXT("User.beamEnd"),LocalEnd);
        BeamFX->SetVariableVec3(TEXT("User.BeamEnd"),LocalEnd);
        BeamFX->SetVariableFloat(TEXT("User.BeamLength"),FVector::Distance(BeamStart,BeamEnd) / PresentationUnitsPerMeter);
    }
    if(bColorChanged)
    {
        const FVector Tint(BeamColor.R,BeamColor.G,BeamColor.B);
        if(PackVectorParameters & 2) BeamFX->SetVariableVec3(TEXT("User.color"),Tint);
        BeamFX->SetVariableLinearColor(TEXT("User.BeamColor"),BeamColor);
        if (bTintNiagaraLayers || bSystemChanged)
        {
            const TCHAR* Decorative[]={TEXT("User.colorDeco"),TEXT("User.colorDeco2"),TEXT("User.coreColor")};
            for (uint8 Index=0; Index<UE_ARRAY_COUNT(Decorative); ++Index)
                if (PackVectorParameters & (1<<(Index+2)))
                    BeamFX->SetVariableVec3(FName(Decorative[Index]), bTintNiagaraLayers ? Tint : FVector(8,8,8));
        }
    }
    if(bWidthChanged)
    {
        if(BeamSystem) BeamFX->SetVariableFloat(TEXT("User.size"),BeamWidth/FMath::Max(.01f,PackReferenceWidth));
        BeamFX->SetVariableFloat(TEXT("User.BeamWidth"),BeamWidth);
    }
    // The opaque emissive core holds its shape under exposure changes while
    // Niagara supplies the colored halo. Mining keeps its original presentation.
    const bool bCombatBeam = ClassForWeapon(WeaponDefinitionName).Get() != StaticClass()
        && WeaponDefinitionName != TEXT("Mining Laser");
    if (bCombatBeam && BeamCore->GetStaticMesh() && BeamCore->GetMaterial(0))
    {
        const bool bCreatedCore = CoreMaterial == nullptr;
        if (bCreatedCore)
        {
            CoreMaterial = BeamCore->CreateDynamicMaterialInstance(0);
        }
        if (CoreMaterial && (bCreatedCore || bColorChanged))
        {
            const float Peak = FMath::Max3(BeamColor.R, BeamColor.G, BeamColor.B);
            const FLinearColor Emission = Peak > UE_SMALL_NUMBER
                ? FMath::Lerp(BeamColor / Peak, FLinearColor::White, 0.65f) * FMath::Min(Peak * 1.5f, 9.0f)
                : FLinearColor::Black;
            CoreMaterial->SetVectorParameterValue(TEXT("CoreEmission"), Emission);
            UpdateCoreVisibility();
        }
        if (bCreatedCore || bEndpointChanged || bWidthChanged || PresentedCoreStart != BeamStart)
        {
            const FVector Delta = BeamEnd - BeamStart;
            // The engine cylinder is 100 cm across and 100 cm along local Z.
            const double Diameter = BeamWidth * PresentationUnitsPerMeter * 0.22;
            BeamCore->SetWorldTransform(FTransform(
                FRotationMatrix::MakeFromZ(Delta.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector)).ToQuat(),
                BeamStart + Delta * 0.5,
                FVector(Diameter / 100.0, Diameter / 100.0, Delta.Length() / 100.0)));
            PresentedCoreStart = BeamStart;
            UpdateCoreVisibility();
        }
    }
    if(bEndpointChanged || bWidthChanged)
    {
        FBox Bounds(ForceInit);Bounds+=FVector::ZeroVector;Bounds+=LocalEnd;
        BeamFX->SetSystemFixedBounds(Bounds.ExpandBy(FMath::Max(500.0f,BeamWidth*20.0f)));
    }
#if WITH_DEV_AUTOMATION_TESTS
    if(bEndpointChanged || bWidthChanged || bColorChanged) ++VisualUpdateCount;
#endif
    PresentedSystem=BeamSystem;PresentedLocalEnd=LocalEnd;PresentedColor=BeamColor;
    PresentedWidth=BeamWidth;PresentedReferenceWidth=PackReferenceWidth;bVisualParametersInitialized=true;
    if(bBeamActive && BeamSystem && !BeamFX->IsActive())BeamFX->Activate(true);
}

void ABeamWeaponActor::OnConstruction(const FTransform& Transform)
{
 Super::OnConstruction(Transform);BeamFX->SetAsset(BeamSystem);
}
void ABeamWeaponActor::BeginPooledSimulationBeam(const FString& Name, const FVector& Start, const FVector& End, double UnitsPerMeter)
{
    PresentationUnitsPerMeter = FMath::IsFinite(UnitsPerMeter) && UnitsPerMeter > 0.0 ? UnitsPerMeter : 1.0;
    SetActorScale3D(GetActorScale3D() * PresentationUnitsPerMeter);
    Age = 0.0f;
    bVisualParametersInitialized = false;
    BeginSimulationBeam(Name);
    SetBeamPoints(Start, End);
    SetBeamActive(true);
}

void ABeamWeaponActor::BeginSimulationBeam(const FString& Name)
{
 bSimulationControlled=true;SetActorTickEnabled(false);WeaponDefinitionName=Name;
 if(const auto* Row=WeaponDesignRegistry::Find(Name))BeamWidth=FMath::Max(.1f,Row->Width);
 ApplyVisual();
}
void ABeamWeaponActor::SetPresentationClock(bool bPaused,float Dilation)
{
 BeamFX->SetPaused(bPaused);BeamFX->SetCustomTimeDilation(Dilation);
}
TSubclassOf<ABeamWeaponActor> ABeamWeaponActor::ClassForWeapon(const FString& Name)
{
 if(Name==TEXT("Mining Laser"))return AMiningBeamActor::StaticClass();
 if(Name==TEXT("XRay Laser"))return AXRayBeamActor::StaticClass();
 if(Name==TEXT("Gamma Laser"))return AGammaBeamActor::StaticClass();
 if(Name==TEXT("Graser Turret") || Name==TEXT("GOD Heavy Beam"))return AGraserBeamActor::StaticClass();
 if(Name==TEXT("Zolon Laser"))return AZolonBeamActor::StaticClass();
 return StaticClass();
}
FString ABeamWeaponActor::BlueprintPathForWeapon(const FString& Name)
{
 if(Name==TEXT("XRay Laser"))return TEXT("/Game/Models/Weapons/Beams/XRay/BP_XRayBeam.BP_XRayBeam_C");
 if(Name==TEXT("Gamma Laser"))return TEXT("/Game/Models/Weapons/Beams/Gamma/BP_GammaBeam.BP_GammaBeam_C");
 if(Name==TEXT("Graser Turret") || Name==TEXT("GOD Heavy Beam"))return TEXT("/Game/Models/Weapons/Beams/Graser/BP_GraserBeam.BP_GraserBeam_C");
 if(Name==TEXT("Zolon Laser"))return TEXT("/Game/Models/Weapons/Beams/Zolon/BP_ZolonBeam.BP_ZolonBeam_C");
 return FString();
}
TSubclassOf<ABeamWeaponActor> ABeamWeaponActor::BlueprintClassForWeapon(const FString& Name)
{
 const FString P=BlueprintPathForWeapon(Name);
 if(!P.IsEmpty() && FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(P)))
  if(UClass* C=LoadClass<ABeamWeaponActor>(nullptr,*P))return C;
 return ClassForWeapon(Name);
}
