#include "ZodiacShipActor.h"
#include "Animation/AnimSequence.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/ChildActorComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/World.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NpcPilotCharacter.h"
#include "OrionPilotWardrobeComponent.h"
#include "OrionSortieBoard.h"
#include "Misc/App.h"
#include "Widgets/Images/SImage.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
namespace
{
    const FVector RampHinge(0., -247., -6.6);
    const FVector SeatPivot(0., 146., 0.);
    const FVector CinematicPilotSeat(-11., 146., 0.);
    const FVector CinematicSecondSeat(11., 126., 0.);
    constexpr double RampTravel = 37.;
    constexpr double RampLength = 77.;
    constexpr double RampMaxSlope = 43.;
    constexpr float RunningLightIntensity = .035f;
    constexpr float RunningLightRadius = .12f;

    UStaticMesh* LoadZodiacCabinAsset(const TCHAR* Name)
    {
        return LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Models/Zodiac/Interior/%s.%s"), Name, Name),
            nullptr, LOAD_NoWarn | LOAD_Quiet);
    }
    constexpr double ZodiacLegacyHullScale = 0.45;
    constexpr double ZodiacCarrierHullScale = ZodiacLegacyHullScale * SSWFighterScale::LegacyToCarrier;
    constexpr float ZodiacCarrierCockpitScale = 0.02f * SSWFighterScale::LegacyToCarrier;

    bool FitZodiacFlightArmor(ANpcPilotCharacter& Pilot)
    {
        const TInlineComponentArray<USkeletalMeshComponent*> Parts(&Pilot);
        const auto* Body = Parts.FindByPredicate([](const USkeletalMeshComponent* Part)
        {
            return Part->GetFName() == TEXT("Body") && Part->GetSkeletalMeshAsset();
        });
        if (!Body)
            return false;

        const auto* Original = Parts.FindByPredicate([Body](const USkeletalMeshComponent* Part)
        {
            const USkeletalMesh* Mesh = Part->GetSkeletalMeshAsset();
            return Mesh && Part->LeaderPoseComponent.Get() == *Body && Mesh->GetName().EndsWith(TEXT("_Outfits"));
        });
        if (!Original)
            return false;

        static const TSoftObjectPtr<USkeletalMesh> Armor(FSoftObjectPath(
            TEXT("/Game/OrionWardrobe/Equipment/SKM_OrionFlightArmorBody.SKM_OrionFlightArmorBody")));
        static const TSoftObjectPtr<USkeletalMesh> Boots(FSoftObjectPath(
            TEXT("/Game/OrionWardrobe/Equipment/SKM_OrionFlightBoots.SKM_OrionFlightBoots")));
        USkeletalMesh* ArmorMesh = Armor.LoadSynchronous();
        USkeletalMesh* BootMesh = Boots.LoadSynchronous();
        if (!ArmorMesh || !BootMesh)
            return false;

        auto* Wardrobe = NewObject<UOrionPilotWardrobeComponent>(&Pilot);
        Wardrobe->RegisterComponent();
        Wardrobe->BindPoseSource(*Body);
        if (!Wardrobe->SetGarment(EOrionPilotGarment::FlightArmor, ArmorMesh) ||
            !Wardrobe->SetGarment(EOrionPilotGarment::Boots, BootMesh))
        {
            Wardrobe->DestroyComponent();
            return false;
        }

        (*Original)->SetVisibility(false);
        return true;
    }
}

AZodiacShipActor::AZodiacShipActor()
{
    NavLightIntensityMultiplier = RunningLightIntensity;
    NavLightRadiusMultiplier = RunningLightRadius;
    SetActorScale3D(FVector(ZodiacCarrierHullScale));

    ApplyAuthoredAttachmentDefaults();
    InitializeNativeAuthoredAttachments(TEXT("Zodiac"));
    bUseAuthoredCockpitMount=true;
    FalconCockpitVisualOffset=FVector::ZeroVector;
    InitializeNativeFighterAttachments(TEXT("FalconPit"), ZodiacCarrierCockpitScale, FVector(145.000000f, 0.000000f, 22.000000f), {
        FFighterLandingGearDefinition(TEXT("ZGearRight"), FVector(-10.000000f, 44.000000f, -25.000000f), FVector(-10.000000f, 74.000000f, -60.000000f)),
        FFighterLandingGearDefinition(TEXT("ZGearLeft"), FVector(-10.000000f, -44.000000f, -25.000000f), FVector(-10.000000f, -74.000000f, -60.000000f)),
        FFighterLandingGearDefinition(TEXT("ZGearRight"), FVector(-128.000000f, 44.000000f, -25.000000f), FVector(-128.000000f, 74.000000f, -60.000000f)),
        FFighterLandingGearDefinition(TEXT("ZGearLeft"), FVector(-128.000000f, -44.000000f, -25.000000f), FVector(-128.000000f, -74.000000f, -60.000000f)),
    });

    auto SetUpMesh = [this](UStaticMeshComponent* Component, USceneComponent* Parent, FVector Location)
    {
        Component->SetupAttachment(Parent);
        Component->SetRelativeLocation(Location);
        Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Component->SetCanEverAffectNavigation(false);
        Component->SetMobility(EComponentMobility::Movable);
    };
    RearRamp = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("RearRamp"));
    SetUpMesh(RearRamp, HullMesh, RampHinge);
    RampExtension = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("RampExtension"));
    SetUpMesh(RampExtension, RearRamp, FVector(0., .8, -2.5));
    SwivelSeat = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SwivelSeat"));
    SetUpMesh(SwivelSeat, Cockpit, SeatPivot);
    PressureLiner = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PressureLiner"));
    SetUpMesh(PressureLiner, Cockpit, FVector::ZeroVector);
    CabinMissionFit = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CabinMissionFit"));
    SetUpMesh(CabinMissionFit, Cockpit, FVector::ZeroVector);

    auto AddFloor = [this](FName Name, USceneComponent* Parent, FVector Center, FVector Extent)
    {
        UBoxComponent* Floor = CreateDefaultSubobject<UBoxComponent>(Name);
        Floor->SetupAttachment(Parent);
        Floor->SetRelativeLocation(Center);
        Floor->InitBoxExtent(Extent);
        Floor->SetCollisionProfileName(TEXT("BlockAllDynamic"));
        Floor->SetCollisionResponseToAllChannels(ECR_Ignore);
        Floor->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        Floor->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        Floor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Floor->SetGenerateOverlapEvents(false);
        Floor->SetCanEverAffectNavigation(false);
        return Floor;
    };
    RampFloor = AddFloor(TEXT("RampFloor"), RearRamp, FVector(0., 1., 20.25), FVector(21.5, 1., 20.25));
    ExtensionFloor = AddFloor(TEXT("ExtensionFloor"), RampExtension, FVector(0., 1.8, 19.5), FVector(20.3, 1., 21.5));
    RampBarrier = AddFloor(TEXT("RampBarrier"), HullMesh, FVector(0., -245., 11.), FVector(22., 2., 18.));
    CabinFloors.Add(AddFloor(TEXT("FlightDeckFloor"), HullMesh, FVector(0., 145.5, -13.), FVector(22., 48.5, 1.85)));
    CabinFloors.Add(AddFloor(TEXT("PassengerDeckFloor"), HullMesh, FVector(0., -51.75, -13.), FVector(39., 148.75, 2.)));
    auto* Threshold = AddFloor(TEXT("ThresholdFloor"), HullMesh, FVector(0., -200.6, -10.5), FVector(21.5, 12., 1.35));
    Threshold->SetRelativeRotation(FRotator(0., 0., -11.));
    CabinFloors.Add(Threshold);
    CabinFloors.Add(AddFloor(TEXT("VestibuleFloor"), HullMesh, FVector(0., -224., -8.2), FVector(24., 23.5, 1.6)));
    CabinFloors.Add(AddFloor(TEXT("PortCabinWall"), HullMesh, FVector(-42., -43., 13.), FVector(2., 150., 24.)));
    CabinFloors.Add(AddFloor(TEXT("StarboardCabinWall"), HullMesh, FVector(42., -43., 13.), FVector(2., 150., 24.)));

    BoardingLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("BoardingLight"));
    BoardingLight->SetupAttachment(HullMesh);
    BoardingLight->SetRelativeLocation(FVector(0., -232., 25.));
    BoardingLight->SetIntensity(0.f);
    BoardingLight->SetAttenuationRadius(500.f);
    BoardingLight->SetCastShadows(false);
    BoardingLight->SetVisibility(false);

    CinematicCopilotSeat = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CopilotSeat"));
    SetUpMesh(CinematicCopilotSeat, Cockpit, CinematicSecondSeat);
    CinematicCopilotSeat->SetVisibility(false);

    FlightDeckLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("FlightDeckLight"));
    FlightDeckLight->SetupAttachment(Cockpit);
    FlightDeckLight->SetRelativeLocation(FVector(0., 105., 43.));
    FlightDeckLight->SetIntensityUnits(ELightUnits::Unitless);
    FlightDeckLight->SetUseInverseSquaredFalloff(false);
    FlightDeckLight->SetIntensity(2.8f);
    FlightDeckLight->SetLightFalloffExponent(2.f);
    FlightDeckLight->SetLightColor(FLinearColor(.66f, .79f, 1.0f));
    FlightDeckLight->SetCastShadows(false);
    FlightDeckLight->SetVisibility(false);

    ForwardViewCamera = CreateDefaultSubobject<USceneCaptureComponent2D>(TEXT("ForwardViewCamera"));
    ForwardViewCamera->SetupAttachment(HullMesh);
    ForwardViewCamera->SetRelativeLocation(FVector(0., 285., 17.));
    ForwardViewCamera->SetRelativeRotation(FRotator(0., 90., 0.));
    ForwardViewCamera->FOVAngle = 66.f;
    ForwardViewCamera->bCaptureEveryFrame = false;
    ForwardViewCamera->bCaptureOnMovement = false;
    ForwardViewCamera->CaptureSource = SCS_FinalColorLDR;

}

void AZodiacShipActor::ApplyAuthoredAttachmentDefaults()
{
    WeaponMountPointDefs.Reset();
    TurretBasePointDefs.Reset();
    { FShipPointDef Point; Point.PointName = TEXT("Main Cannon");
      Point.LocalOffset = FVector(110.000000f, 0.000000f, -10.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("Turret");
      Point.LocalOffset = FVector(-189.000000f, 0.000000f, 74.000000f);
      Point.LocalRotation = FRotator(0.000000f, 180.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("Turret_Base");
      Point.LocalOffset = FVector(-189.000000f, 0.000000f, 74.000000f);
      Point.LocalRotation = FRotator(0.000000f, 180.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    SyncShipAttachmentCounts();
}

void AZodiacShipActor::OnConstruction(const FTransform& Transform)
{
    NavLightIntensityMultiplier = FMath::Min(NavLightIntensityMultiplier, RunningLightIntensity);
    NavLightRadiusMultiplier = FMath::Min(NavLightRadiusMultiplier, RunningLightRadius);
    if (GetActorScale3D().Equals(FVector(ZodiacLegacyHullScale), 0.0001))
        SetActorScale3D(FVector(ZodiacCarrierHullScale));
    if (FMath::IsNearlyEqual(AuthoredCockpitScale, 0.02f))
        AuthoredCockpitScale = ZodiacCarrierCockpitScale;
    // Migrate saved Zodiac BP defaults that explicitly serialized the old missing cockpit.
    bUseAuthoredCockpitMount=true;
    if(AuthoredCockpitModel.IsEmpty()){AuthoredCockpitModel=TEXT("FalconPit");AuthoredCockpitScale=ZodiacCarrierCockpitScale;}
    if(FighterCockpitRoot && (FighterCockpitRoot->GetRelativeLocation().IsNearlyZero() || FighterCockpitRoot->GetRelativeLocation().Equals(FVector(8,0,145))))
        FighterCockpitRoot->SetRelativeLocation(FVector(145,0,8));
    static const TSoftObjectPtr<UStaticMesh> TerellianCabin(FSoftObjectPath(
        TEXT("/Game/Models/Zodiac/Interior/SM_ZodiacTerellianCabin.SM_ZodiacTerellianCabin")));
    UStaticMesh* CabinMesh = TerellianCabin.LoadSynchronous();
    if (CabinMesh && CockpitComponent)
    {
        AuthoredCockpitModel = TEXT("ZodiacPit");
        CockpitComponent->SetChildActorClass(nullptr);
    }
    Super::OnConstruction(Transform);
    if (CabinMesh && HullMesh && FighterCockpitRoot && CockpitComponent && Cockpit)
    {
        // Cabin vertices are authored in the same local frame as SM_Zodiac.
        CockpitComponent->SetRelativeTransform(HullMesh->GetComponentTransform().GetRelativeTransform(
            FighterCockpitRoot->GetComponentTransform()));
        Cockpit->SetRelativeTransform(FTransform::Identity);
        Cockpit->SetStaticMesh(CabinMesh);
        PressureLiner->SetStaticMesh(LoadZodiacCabinAsset(TEXT("SM_ZodiacPressureLiner")));
        SwivelSeat->SetStaticMesh(LoadZodiacCabinAsset(TEXT("SM_ZodiacSwivelSeat")));
        UStaticMesh* BoardingHull = LoadZodiacCabinAsset(TEXT("SM_ZodiacBoardingHull"));
        if (BoardingHull && HullMesh->GetStaticMesh() &&
            (HullMesh->GetStaticMesh()->GetFName() == TEXT("SM_Zodiac") || HullMesh->GetStaticMesh() == BoardingHull))
        {
            UStaticMesh* RampMesh = LoadZodiacCabinAsset(TEXT("SM_ZodiacRearRamp"));
            UStaticMesh* ExtensionMesh = LoadZodiacCabinAsset(TEXT("SM_ZodiacRampExtension"));
            if (RampMesh && ExtensionMesh)
            {
                HullMesh->SetStaticMesh(BoardingHull);
                HullSkinSlotAliases.FindOrAdd(TEXT("Main"), TEXT("Main_003"));
                RearRamp->SetStaticMesh(RampMesh);
                RampExtension->SetStaticMesh(ExtensionMesh);
            }
        }
    }
    if (!GetRuntimeShip())
    {
        ApplyCabinFit(PreviewCabinFit);
        ApplyRoleLivery(PreviewCabinFit);
        RampProgress = bPreviewRearRampOpen ? 1.f : 0.f;
        SeatProgress = bPreviewRearRampOpen ? 0.f : 1.f;
    }
    UpdateCabinMechanisms();
}

void AZodiacShipActor::BindRuntimeShip(Ship* InShip)
{
    const bool bChangedShip = GetRuntimeShip() != InShip;
    EZodiacCabinFit Fit = PreviewCabinFit;
    if (bChangedShip)
    {
        const ShipDesign* Design = InShip ? InShip->Design() : nullptr;
        if (Design)
        {
            Fit = EZodiacCabinFit::LCA;
            if (FCStringAnsi::Stricmp(Design->name, "ZodiacSWACS") == 0)
                Fit = EZodiacCabinFit::SWACS;
            else if (FCStringAnsi::Stricmp(Design->name, "ZodiacAmbulance") == 0)
                Fit = EZodiacCabinFit::Ambulance;
            else if (FCStringAnsi::Stricmp(Design->name, "Prospector") == 0)
                Fit = EZodiacCabinFit::Mining;
            else if (FCStringAnsi::Stricmp(Design->name, "ZodiacCargo") == 0)
                Fit = EZodiacCabinFit::Cargo;
        }
        ApplyCabinFit(Fit);
        bRampRequestedOpen = false;
        bSeatFacingFlight = true;
        RampProgress = 0.f;
        SeatProgress = 1.f;
    }
    Super::BindRuntimeShip(InShip);
    if (bChangedShip)
        ApplyRoleLivery(Fit);
    UpdateCabinMechanisms();
}

bool AZodiacShipActor::ShouldFitMainEnginePortsToHull() const
{
    // A projection through the rear boarding aperture can hit the ramp sill.
    const UStaticMesh* Mesh = HullMesh ? HullMesh->GetStaticMesh() : nullptr;
    return !Mesh || Mesh->GetFName() != TEXT("SM_ZodiacBoardingHull");
}

void AZodiacShipActor::ApplyRoleLivery(EZodiacCabinFit Fit)
{
    if (!HullMesh || (Fit == EZodiacCabinFit::LCA && !RoleLivery))
        return;

    const int32 Slot = HullMesh->GetMaterialIndex(TEXT("Main"));
    if (Slot == INDEX_NONE)
        return;
    if (!RoleLivery || HullMesh->GetMaterial(Slot) != RoleLivery)
        RoleLivery = HullMesh->CreateDynamicMaterialInstance(Slot);
    if (!RoleLivery)
        return;

    FLinearColor Paint(.012f, .047f, .136f);
    switch (Fit)
    {
    case EZodiacCabinFit::Ambulance: Paint = FLinearColor(.42f, .014f, .025f); break;
    case EZodiacCabinFit::Mining: Paint = FLinearColor(.175f, .073f, .029f); break;
    case EZodiacCabinFit::SWACS: Paint = FLinearColor(.011f, .21f, .205f); break;
    case EZodiacCabinFit::Cargo: Paint = FLinearColor(.040f, .040f, .040f); break;
    default: break;
    }
    RoleLivery->SetVectorParameterValue(TEXT("LiveryTint"), Paint);
    RoleLivery->SetScalarParameterValue(TEXT("LiveryAccentStrength"), Fit == EZodiacCabinFit::Mining ? 1.f : 0.f);
}

void AZodiacShipActor::ApplyCabinFit(EZodiacCabinFit Fit)
{
    const TCHAR* Mesh = TEXT("SM_ZodiacLCATroopFit");
    if (Fit == EZodiacCabinFit::SWACS)
        Mesh = TEXT("SM_ZodiacSWACSFit");
    else if (Fit == EZodiacCabinFit::Ambulance)
        Mesh = TEXT("SM_ZodiacAmbulanceFit");
    // The shared cabin supplies the cargo deck. The passenger bench kit is removable.
    CabinMissionFit->SetStaticMesh(Fit == EZodiacCabinFit::Cargo ? nullptr : LoadZodiacCabinAsset(Mesh));
}

bool AZodiacShipActor::HasRearBoarding() const
{
    return RearRamp->GetStaticMesh() && RampExtension->GetStaticMesh() && SwivelSeat->GetStaticMesh()
        && !bNetworkChaseView;
}

void AZodiacShipActor::ConfigureInspectionBerth()
{
    bInspectionBerth = true;
    PreviewGearDeployment = 1.f;
    Tags.AddUnique(TEXT("OrionZodiacInspection"));
}

bool AZodiacShipActor::CanOperateRearRamp() const
{
    const Ship* Runtime = GetRuntimeShip();
    return HasRearBoarding() && (Runtime
        ? Runtime->GetDock() && Runtime->GetFlightPhase() < EOPSMode::LOCKED
        : bInspectionBerth);
}

bool AZodiacShipActor::RequestRearRamp(bool bOpen)
{
    if (!CanOperateRearRamp())
        return false;
    if (bOpen && !bRampRequestedOpen && RampProgress <= 0.f)
    {
        RampPitch = ResolveRampPitch();
        if (RampPitch < 90.)
            return false;
        SetSwivelFacingFlight(false);
    }
    bRampRequestedOpen = bOpen;
    return true;
}

double AZodiacShipActor::ResolveRampPitch() const
{
    // Project the ramp onto fixed deck geometry before deploying. Two traces
    // account for the shorter footprint as the ramp pitches down.
    const FTransform Frame = HullMesh->GetComponentTransform();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ZodiacRampDeck), false, this);
    double Run = RampLength;
    double Down = 0.;
    for (int32 Sample = 0; Sample < 2; ++Sample)
    {
        const FVector DeckProbe = RampHinge - FVector(0., Run, 0.);
        FHitResult Hit;
        if (!GetWorld()->LineTraceSingleByChannel(Hit, Frame.TransformPosition(DeckProbe + FVector(0., 0., 4.)),
            Frame.TransformPosition(DeckProbe - FVector(0., 0., RampLength)), ECC_Pawn, Query)
            || FVector::DotProduct(Hit.ImpactNormal, HullMesh->GetUpVector()) < .8)
            return 0.;
        Down = RampHinge.Z - Frame.InverseTransformPosition(Hit.ImpactPoint).Z;
        if (Down < -2. || Down > RampLength * FMath::Sin(FMath::DegreesToRadians(RampMaxSlope)))
            return 0.;
        Run = FMath::Sqrt(FMath::Square(RampLength) - FMath::Square(Down));
    }
    return 90. + FMath::RadiansToDegrees(FMath::Asin(FMath::Max(0., Down) / RampLength));
}

FVector AZodiacShipActor::GetRearRampApproach() const
{
    return HullMesh->GetComponentTransform().TransformPosition(RampHinge -
        FVector(0., 65., FMath::Max(0., -RampLength * FMath::Cos(FMath::DegreesToRadians(RampPitch)))));
}

FTransform AZodiacShipActor::GetPilotSeatAnchor() const
{
    const FTransform Transform = SwivelSeat->GetComponentTransform();
    const FQuat Facing = Transform.GetRotation() * FQuat(FVector::UpVector, UE_HALF_PI);
    const FVector Cushion = Transform.TransformPosition(FVector(0., 0., 1.75));
    return FTransform(Facing, Cushion - Transform.GetRotation().GetUpVector() * 47.);
}

FTransform AZodiacShipActor::GetCinematicFlightDeckView() const
{
    const FTransform LocalView(FRotator(-3., 90., 0.), FVector(0., 65., 28.));
    return LocalView * Cockpit->GetComponentTransform();
}

bool AZodiacShipActor::SetCinematicFlightDeck(bool bEnabled)
{
    if (bEnabled == bCinematicFlightDeck) return bCinematicFlightDeck;
    if (!bEnabled)
    {
        for (ANpcPilotCharacter* Pilot : CinematicCrew)
            if (IsValid(Pilot)) Pilot->Destroy();
        CinematicCrew.Reset();
        ForwardViewCamera->TextureTarget = nullptr;
        ForwardViewCamera->HiddenActors.Reset();
        if (ForwardViewMonitor)
        {
            ForwardViewMonitor->DestroyComponent();
            ForwardViewMonitor = nullptr;
        }
        bCinematicFlightDeck = false;
        SwivelSeat->SetRelativeLocation(SeatPivot);
        UpdateCabinMechanisms();
        return false;
    }

    UWorld* World = GetWorld();
    UStaticMesh* SeatMesh = SwivelSeat->GetStaticMesh();
    if (!World || !SeatMesh || !Cockpit->GetStaticMesh() || !FApp::CanEverRender()) return false;
    static const TSoftObjectPtr<UAnimSequence> Seated(FSoftObjectPath(
        TEXT("/Game/OrionWardrobe/Animation/MH_MM_Orion_SittingTalking.MH_MM_Orion_SittingTalking")));
    UAnimSequence* Animation = Seated.LoadSynchronous();
    const FName CrewCallsigns[] = {TEXT("Harbor"), TEXT("Aster")};
    const FVector Seats[] = {CinematicPilotSeat, CinematicSecondSeat};
    if (!Animation) return false;

    bCinematicFlightDeck = true;
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(CrewCallsigns); ++Index)
    {
        UClass* PilotClass = ResolveOrionNpcPilotCharacter(CrewCallsigns[Index]).LoadSynchronous();
        FActorSpawnParameters Params;
        Params.Owner = this;
        Params.bDeferConstruction = true;
        Params.ObjectFlags |= RF_Transient;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        const FTransform LocalPose(FRotator::ZeroRotator, Seats[Index] + FVector(0., 0., -.75), FVector(.24));
        const FTransform Pose = LocalPose * Cockpit->GetComponentTransform();
        auto* Pilot = PilotClass ? World->SpawnActor<ANpcPilotCharacter>(PilotClass, Pose, Params) : nullptr;
        if (!Pilot) return SetCinematicFlightDeck(false);
        Pilot->Callsign = CrewCallsigns[Index];
        Pilot->PresentationAnimation = Animation;
        Pilot->AutoPossessAI = EAutoPossessAI::Disabled;
        Pilot->SetActorEnableCollision(false);
        Pilot->GetCharacterMovement()->DisableMovement();
        Pilot->FinishSpawning(Pose);
        if (!FitZodiacFlightArmor(*Pilot))
            UE_LOG(LogTemp, Warning, TEXT("Zodiac flight armor could not be fitted to %s"), *Pilot->Callsign.ToString());
        Pilot->GetCapsuleComponent()->SetHiddenInGame(true);
        Pilot->GetCapsuleComponent()->SetVisibility(false);
        Pilot->AttachToComponent(Cockpit, FAttachmentTransformRules::KeepRelativeTransform);
        Pilot->SetActorRelativeTransform(LocalPose);
        CinematicCrew.Add(Pilot);
    }
    SwivelSeat->SetRelativeLocation(CinematicPilotSeat);
    CinematicCopilotSeat->SetStaticMesh(SeatMesh);
    FlightDeckLight->SetAttenuationRadius(
        200.f * static_cast<float>(Cockpit->GetComponentScale().GetAbsMax()));
    if (!ForwardViewTexture)
    {
        ForwardViewTexture = NewObject<UTextureRenderTarget2D>(this);
        ForwardViewTexture->InitAutoFormat(640, 360);
        ForwardViewBrush.SetResourceObject(ForwardViewTexture);
        ForwardViewBrush.ImageSize = FVector2D(640, 360);
    }
    ForwardViewMonitor = NewObject<UWidgetComponent>(this, NAME_None, RF_Transient);
    ForwardViewMonitor->SetupAttachment(Cockpit);
    ForwardViewMonitor->SetRelativeLocation(FVector(0., 182., 35.));
    ForwardViewMonitor->SetRelativeRotation(FRotator(0., -90., 0.));
    ForwardViewMonitor->SetRelativeScale3D(FVector(.060));
    ForwardViewMonitor->SetDrawSize(FVector2D(640, 360));
    ForwardViewMonitor->SetBlendMode(EWidgetBlendMode::Opaque);
    ForwardViewMonitor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ForwardViewMonitor->SetSlateWidget(SNew(SImage).Image(&ForwardViewBrush));
    ForwardViewMonitor->RegisterComponent();
    ForwardViewCamera->HiddenActors.AddUnique(this);
    for (ANpcPilotCharacter* Pilot : CinematicCrew) ForwardViewCamera->HiddenActors.AddUnique(Pilot);
    ForwardViewCamera->TextureTarget = ForwardViewTexture;
    TimeSinceForwardCapture = 1.f;
    UpdateCabinMechanisms();
    return true;
}

void AZodiacShipActor::Destroyed()
{
    SetCinematicFlightDeck(false);
    Super::Destroyed();
}

void AZodiacShipActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    if (bCinematicFlightDeck)
    {
        TimeSinceForwardCapture += DeltaTime;
        if (TimeSinceForwardCapture >= 1.f / 20.f)
        {
            ForwardViewCamera->CaptureSceneDeferred();
            TimeSinceForwardCapture = 0.f;
        }
    }
    if (!HasRearBoarding())
        return;
    const bool bParked = CanOperateRearRamp();
    if (!bParked)
    {
        bRampRequestedOpen = false;
        bSeatFacingFlight = true;
    }
    RampProgress = bParked ? FMath::FInterpConstantTo(RampProgress, bRampRequestedOpen ? 1.f : 0.f, DeltaTime, .8f) : 0.f;
    SeatProgress = FMath::FInterpConstantTo(SeatProgress, bSeatFacingFlight ? 1.f : 0.f, DeltaTime, 1.25f);
    UpdateCabinMechanisms();
}

bool AZodiacShipActor::ShowsParkedCabin() const
{
    return bCinematicFlightDeck || ((CanOperateRearRamp() || (!GetRuntimeShip() && bPreviewRearRampOpen)) && RampProgress > 0.f);
}

void AZodiacShipActor::UpdateCabinMechanisms()
{
    if (!HasRearBoarding())
        return;
    const float Fold = FMath::SmoothStep(0.f, .72f, RampProgress);
    const float Extend = FMath::SmoothStep(.72f, 1.f, RampProgress);
    const float Swivel = FMath::SmoothStep(0.f, 1.f, SeatProgress);
    RearRamp->SetRelativeRotation(FQuat(FVector::XAxisVector, FMath::DegreesToRadians(RampPitch * Fold)));
    RampExtension->SetRelativeLocation(FVector(0., .8, -2.5 + RampTravel * Extend));
    RampExtension->SetVisibility(Extend > 0.f);
    SwivelSeat->SetRelativeRotation(FRotator(0., 180. * (1.f - Swivel), 0.));

    const bool bParked = CanOperateRearRamp();
    const bool bPreview = !GetRuntimeShip() && bPreviewRearRampOpen;
    const bool bWalkable = (bParked || bPreview) && RampProgress >= 1.f;
    const auto EnableCollision = [](UBoxComponent* Box, bool bEnable)
    {
        const auto Mode = bEnable ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision;
        if (Box->GetCollisionEnabled() != Mode)
            Box->SetCollisionEnabled(Mode);
    };
    EnableCollision(RampFloor, bWalkable);
    EnableCollision(ExtensionFloor, bWalkable);
    EnableCollision(RampBarrier, bParked && !bWalkable);
    for (UBoxComponent* Floor : CabinFloors)
        EnableCollision(Floor, bParked || bPreview);
    const bool bCabinLit = ShowsParkedCabin() || IsCockpitViewActive();
    BoardingLight->SetVisibility(bCabinLit);
    if (bCabinLit)
    {
        BoardingLight->SetIntensity(FMath::Lerp(380.f, 180.f, Swivel));
        BoardingLight->SetLightColor(FMath::Lerp(FLinearColor(1.f, .71f, .39f),
            FLinearColor(.64f, .83f, 1.f), Swivel), false);
    }
    UpdateCockpitPresentation();
    CinematicCopilotSeat->SetVisibility(bCinematicFlightDeck);
    CinematicCopilotSeat->SetHiddenInGame(!bCinematicFlightDeck);
    FlightDeckLight->SetVisibility(bCinematicFlightDeck);
    FlightDeckLight->SetHiddenInGame(!bCinematicFlightDeck);
}
