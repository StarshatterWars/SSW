#include "FighterActor.h"
#include "NpcPilotActor.h"
#include "OrionShipActor.h"
#include "OrionSortieBoard.h"
#include "SimElement.h"
#include "Engine/World.h"
#include "Sim.h"
#include "FighterLandingGearComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/ChildActorComponent.h"
#include "Ship.h"
#include "LandingGear.h"
#include "ShipDesign.h"
#include "Components/PrimitiveComponent.h"
#include "Misc/PackageName.h"

namespace
{
    void ApplyMainGearBlueprint(UChildActorComponent* Assembly, int32 Index)
    {
        if (!Assembly || (Index != 1 && Index != 2)) return;
        const FString Existing = GetPathNameSafe(Assembly->GetChildActorClass());
        // Only exchange the standard gear BPs; custom assemblies stay assigned.
        if (!Existing.Contains(TEXT("/Game/Models/LandingGear/BP_LeftGear."))
            && !Existing.Contains(TEXT("/Game/Models/LandingGear/BP_RightGear."))) return;
        const TCHAR* Asset = Index == 1 ? TEXT("RightGear") : TEXT("LeftGear");
        const FString Path = FString::Printf(TEXT("/Game/Models/LandingGear/BP_%s.BP_%s_C"),Asset,Asset);
        if (UClass* Desired = LoadClass<AActor>(nullptr,*Path))
            if (Assembly->GetChildActorClass() != Desired) Assembly->SetChildActorClass(Desired);
    }
}

AFighterActor::AFighterActor()
{
    FighterLandingGearRoot = CreateDefaultSubobject<USceneComponent>(TEXT("FighterLandingGearRoot"));
    FighterLandingGearRoot->SetupAttachment(PointRoot);
    LeftGear = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("LeftGear"));
    RightGear = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("RightGear"));
    NoseGear = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("NoseGear"));
    Cockpit = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Cockpit"));
    for (UStaticMeshComponent* Mesh : {LeftGear.Get(), RightGear.Get(), NoseGear.Get(), Cockpit.Get()})
    {
        Mesh->SetupAttachment(FighterLandingGearRoot);
        Mesh->bEditableWhenInherited = true;
        Mesh->SetMobility(EComponentMobility::Movable);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetGenerateOverlapEvents(false);
        Mesh->SetCanEverAffectNavigation(false);
    }
    FighterCockpitRoot = CreateDefaultSubobject<USceneComponent>(TEXT("FighterCockpitRoot"));
    FighterCockpitRoot->SetupAttachment(PointRoot);
    FighterLaunchRoot = CreateDefaultSubobject<USceneComponent>(TEXT("FighterLaunchRoot"));
    FighterLaunchRoot->SetupAttachment(PointRoot);
    CockpitComponent = CreateDefaultSubobject<UChildActorComponent>(TEXT("CockpitComponent"));
    CockpitComponent->SetupAttachment(FighterCockpitRoot);
    CockpitComponent->bEditableWhenInherited = true;
    CockpitComponent->SetMobility(EComponentMobility::Movable);
    Cockpit->SetupAttachment(CockpitComponent);
}

void AFighterActor::InitializeNativeFighterAttachments(const TCHAR* CockpitModel, float CockpitScale,
    const FVector& CockpitPosition, const TArray<FFighterLandingGearDefinition>& Definitions)
{
    AuthoredCockpitModel = CockpitModel;
    AuthoredCockpitScale = CockpitScale;
    FighterCockpitRoot->SetRelativeLocation(CockpitPosition);
    ConfigureCockpitBlueprint();
    GearDefinitions = Definitions;
    for (int32 Index = 0; Index < Definitions.Num(); ++Index)
    {
        const FFighterLandingGearDefinition& Def = Definitions[Index];
        UStaticMeshComponent* GearMount = Index == 0 ? NoseGear.Get() : Index == 1 ? LeftGear.Get() : Index == 2 ? RightGear.Get() : nullptr;
        const FName ComponentName = GearMount
            ? FName(*(GearMount->GetName() + TEXT("Actor")))
            : FName(*FString::Printf(TEXT("LandingGear_%02d"), Index + 1));
        UFighterLandingGearComponent* Gear = CreateDefaultSubobject<UFighterLandingGearComponent>(ComponentName);
        Gear->SetupAttachment(FighterLandingGearRoot);
        Gear->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
        if (GearMount) GearMount->SetupAttachment(Gear);
        if (Def.Model.StartsWith(TEXT("zgear_"), ESearchCase::IgnoreCase))
        {
            const FString Asset = Def.Model.StartsWith(TEXT("zgear_l"), ESearchCase::IgnoreCase)
                ? TEXT("ZGearLeft") : TEXT("ZGearRight");
            const FString Path = FString::Printf(TEXT("/Game/Models/LandingGear/Zodiac/BP_%s.BP_%s_C"),
                *Asset, *Asset);
            if (UClass* Class = LoadClass<AActor>(nullptr, *Path)) Gear->SetChildActorClass(Class);
        }
        else if (GearMount)
        {
            // DEF positions are relative to FighterLandingGearRoot, independent of mesh mount edits.
            const FString AssetName = GearMount == LeftGear ? TEXT("RightGear")
                : GearMount == RightGear ? TEXT("LeftGear") : GearMount->GetName();
            const FString Package = FString::Printf(TEXT("/Game/Models/LandingGear/BP_%s"), *AssetName);
            if (FPackageName::DoesPackageExist(Package))
            {
                const FString ClassPath = Package + TEXT(".BP_") + AssetName + TEXT("_C");
                Gear->SetChildActorClass(LoadClass<AActor>(nullptr, *ClassPath));
            }
        }
        Gear->AuthoredIndex = Index;
        Gear->AuthoredModel = Def.Model;
        Gear->RetractedPosition = Def.RetractedPosition;
        Gear->ExtendedPosition = Def.ExtendedPosition;
        Gear->SetRelativeLocation(Def.RetractedPosition);
        LandingGearActors.Add(Gear);
    }
}

void AFighterActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    ConfigureCockpitBlueprint();
    SynchronizeLandingGearMarkers();
    PresentedCockpitVisibility.Reset();
    UpdateCockpitPresentation();
}

void AFighterActor::BindRuntimeShip(Ship* InShip)
{
    Super::BindRuntimeShip(InShip);
    ConfigureCockpitBlueprint();
    PresentedCockpitVisibility.Reset();
    PresentedGearDeployment = -1.0f;
}

void AFighterActor::ConfigureCockpitBlueprint()
{
    CockpitHullScale = GetActorScale3D().X;
    if (!CockpitComponent || bNetworkChaseView) return;
    const Ship* Runtime = GetRuntimeShip();
    const bool IsFalcon = AuthoredCockpitModel.Equals(TEXT("FalconPit"),ESearchCase::IgnoreCase)
        || (HullMesh && HullMesh->GetStaticMesh() && HullMesh->GetStaticMesh()->GetName().Equals(TEXT("Falcon"),ESearchCase::IgnoreCase))
        || (Runtime && Runtime->Design() && !FCStringAnsi::Stricmp(Runtime->Design()->name,"Falcon"));
    if (!IsFalcon)
    {
        const FString* Folder = nullptr;
        static const TMap<FString, FString> CockpitFolders = {
            {TEXT("AvengerPit"), TEXT("Avenger")},
            {TEXT("CobraPit"), TEXT("Cobra")},
            {TEXT("EaglePit"), TEXT("Eagle")},
            {TEXT("IntruderPit"), TEXT("Intruder")},
            {TEXT("JackalPit"), TEXT("Jackal")},
            {TEXT("RaptorPit"), TEXT("Raptor")},
            {TEXT("RazorPit"), TEXT("Razor")},
            {TEXT("StormhawkPit"), TEXT("Stormhawk")},
            {TEXT("ThunderboltPit"), TEXT("Thunderbolt")},
            {TEXT("ViperPit"), TEXT("Viper")},
        };
        Folder = CockpitFolders.Find(AuthoredCockpitModel);
        if (!Folder) return;
        FString Model = AuthoredCockpitModel;
        FString Package = FString::Printf(TEXT("/Game/Models/Cockpits/%s/BP_%s"), **Folder, *Model);
        if (!FPackageName::DoesPackageExist(Package) &&
            !Model.Equals(TEXT("StormhawkPit"), ESearchCase::IgnoreCase))
        {
            Model = TEXT("StormhawkPit");
            Package = TEXT("/Game/Models/Cockpits/Stormhawk/BP_StormhawkPit");
        }
        const FString ClassPath = Package + TEXT(".BP_") + Model + TEXT("_C");
        if (CockpitComponent->GetChildActorClass() &&
            CockpitComponent->GetChildActorClass()->GetPathName() != ClassPath) return;
        if (!CockpitComponent->GetChildActorClass())
        {
            if (!FPackageName::DoesPackageExist(Package)) return;
            if (UClass* Class = LoadClass<AActor>(nullptr, *ClassPath))
                CockpitComponent->SetChildActorClass(Class);
        }
        // EaglePit glass uses a different import origin from the exterior canopy.
        if (Model == TEXT("EaglePit"))
            CockpitComponent->SetRelativeLocation(FVector(55.328, -0.029, -90.202));
        CockpitComponent->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
        const double HullScale = GetActorScale3D().X;
        if (HullScale > SMALL_NUMBER)
            CockpitComponent->SetRelativeScale3D(FVector(AuthoredCockpitScale / HullScale));
        return;
    }
    const FString OldFalconPitPath(TEXT("/Game/Models/Cockpit/Falcon/BP_FalconPit.BP_FalconPit_C"));
    const FString NewFalconPitPath(TEXT("/Game/Models/Cockpits/Falcon/BP_FalconPit.BP_FalconPit_C"));
    const FString& FalconPitPath = FPackageName::DoesPackageExist(TEXT("/Game/Models/Cockpits/Falcon/BP_FalconPit"))
        ? NewFalconPitPath : OldFalconPitPath;
    // Preserve explicit custom cockpit assemblies and their authored transforms.
    if (CockpitComponent->GetChildActorClass()
        && CockpitComponent->GetChildActorClass()->GetPathName() != OldFalconPitPath
        && CockpitComponent->GetChildActorClass()->GetPathName() != NewFalconPitPath) return;
    if (!CockpitComponent->GetChildActorClass() ||
        CockpitComponent->GetChildActorClass()->GetPathName() != FalconPitPath)
        if (UClass* Class = LoadClass<AActor>(nullptr,*FalconPitPath))
            CockpitComponent->SetChildActorClass(Class);
    CockpitComponent->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
    // FalconPit and its hull share the same resize factor. Apply only the
    // imported mesh ratio here, independent of world units and launch state.
    const ShipDesign* Design = Runtime ? Runtime->Design() : nullptr;
    if (FighterCockpitRoot && !bUseAuthoredCockpitMount)
    {
        // DEF bridge axes are lateral, forward, up; model-local UE axes are forward, lateral, up.
        const FVector Bridge = Design && Design->scale > SMALL_NUMBER
            ? FVector(Design->bridge_vec.Y, Design->bridge_vec.X, Design->bridge_vec.Z) / Design->scale
            : FVector(131.f, 0.f, 23.f);
        FighterCockpitRoot->SetRelativeLocation(Bridge);
        // Imported hull glass and FalconPit CANOPY_D have different origins.
        // This offset aligns their centers after hull +90 and cockpit -90 yaw,
        // leaving the legacy bridge/viewpoint and independent model scale intact.
        const FVector ImportCorrection = FalconPitPath == NewFalconPitPath
            ? FVector(-0.287, 0.015, 0.438) : FVector::ZeroVector;
        CockpitComponent->SetRelativeLocation(FalconCockpitVisualOffset + ImportCorrection);
    }
    if(bUseAuthoredCockpitMount)
    {
        if(Design && Design->scale>SMALL_NUMBER)FighterCockpitRoot->SetRelativeLocation(FVector(Design->bridge_vec.Y,Design->bridge_vec.X,Design->bridge_vec.Z)/Design->scale);
        CockpitComponent->SetRelativeLocation(FVector::ZeroVector);
    }
    CockpitComponent->SetRelativeScale3D(FVector(0.02 / 0.27));

}

void AFighterActor::UseNetworkChaseView()
{
    bNetworkChaseView = true;
    PresentedCockpitVisibility.Reset();
    FighterCockpitRoot->SetHiddenInGame(true, true);
    CockpitComponent->SetChildActorClass(nullptr);
    if (HullMesh)
        HullMesh->SetLightingChannels(true, true, false);
}

// Optional hull sockets override the portable ladder fit for individual airframes.
FVector AFighterActor::GetBoardingCockpitSeat() const
{
    return HullMesh && HullMesh->DoesSocketExist(TEXT("PilotSeat"))
        ? HullMesh->GetSocketLocation(TEXT("PilotSeat")) : FighterCockpitRoot->GetComponentLocation();
}

FVector AFighterActor::GetBoardingPlatformLocation() const
{
    return HullMesh && HullMesh->DoesSocketExist(TEXT("LadderTop"))
        ? HullMesh->GetSocketLocation(TEXT("LadderTop"))
        : GetBoardingCockpitSeat() - GetActorRightVector()*115. - FVector::UpVector*55.;
}

FTransform AFighterActor::GetBoardingLadderAnchor() const
{
    if (HullMesh && HullMesh->DoesSocketExist(TEXT("LadderFoot")))
    {
        const FTransform Mount = HullMesh->GetSocketTransform(TEXT("LadderFoot"));
        return FTransform(FRotator(0.,Mount.Rotator().Yaw,0.),Mount.GetLocation());
    }
    const FVector Top = GetBoardingPlatformLocation();
    const double Floor = LandingGearActors.Num() && IsValid(LandingGearActors[0]) && GetLandingGearDeployment() >= .99f
        ? LandingGearActors[0]->GetComponentLocation().Z : GetActorLocation().Z - 160.;
    const FVector Forward = GetActorRightVector().GetSafeNormal2D();
    return FTransform(Forward.Rotation(), FVector(Top.X,Top.Y,Floor) - Forward*(40.+(Top.Z-Floor)*.9/6.5));
}

bool AFighterActor::IsBoardingLadderApproach(const FVector& Feet, const FVector& TravelDirection) const
{
    const FVector Delta = GetBoardingLadderAnchor().GetLocation() - Feet;
    return HasReadyLadder() && Delta.SizeSquared2D() <= FMath::Square(110.) && FMath::Abs(Delta.Z) <= 70. &&
        FVector::DotProduct(TravelDirection.GetSafeNormal2D(), Delta.GetSafeNormal2D()) >= .85;
}

bool AFighterActor::HasReadyLadder() const
{
    return SupportsBoardingLadder() && (UsesBuiltInLadder() ? GetBoardingCanopyFraction() >= .8f :
        PortableLadder.IsValid() && PortableLadder->IsVisible());
}

void AFighterActor::DeployBoardingLadder(bool Deploy)
{
    if (UsesBuiltInLadder()) return;
    if (!Deploy || !SupportsBoardingLadder())
    {
        if (PortableLadder.IsValid()) PortableLadder->DestroyComponent();
        PortableLadder.Reset();
        return;
    }
    const FTransform Base = GetBoardingLadderAnchor();
    const double Height = GetBoardingPlatformLocation().Z - Base.GetLocation().Z;
    if (Height < 80. || Height > 900. || !FMath::IsFinite(Height))
    {
        DeployBoardingLadder(false);
        return;
    }
    if (!PortableLadder.IsValid())
    {
        auto* Mesh = LoadObject<UStaticMesh>(nullptr,TEXT("/Game/Models/Falcon/GroundHardware/SM_FalconBoardingLadder.SM_FalconBoardingLadder"));
        if (!Mesh) return;
        auto* Part = NewObject<UStaticMeshComponent>(this);
        Part->SetupAttachment(GetRootComponent());
        Part->SetAbsolute(false,false,true);
        Part->SetCanEverAffectNavigation(false);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetStaticMesh(Mesh);
        Part->RegisterComponent();
        PortableLadder = Part;
    }
    const double Scale = Height/55.5;
    const FTransform Fit(Base.GetRotation(),Base.TransformPosition(FVector(5.6*Scale,0.,0.)),FVector(Scale,6.,Scale));
    if (!PortableLadder->GetComponentTransform().Equals(Fit,.01))
        PortableLadder->SetWorldTransform(Fit);
}

bool AFighterActor::HasBoardingCanopy() const
{
    return BoardingFixedHull && BoardingCanopyMesh && BoardingInteriorMesh && !bNetworkChaseView;
}

void AFighterActor::SetBoardingCanopy(float OpenFraction)
{
    BoardingCanopyFraction = OpenFraction;
    if (!HasBoardingCanopy() || !HullMesh)
        return;

    if (OpenFraction <= 0.f)
    {
        if (ClosedHull)
        {
            HullMesh->SetStaticMesh(ClosedHull);
            ClosedHull = nullptr;
        }
        if (MovingCanopy) MovingCanopy->SetHiddenInGame(true);
        // Only the pilot camera needs the instrumented pit. Keep the glass-free
        // cabin visible through the closed exterior canopy in chase view.
        if (ExteriorInterior) ExteriorInterior->SetHiddenInGame(PresentedCockpitVisibility.Get(false) || bNetworkChaseView);
        return;
    }

    if (!MovingCanopy)
    {
        MovingCanopy = NewObject<UStaticMeshComponent>(this);
        MovingCanopy->SetupAttachment(HullMesh);
        MovingCanopy->SetStaticMesh(BoardingCanopyMesh);
        MovingCanopy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        MovingCanopy->RegisterComponent();
    }
    if (!ExteriorInterior)
    {
        const AActor* Pit = CockpitComponent ? CockpitComponent->GetChildActor() : nullptr;
        for (const UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(Pit))
        {
            if (!Part->GetStaticMesh() || Part->GetStaticMesh()->GetFName() != FName(*AuthoredCockpitModel))
                continue;
            ExteriorInterior = NewObject<UStaticMeshComponent>(this);
            ExteriorInterior->SetupAttachment(FighterCockpitRoot);
            ExteriorInterior->SetRelativeTransform(Part->GetComponentTransform().GetRelativeTransform(
                FighterCockpitRoot->GetComponentTransform()));
            ExteriorInterior->SetStaticMesh(BoardingInteriorMesh);
            ExteriorInterior->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            ExteriorInterior->RegisterComponent();
            break;
        }
    }
    if (!ClosedHull)
    {
        ClosedHull = HullMesh->GetStaticMesh();
        if (!ClosedHull) return;
        HullMesh->SetStaticMesh(BoardingFixedHull);
    }
    const FQuat Rotation(BoardingCanopyAxis.GetSafeNormal(UE_SMALL_NUMBER, FVector::XAxisVector),
        FMath::DegreesToRadians(BoardingCanopyAngle * OpenFraction));
    MovingCanopy->SetRelativeLocationAndRotation(BoardingCanopyPivot - Rotation.RotateVector(BoardingCanopyPivot) +
        BoardingCanopySlide * OpenFraction, Rotation);
    MovingCanopy->SetHiddenInGame(false);
    if (ExteriorInterior) ExteriorInterior->SetHiddenInGame(PresentedCockpitVisibility.Get(false));
}

const ANpcPilotActor* AFighterActor::GetAssignedNpcPilot() const
{
    return IsValid(AssignedNpcPilot) ? AssignedNpcPilot.Get() : nullptr;
}

void AFighterActor::UpdateNpcPilot()
{
    const Ship* Fighter = GetRuntimeShip();
    Sim* Simulation = Sim::GetSim();
    const SimElement* Element = Fighter ? Fighter->GetElement() : nullptr;
    const Ship* Carrier = Fighter ? Fighter->GetCarrier() : nullptr;
    if (!Carrier && Element)
        Carrier = Element->GetCarrier();
    const FName Callsign = Fighter && Simulation && Fighter != Simulation->GetPlayerShip() &&
        !Fighter->HasNetworkPilot() && Carrier && Cast<AOrionShipActor>(Carrier->GetNativePresentation())
        ? ResolveOrionNpcPilotCallsign(*Fighter, GetGameInstance()) : NAME_None;
    if (IsValid(AssignedNpcPilot) && AssignedNpcPilot->GetCallsign() != Callsign)
    {
        AssignedNpcPilot->Destroy();
        AssignedNpcPilot = nullptr;
    }
    if (!IsValid(AssignedNpcPilot) && !Callsign.IsNone())
    {
        FActorSpawnParameters Params;
        Params.Owner = this;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AssignedNpcPilot = GetWorld()->SpawnActor<ANpcPilotActor>(ANpcPilotActor::StaticClass(), GetActorTransform(), Params);
        if (AssignedNpcPilot)
        {
            AssignedNpcPilot->Initialize(Callsign);
            AssignedNpcPilot->AttachToActor(this, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
        }
    }
}

void AFighterActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (EndPlayReason == EEndPlayReason::Destroyed && IsValid(AssignedNpcPilot))
        AssignedNpcPilot->Destroy();
    Super::EndPlay(EndPlayReason);
}

void AFighterActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    UpdateNpcPilot();
    UpdateLandingGearPresentation();
    if (GetRuntimeShip() && CockpitHullScale != GetActorScale3D().X)
    {
        ConfigureCockpitBlueprint();
        PresentedCockpitVisibility.Reset();
    }
    UpdateCockpitPresentation();
}

void AFighterActor::UpdateCockpitPresentation()
{
    const Ship* Runtime = GetRuntimeShip();
    const bool Visible = !bNetworkChaseView && (ShowsParkedCabin() || (Runtime && !Runtime->HasNetworkPilot() &&
        Sim::GetSim() && Runtime == Sim::GetSim()->GetPlayerShip() && bCockpitViewActive));
    if (PresentedCockpitVisibility.IsSet() && PresentedCockpitVisibility.GetValue() == Visible) return;
    PresentedCockpitVisibility = Visible;
    if (ExteriorInterior) ExteriorInterior->SetHiddenInGame(Visible || bNetworkChaseView);
    for (USceneComponent* Mount : {FighterCockpitRoot.Get(), FighterLandingGearRoot.Get(), FighterLaunchRoot.Get()})
    {
        if (Mount->GetAttachParent() != PointRoot)
            Mount->AttachToComponent(PointRoot, FAttachmentTransformRules::KeepRelativeTransform);
        Mount->SetAbsolute(false,false,false);
    }
    CockpitComponent->SetVisibility(Visible,true);
    CockpitComponent->SetHiddenInGame(!Visible,true);
    Cockpit->SetVisibility(Visible && !CockpitComponent->GetChildActorClass(),true);
    Cockpit->SetHiddenInGame(!Visible,true);
    // Imported Blueprints can contain additional cockpit child actors. Only the
    // player's designated interior may render; target/AI interiors stay hidden.
    TArray<UChildActorComponent*> Assemblies;
    GetComponents(Assemblies);
    for (auto* Assembly : Assemblies)
    {
        const bool Interior = Assembly == CockpitComponent || Assembly->GetName().Contains(TEXT("Cockpit")) ||
            (Assembly->GetChildActorClass() && Assembly->GetChildActorClass()->GetPathName().Contains(TEXT("/Cockpit")));
        if (!Interior) continue;
        const bool Show = Visible && Assembly == CockpitComponent;
        Assembly->SetVisibility(Show,true);
        Assembly->SetHiddenInGame(!Show,true);
        if (AActor* Child = Assembly->GetChildActor())
        {
            if (auto* Root = Child->GetRootComponent()) Root->SetAbsolute(false,false,false);
            TArray<AActor*> Parts;Child->GetAttachedActors(Parts,false,true);Parts.Add(Child);
            for (AActor* Part : Parts) if (IsValid(Part))
            { Part->SetActorHiddenInGame(!Show); Part->SetActorEnableCollision(false); }
        }
    }
}

float AFighterActor::GetLandingGearDeployment() const
{
    if (Ship* Runtime = GetRuntimeShip())
        return Runtime->GetGear() ? static_cast<float>(Runtime->GetGear()->GetDeployment()) : 0.f;
    return FMath::IsFinite(PreviewGearDeployment) ? FMath::Clamp(PreviewGearDeployment, 0.f, 1.f) : 0.f;
}

void AFighterActor::SynchronizeLandingGearMarkers()
{
    if (Cockpit && Cockpit->GetAttachParent() != CockpitComponent)
        Cockpit->AttachToComponent(CockpitComponent, FAttachmentTransformRules::KeepRelativeTransform);
    if (!AuthoredCockpitModel.IsEmpty())
    {
        TArray<UFighterLandingGearComponent*> NativeGear;
        GetComponents(NativeGear);
        NativeGear.Sort([](const UFighterLandingGearComponent& A, const UFighterLandingGearComponent& B)
        {
            return A.AuthoredIndex < B.AuthoredIndex;
        });
        LandingGearActors.Reset(NativeGear.Num());
        for (auto* Gear : NativeGear)
            LandingGearActors.Add(Gear);
    }
    // Native components survive reconstruction. Never replace a BP-assigned child actor class.
    for (int32 Index = 0; Index < LandingGearActors.Num(); ++Index)
    {
        UFighterLandingGearComponent* Gear = LandingGearActors[Index];
        if (!Gear) continue;
        // Correct attachment overrides serialized by existing fighter Blueprints.
        if (Gear->GetAttachParent() != FighterLandingGearRoot)
            Gear->AttachToComponent(FighterLandingGearRoot, FAttachmentTransformRules::KeepRelativeTransform);
        Gear->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
        UStaticMeshComponent* Mount = Index == 0 ? NoseGear.Get() : Index == 1 ? LeftGear.Get() : Index == 2 ? RightGear.Get() : nullptr;
        if (Mount && Mount->GetAttachParent() != Gear)
            Mount->AttachToComponent(Gear, FAttachmentTransformRules::KeepRelativeTransform);
        if (LandingGearBlueprintClasses.IsValidIndex(Index) && LandingGearBlueprintClasses[Index]
            && Gear->GetChildActorClass() != LandingGearBlueprintClasses[Index])
            Gear->SetChildActorClass(LandingGearBlueprintClasses[Index]);
        ApplyMainGearBlueprint(Gear,Index);
    }
    UpdateLandingGearPresentation(true);
}

void AFighterActor::UpdateLandingGearPresentation(bool bForce)
{
    const float Deployment = GetVisualGearDeployment(GetLandingGearDeployment());
    const LandingGear* RuntimeGear = GetRuntimeShip() ? GetRuntimeShip()->GetGear() : nullptr;
    if (RuntimeGear && LastReportedGearState != int32(RuntimeGear->GetState()))
    {
        LastReportedGearState = int32(RuntimeGear->GetState());
        UE_LOG(LogTemp, Display, TEXT("[FighterGear] Actor=%s State=%d Deployment=%.3f Components=%d"),
            *GetName(), LastReportedGearState, Deployment, LandingGearActors.Num());
    }
    // Native fighter, shuttle and generic Blueprint gear use these three stations.
    const uint8 Visibility = RuntimeGear
        ? uint8(int32(RuntimeGear->IsGearVisible(0)) | (int32(RuntimeGear->IsGearVisible(1)) << 1) |
            (int32(RuntimeGear->IsGearVisible(2)) << 2))
        : 7;
    if (!bForce && LandingGearActors.Num() <= 3 && PresentedGearDeployment == Deployment && PresentedGearVisibility == Visibility)
        return;
    PresentedGearDeployment = Deployment;
    PresentedGearVisibility = Visibility;
    // Blueprints based on the generic FighterShipActor have their own gear
    // assemblies, rather than the concrete native design's LandingGearActors.
    if (RuntimeGear && LandingGearActors.IsEmpty())
    {
        const ShipDesign* Design = GetRuntimeShip()->Design();
        const double Scale = Design && FMath::Abs(Design->scale) > SMALL_NUMBER ? Design->scale : 1.0;
        auto Position = [&](int32 Index)
        {
            const FVector P = FMath::Lerp(RuntimeGear->GetGearStartLocal(Index),
                RuntimeGear->GetGearEndLocal(Index), Deployment) / Scale;
            return FVector(P.Z, P.X, P.Y);
        };
        for (const auto& Pair : {TPair<UStaticMeshComponent*, int32>(NoseGear.Get(),0),
            TPair<UStaticMeshComponent*, int32>(LeftGear.Get(),1),
            TPair<UStaticMeshComponent*, int32>(RightGear.Get(),2)})
        {
            if (Pair.Key && Pair.Key->GetStaticMesh())
            {
                Pair.Key->SetRelativeLocation(Position(Pair.Value));
                Pair.Key->SetRelativeRotation(FRotator(0,-90,0));
            }
        }
        TArray<UChildActorComponent*> Assemblies;
        GetComponents(Assemblies);
        for (UChildActorComponent* Assembly : Assemblies)
        {
            if (Assembly == CockpitComponent) continue;
            // Resolve the station from its component name before looking at the
            // child BP: the left station deliberately carries BP_RightGear.
            FString Name = Assembly->GetName();
            const bool NamedStation = Name.Contains(TEXT("NoseGear")) || Name.Contains(TEXT("LeftGear")) || Name.Contains(TEXT("RightGear"));
            static const FName StationTags[] = {TEXT("SSW_NoseGearStation"),TEXT("SSW_LeftGearStation"),TEXT("SSW_RightGearStation")};
            int32 CachedStation = INDEX_NONE;
            if (!NamedStation)
                for (int32 Station=0;Station<3;++Station)
                    if (Assembly->ComponentTags.Contains(StationTags[Station])) CachedStation=Station;
            if (!NamedStation)
                Name = GetNameSafe(Assembly->GetChildActorClass());
            const int32 Index = CachedStation != INDEX_NONE ? CachedStation
                : Name.Contains(TEXT("NoseGear")) ? 0 : Name.Contains(TEXT("LeftGear")) ? 1 : Name.Contains(TEXT("RightGear")) ? 2 : INDEX_NONE;
            if (Index == INDEX_NONE) continue;
            Assembly->ComponentTags.AddUnique(StationTags[Index]);
            ApplyMainGearBlueprint(Assembly,Index);
            if (Assembly->GetAttachParent() != FighterLandingGearRoot)
                Assembly->AttachToComponent(FighterLandingGearRoot, FAttachmentTransformRules::KeepRelativeTransform);
            Assembly->SetRelativeLocation(Position(Index));
            Assembly->SetRelativeRotation(FRotator(0,-90,0));
            const bool Visible = RuntimeGear->IsGearVisible(Index);
            Assembly->SetVisibility(Visible, true);
            Assembly->SetHiddenInGame(!Visible, true);
            if (AActor* Child = Assembly->GetChildActor())
            {
                Child->SetActorHiddenInGame(!Visible);
                TArray<UPrimitiveComponent*> Meshes;
                Child->GetComponents(Meshes);
                for (UPrimitiveComponent* Mesh : Meshes)
                {
                    Mesh->SetVisibility(Visible, true);
                    Mesh->SetHiddenInGame(!Visible, true);
                }
            }
        }
    }
    for (UStaticMeshComponent* Mesh : {LeftGear.Get(), RightGear.Get(), NoseGear.Get()})
        if (Mesh && Mesh->GetStaticMesh())
        {
            Mesh->SetVisibility(Deployment > 0.f, true);
            Mesh->SetHiddenInGame(Deployment <= 0.f, true);
        }
    for (int32 Index = 0; Index < LandingGearActors.Num(); ++Index)
        if (UFighterLandingGearComponent* Gear = LandingGearActors[Index])
            Gear->ApplyDeployment(Deployment, !GearDefinitions.IsValidIndex(Index) || GearDefinitions[Index].bEnabled,
                !RuntimeGear || RuntimeGear->IsGearVisible(Index));
}
