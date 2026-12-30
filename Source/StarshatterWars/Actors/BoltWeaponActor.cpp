#include "BoltWeaponActor.h"
#include "AlphaBoltActor.h"
#include "DeltaBoltActor.h"
#include "ZolonBoltActor.h"
#include "PlasmaBoltActor.h"
#include "HeavyBoltActor.h"
#include "FighterBoltActor.h"
#include "LCABoltActor.h"
#include "BlockadeBoltActor.h"
#include "VulcanBoltActor.h"
#include "PhalanxBoltActor.h"
#include "VikingBoltActor.h"
#include "UrsaBoltActor.h"
#include "OrcaBoltActor.h"
#include "OrcaInvertedBoltActor.h"
#include "Orca2BoltActor.h"
#include "Orca2InvertedBoltActor.h"
#include "VanguardBoltActor.h"
#include "HeliconBoltActor.h"
#include "LightPDBBoltActor.h"
#include "Rail5BoltActor.h"
#include "Rail12BoltActor.h"
#include "Rail12InvertedBoltActor.h"
#include "Rail15BoltActor.h"
#include "Mag18BoltActor.h"
#include "AAABoltActor.h"
#include "QuadAAABoltActor.h"


#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "../System/BoltVisualPoolSubsystem.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Components/StaticMeshComponent.h"
#include "Components/MaterialBillboardComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

ABoltWeaponActor::ABoltWeaponActor()
{
    PrimaryActorTick.bCanEverTick = true;

    Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    SetRootComponent(Root);

    SetActorEnableCollision(false);
    ProjectileMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ProjectileMesh"));
    ProjectileMesh->SetupAttachment(Root);
    ProjectileMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ProjectileMesh->SetGenerateOverlapEvents(false);
    ProjectileMesh->SetCastShadow(false);
    ProjectileMesh->SetRelativeScale3D(FVector(0.04f)); // Compact energy core; BP may override.
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (Sphere.Succeeded()) ProjectileMesh->SetStaticMesh(Sphere.Object);

    PhotonGlow = CreateDefaultSubobject<UMaterialBillboardComponent>(TEXT("PhotonGlow"));
    PhotonGlow->SetupAttachment(Root);
    PhotonGlow->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    PhotonGlow->SetGenerateOverlapEvents(false);
    PhotonGlow->SetCastShadow(false);
    BoltWake = CreateDefaultSubobject<UMaterialBillboardComponent>(TEXT("BoltWake"));
    BoltWake->SetupAttachment(Root);
    BoltWake->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    BoltWake->SetCastShadow(false);
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> GlowAsset(
        TEXT("/Game/Models/Weapons/Bolt/Shared/M_BoltGlow.M_BoltGlow"));
    if (GlowAsset.Succeeded()) PhotonGlowMaterial = GlowAsset.Object;

    CoreFX = CreateDefaultSubobject<UNiagaraComponent>(TEXT("CoreFX"));
    CoreFX->SetupAttachment(Root);
    CoreFX->SetAutoActivate(false);
    CoreFX->SetRelativeRotation(FRotator(0.f, 180.f, 0.f));
    CoreFX->SetRelativeScale3D(FVector(0.01f));
    static ConstructorHelpers::FObjectFinder<UNiagaraSystem> Energy(
        TEXT("/Game/RocketThrusterExhaustFX/FX/NS_RocketExhaust_Energy.NS_RocketExhaust_Energy"));
    // Bind Niagara on instances in ApplyPresentationDefaults. Binding it here
    // makes cooked Blueprints depend on transient native curve templates.
    if (Energy.Succeeded()) CoreSystem = Energy.Object;

    TrailFX = CreateDefaultSubobject<UNiagaraComponent>(TEXT("TrailFX"));
    TrailFX->SetupAttachment(Root);
    TrailFX->SetAutoActivate(false);
    TrailFX->SetRelativeRotation(FRotator(0.f, 180.f, 0.f));
    TrailFX->SetRelativeScale3D(FVector(0.015f));
    static ConstructorHelpers::FObjectFinder<UNiagaraSystem> Exhaust(
        TEXT("/Game/RocketThrusterExhaustFX/FX/NS_RocketExhaust_Blue.NS_RocketExhaust_Blue"));
    if (Exhaust.Succeeded()) BoltSystem = Exhaust.Object;
}

ABoltWeaponActor* ABoltWeaponActor::SpawnBolt(UObject* WorldContextObject,
    TSubclassOf<ABoltWeaponActor> BoltClass,
    FVector Origin, FVector Direction, float Speed, float Life, AActor* OwnerActor)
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

    TSubclassOf<ABoltWeaponActor> ClassToSpawn = BoltClass
        ? BoltClass
        : TSubclassOf<ABoltWeaponActor>(ABoltWeaponActor::StaticClass());

    FActorSpawnParameters Params;
    Params.Owner = OwnerActor;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    const FRotator Rot = Direction.IsNearlyZero() ? FRotator::ZeroRotator : Direction.Rotation();
    ABoltWeaponActor* Bolt = World->SpawnActor<ABoltWeaponActor>(ClassToSpawn, Origin, Rot, Params);
    if (Bolt)
    {
        Bolt->Launch(Origin, Direction, Speed, Life);
    }
    return Bolt;
}

void ABoltWeaponActor::ApplyPresentationDefaults()
{
    if (ProjectileMesh && BoltMaterial) ProjectileMesh->SetMaterial(0, BoltMaterial);
    if (PhotonGlow && PhotonGlowMaterial)
    {
        if (!PhotonGlowMID || PhotonGlowMID->Parent != PhotonGlowMaterial)
            PhotonGlowMID = UMaterialInstanceDynamic::Create(PhotonGlowMaterial, this);
        PhotonGlowMID->SetVectorParameterValue(TEXT("BoltColor"), FMath::Lerp(BoltColor, FLinearColor::White, 0.35f));
        PhotonGlowMID->SetScalarParameterValue(TEXT("GlowIntensity"), FMath::Max(8.0f, GlowIntensity * 0.7f));
        TArray<FMaterialSpriteElement> Elements;
        FMaterialSpriteElement WorldHalo;
        WorldHalo.Material = PhotonGlowMID;
        WorldHalo.BaseSizeX = GlowWorldRadius * 0.42f * PresentationUnitsPerMeter;
        WorldHalo.BaseSizeY = WorldHalo.BaseSizeX;
        Elements.Add(WorldHalo);
        FMaterialSpriteElement ScreenHalo = WorldHalo;
        ScreenHalo.bSizeIsInScreenSpace = true;
        ScreenHalo.BaseSizeX = ScreenHalo.BaseSizeY = FMath::Max(0.006f, GlowScreenRadius * 0.75f);
        Elements.Add(ScreenHalo);
        PhotonGlow->SetElements(Elements);
        auto* WakeMaterial = Cast<UMaterialInstanceDynamic>(BoltWake->GetMaterial(0));
        if (!WakeMaterial) WakeMaterial = UMaterialInstanceDynamic::Create(PhotonGlowMaterial, BoltWake);
        FMaterialSpriteElement Wake;
        Wake.Material = WakeMaterial;
        Wake.BaseSizeX = GlowWorldRadius * 0.3f * PresentationUnitsPerMeter;
        Wake.BaseSizeY = Wake.BaseSizeX;
        BoltWake->SetElements({Wake});
        WakeMaterial->SetVectorParameterValue(TEXT("BoltColor"), BoltColor);
        WakeMaterial->SetScalarParameterValue(TEXT("GlowIntensity"), GlowIntensity * 0.24f);
        BoltWake->SetRelativeLocation(FVector(-GlowWorldRadius * 0.9f, 0, 0));
    }

    const TCHAR* Variant=BoltColor.G>BoltColor.R*1.2f && BoltColor.G>BoltColor.B*1.2f?TEXT("Green"):(BoltColor.R>BoltColor.B*1.3f?(BoltColor.G>BoltColor.R*.45f?TEXT("OrangeYellow"):TEXT("Red")):TEXT("Blue"));
    const auto* Pool = GetWorld() ? GetWorld()->GetSubsystem<UBoltVisualPoolSubsystem>() : nullptr;
    auto* Native = Pool ? Pool->FindBoltSystem(FName(Variant)) : nullptr;
    if (!Native) // Editor previews and construction before world begin play.
    {
        const FString NativePath = FString::Printf(TEXT("/Game/Effects/Weapons/NS_SSW_Bolt_%s.NS_SSW_Bolt_%s"), Variant, Variant);
        Native = LoadObject<UNiagaraSystem>(nullptr, *NativePath, nullptr, LOAD_NoWarn);
    }
    if (Native) CoreSystem = Native;
    if (CoreFX) CoreFX->SetAsset(CoreSystem);
    if (TrailFX) TrailFX->SetAsset(BoltSystem);
}

void ABoltWeaponActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    ApplyPresentationDefaults();
}

void ABoltWeaponActor::BeginPlay()
{
    Super::BeginPlay();
    ApplyPresentationDefaults();
    // Resolve while prewarming the pool rather than synchronously on first fire.
    if ((WeaponDefinitionName == TEXT("Phalanx Cannon") || WeaponDefinitionName == TEXT("Vanguard")) &&
        (!BoltMaterial || !BoltMaterial->IsA<UMaterialInstanceDynamic>() || BoltMaterial->GetOuter()!=this))
    {
        auto* Material = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/Materials/M_NavlightEmissive.M_NavlightEmissive"));
        if (Material) BoltMaterial = UMaterialInstanceDynamic::Create(Material,this);
    }
    // Blueprint authoring previews can show the bolt. A game-world bolt only
    // becomes luminous once Launch/BeginSimulationFlight starts a real shot.
    if (!bFlightVisualsActive) SetActorHiddenInGame(true);
}

void ABoltWeaponActor::Launch(FVector Origin, FVector Direction, float Speed, float Life)
{
    MoveDirection = Direction.GetSafeNormal();
    MoveSpeed = Speed;
    LifeRemaining = Life;
    bLaunched = true;
    SetActorLocation(Origin);
    if (!MoveDirection.IsNearlyZero())
    {
        SetActorRotation(MoveDirection.Rotation());
    }
    ApplyPresentationDefaults();
    ActivateVisuals();
}

void ABoltWeaponActor::BeginSimulationFlight(bool bDeltaBolt, double UnitsPerMeter)
{
    bLaunched = false;
    SetActorTickEnabled(false);
    SetLifeSpan(0.f);
    DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
    SetActorScale3D(GetActorScale3D() * (UnitsPerMeter / PresentationUnitsPerMeter));
    PresentationUnitsPerMeter = UnitsPerMeter;
    if (bDeltaBolt)
    {
        if (!PhotonGlowMaterial)
            PhotonGlowMaterial = LoadObject<UMaterialInterface>(nullptr,
                TEXT("/Game/Models/Weapons/Bolt/Shared/M_BoltGlow.M_BoltGlow"));
        if (PhotonGlowMaterial)
        {
            TArray<UStaticMeshComponent*> Meshes;
            GetComponents(Meshes);
            for (UStaticMeshComponent* Mesh : Meshes)
                Mesh->SetHiddenInGame(true);
            CoreSystem = nullptr;
            if (CoreFX) CoreFX->DeactivateImmediate();
            BoltColor = FLinearColor(0.8f, 0.9f, 1.0f);
        }
    }
    const bool Phalanx = WeaponDefinitionName == TEXT("Phalanx Cannon");
    const bool Defense = Phalanx || WeaponDefinitionName == TEXT("Vanguard");
    if (Defense)
    {
        BoltColor = Phalanx ? FLinearColor(.52f,.27f,1.f) : FLinearColor(.15f,1.f,.35f);
        GlowWorldRadius = Phalanx ? 20.f : 21.f;
    }
    ApplyPresentationDefaults();
    ActivateVisuals();
    if (Defense && ProjectileMesh)
    {
        // At 30 Hz these bolts travel 500-667 m between frames. A short luminous
        // streak behind the simulated tip remains visible between Niagara samples.
        if (PhotonGlow) PhotonGlow->SetHiddenInGame(false);
        auto* Glow = Cast<UMaterialInstanceDynamic>(BoltMaterial.Get());
        if (Glow && ProjectileMesh->GetStaticMesh())
        {
            Glow->SetVectorParameterValue(TEXT("GlowColor"),BoltColor);
            Glow->SetScalarParameterValue(TEXT("GlowIntensity"),17.f);
            ProjectileMesh->SetMaterial(0,Glow);
            const FVector Size = ProjectileMesh->GetStaticMesh()->GetBoundingBox().GetSize();
            const double Length = Phalanx ? 185. : 145.;
            if (Size.GetMin() > UE_SMALL_NUMBER)
            {
                ProjectileMesh->SetRelativeScale3D(FVector(Length,7.5,7.5) / Size);
                ProjectileMesh->SetRelativeLocation(FVector(-Length*.5,0.,0.));
                ProjectileMesh->SetHiddenInGame(false);
#if WITH_EDITOR
                if (FParse::Param(FCommandLine::Get(),TEXT("SSWOrionSalvo")))
                    UE_LOG(LogTemp,Display,TEXT("[SalvoBolt] %s length=%.1f units=%.2f"),*WeaponDefinitionName,Length,UnitsPerMeter);
#endif
            }
        }
    }
}

void ABoltWeaponActor::ActivateVisuals()
{
    bFlightVisualsActive=true;SetActorHiddenInGame(false);
    const bool Native=CoreSystem && CoreSystem->GetPathName().StartsWith(TEXT("/Game/Effects/Weapons/NS_SSW_Bolt_"));
    if(Native && CoreFX)
    {
        if(ProjectileMesh)ProjectileMesh->SetHiddenInGame(true);
        if(PhotonGlow)PhotonGlow->SetHiddenInGame(true);
        if(BoltWake)BoltWake->SetHiddenInGame(true);
        if(TrailFX)TrailFX->DeactivateImmediate();
        CoreFX->SetAsset(CoreSystem);CoreFX->SetRelativeRotation(FRotator(0,180,0));CoreFX->SetRelativeScale3D(FVector(FMath::Clamp(GlowWorldRadius*.8f,4.f,12.f)));
        CoreFX->SetVariableFloat(TEXT("User.Emissive_Boost"),FMath::Max(16.f,GlowIntensity*2));
        CoreFX->SetVariableLinearColor(TEXT("User.Color"),BoltColor);CoreFX->SetHiddenInGame(false);CoreFX->Activate(true);return;
    }
    // Missing cooked presentation assets must not make a simulated shot invisible.
    if(ProjectileMesh && PhotonGlowMID)ProjectileMesh->SetHiddenInGame(true);
    if(PhotonGlow)PhotonGlow->SetHiddenInGame(false);
    if(BoltWake)BoltWake->SetHiddenInGame(false);
}

void ABoltWeaponActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bLaunched) return;

    const FVector Step = MoveDirection * MoveSpeed * DeltaSeconds;
    AddActorWorldOffset(Step, false);

    LifeRemaining -= DeltaSeconds;
    if (LifeRemaining <= 0.0f)
    {
        Expire();
    }
}

void ABoltWeaponActor::Expire()
{
    OnBoltExpired(GetActorLocation());
    if (CoreFX) CoreFX->DeactivateImmediate();
    if (TrailFX)
    {
        TrailFX->DeactivateImmediate();
    }
    Destroy();
}

TSubclassOf<ABoltWeaponActor> ABoltWeaponActor::ClassForWeapon(const FString& WeaponName)
{
    if (WeaponName == TEXT("Alpha Cannon")) return AAlphaBoltActor::StaticClass();
    if (WeaponName == TEXT("Delta Cannon")) return ADeltaBoltActor::StaticClass();
    if (WeaponName == TEXT("Zolon Cannon")) return AZolonBoltActor::StaticClass();
    if (WeaponName == TEXT("Plasma Cannon")) return APlasmaBoltActor::StaticClass();
    if (WeaponName == TEXT("Heavy Cannon")) return AHeavyBoltActor::StaticClass();
    if (WeaponName == TEXT("Fighter Turret")) return AFighterBoltActor::StaticClass();
    if (WeaponName == TEXT("LCA Turret")) return ALCABoltActor::StaticClass();
    if (WeaponName == TEXT("Blockade Cannon")) return ABlockadeBoltActor::StaticClass();
    if (WeaponName == TEXT("Vulcan Cannon")) return AVulcanBoltActor::StaticClass();
    if (WeaponName == TEXT("Phalanx Cannon")) return APhalanxBoltActor::StaticClass();
    if (WeaponName == TEXT("Viking Cannon")) return AVikingBoltActor::StaticClass();
    if (WeaponName == TEXT("Ursa Cannon") || WeaponName == TEXT("GOD Pulse Cannon")) return AUrsaBoltActor::StaticClass();
    if (WeaponName == TEXT("Orca Cannon")) return AOrcaBoltActor::StaticClass();
    if (WeaponName == TEXT("Orca Inverted")) return AOrcaInvertedBoltActor::StaticClass();
    if (WeaponName == TEXT("Orca 2 Cannon")) return AOrca2BoltActor::StaticClass();
    if (WeaponName == TEXT("Orca 2 Inverted")) return AOrca2InvertedBoltActor::StaticClass();
    if (WeaponName == TEXT("Vanguard")) return AVanguardBoltActor::StaticClass();
    if (WeaponName == TEXT("Helicon")) return AHeliconBoltActor::StaticClass();
    if (WeaponName == TEXT("Light-PDB")) return ALightPDBBoltActor::StaticClass();
    if (WeaponName == TEXT("Rail-5")) return ARail5BoltActor::StaticClass();
    if (WeaponName == TEXT("Rail-12")) return ARail12BoltActor::StaticClass();
    if (WeaponName == TEXT("Rail-12 Inverted")) return ARail12InvertedBoltActor::StaticClass();
    if (WeaponName == TEXT("Rail-15")) return ARail15BoltActor::StaticClass();
    if (WeaponName == TEXT("Mag-18")) return AMag18BoltActor::StaticClass();
    if (WeaponName == TEXT("AAA Cannon")) return AAAABoltActor::StaticClass();
    if (WeaponName == TEXT("Quad AAA")) return AQuadAAABoltActor::StaticClass();
    return ABoltWeaponActor::StaticClass();
}

FString ABoltWeaponActor::BlueprintPathForWeapon(const FString& WeaponName)
{
    UClass* Native = ClassForWeapon(WeaponName).Get();
    if (Native == ABoltWeaponActor::StaticClass()) return FString();
    const FString BoltName = Native->GetName().LeftChop(5);
    const FString Folder = BoltName.LeftChop(4);
    return FString::Printf(TEXT("/Game/Models/Weapons/Bolt/%s/BP_%s.BP_%s_C"), *Folder, *BoltName, *BoltName);
}

TSubclassOf<ABoltWeaponActor> ABoltWeaponActor::BlueprintClassForWeapon(const FString& WeaponName)
{
    const FString Path = BlueprintPathForWeapon(WeaponName);
    if (!Path.IsEmpty())
        if (UClass* Blueprint = LoadClass<ABoltWeaponActor>(nullptr, *Path)) return Blueprint;
    return ClassForWeapon(WeaponName);
}
