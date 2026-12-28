#include "MissileActor.h"
#include "EagleShipActor.h"
#include "MissileFlightPresentation.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Components/StaticMeshComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "Engine/StaticMesh.h"

AMissileActor::AMissileActor()
{
    PrimaryActorTick.bCanEverTick = false;
    SetActorEnableCollision(false);
    MissileRoot = CreateDefaultSubobject<USceneComponent>(TEXT("MissileRoot"));
    SetRootComponent(MissileRoot);
    ThrusterDetail = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ThrusterDetail"));
    ThrusterDetail->SetupAttachment(MissileRoot);
    ThrusterDetail->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ThrusterDetail->SetCanEverAffectNavigation(false);
    TrailComponent = CreateDefaultSubobject<UNiagaraComponent>(TEXT("TrailComponent"));
    TrailComponent->SetupAttachment(MissileRoot);
    TrailComponent->SetAutoActivate(false);
    TrailComponent->SetVisibility(false);
    TrailComponent->SetHiddenInGame(true);
    TrailComponent->SetRelativeRotation(FRotator(0,180,0));
    TrailComponent->SetRelativeScale3D(FVector(0.05f));
    if(!IsRunningDedicatedServer())
    {
    static ConstructorHelpers::FObjectFinder<UNiagaraSystem> Exhaust(
        TEXT("/Game/Effects/Engines/NS_SSW_Nozzle_OrangeYellow.NS_SSW_Nozzle_OrangeYellow"));
    NativeTrailSystem=Exhaust.Object;
    // OnConstruction and BeginSimulationFlight bind the system per instance.
    // Keep its curve interface out of the native class default object.
    }
    TrailComponent->SetAutoDestroy(false);
    TrailComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AMissileActor::AlignImportedMeshes()
{
    if (!bAlignImportedMeshForward) return;
    TArray<UStaticMeshComponent*> Meshes;
    GetComponents(Meshes);
    for (UStaticMeshComponent* Mesh : Meshes)
    {
        const UStaticMesh* Model = Mesh->GetStaticMesh();
        if (Mesh == GetRootComponent()) continue; // Never turn the simulation actor frame.
        if (!Model || !Model->GetPathName().StartsWith(TEXT("/Game/Models/Weapons/"))) continue;
        // This import convention applies to the elongated stock +Y missile
        // bodies, not decorations or arbitrary custom meshes attached to them.
        const FVector Extent = Model->GetBounds().BoxExtent;
        if (Extent.Y <= 2.0 * FMath::Max(Extent.X,Extent.Z)) continue;
        const FVector ModelForward = Mesh->GetComponentTransform().TransformVector(FVector::RightVector).GetSafeNormal();
        const FVector ActorForward = GetActorForwardVector();
        if (ModelForward.IsNearlyZero() || ModelForward.Equals(ActorForward,0.0001)) continue;
        // Rotate the body about its existing attachment origin. Neither the
        // station nor the actor frame moves. Already-corrected BPs are a no-op.
        Mesh->SetWorldRotation(FQuat::FindBetweenNormals(ModelForward,ActorForward) * Mesh->GetComponentQuat());
    }
}

void AMissileActor::UpdateThrusterDetail()
{
    if (!ThrusterDetail || GetNetMode() == NM_DedicatedServer) return;

    static const TMap<FName, const TCHAR*> Variants = {
        {TEXT("archer"), TEXT("Archer")}, {TEXT("javelin"), TEXT("Javelin")},
        {TEXT("vector"), TEXT("Vector")}, {TEXT("hammer"), TEXT("Hammer")},
        {TEXT("harpoon"), TEXT("Harpoon")}, {TEXT("rocket"), TEXT("Rocket")},
        {TEXT("torpedo"), TEXT("Torpedo")}, {TEXT("SM_sam"), TEXT("SAM")}
    };

    TInlineComponentArray<UStaticMeshComponent*> Meshes(this);
    for (const UStaticMeshComponent* Body : Meshes)
    {
        if (Body == ThrusterDetail || !Body->GetStaticMesh()) continue;
        const UStaticMesh* Model = Body->GetStaticMesh();
        const FString Package = Model->GetOutermost()->GetName();
        if (!Package.StartsWith(TEXT("/Game/Models/Weapons/")) &&
            Package != TEXT("/Game/Models/Ground/Gnd_sam1/SM_sam")) continue;
        const FName Key=Body==CompactBody && StandardBody ? StandardBody->GetFName() : Model->GetFName();
        const TCHAR* const* Variant = Variants.Find(Key);
        if (!Variant) continue;

        const FString Name = FString(TEXT("SM_Orion")) + *Variant + TEXT("Thruster");
        const FString AssetPath = FString(TEXT("/Game/Models/Orion/Equipment/Ordnance/")) +
            Name + TEXT(".") + Name;
        ThrusterDetail->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, *AssetPath));
        ThrusterDetail->SetWorldTransform(Body->GetComponentTransform());
        return;
    }
    ThrusterDetail->SetStaticMesh(nullptr);
}

void AMissileActor::PositionTrail()
{
    if (!bAutoPositionTrail || !TrailComponent) return;
    FBox Bounds(ForceInit);
    TArray<UStaticMeshComponent*> Meshes;
    GetComponents(Meshes);
    for (const auto* Mesh : Meshes)
        if (Mesh->GetStaticMesh() && Mesh != ThrusterDetail)
            Bounds += Mesh->CalcBounds(Mesh->GetComponentTransform().GetRelativeTransform(GetActorTransform())).GetBox();
    if (Bounds.IsValid)
    {
        FVector ExhaustLocation(Bounds.Min.X, Bounds.GetCenter().Y, Bounds.GetCenter().Z);
        if (ThrusterDetail && ThrusterDetail->GetStaticMesh())
        {
            const FBox Nozzle = ThrusterDetail->CalcBounds(
                ThrusterDetail->GetComponentTransform().GetRelativeTransform(GetActorTransform())).GetBox();
            ExhaustLocation = FVector(Nozzle.Min.X, Nozzle.GetCenter().Y, Nozzle.GetCenter().Z);
        }
        TrailComponent->SetRelativeLocation(ExhaustLocation);
        if(bUseNativeExhaust)
        {
            // Fit the flame to the actual missile body, not a pack-wide scale.
            const FVector Extent=Bounds.GetExtent();
            const double Radius=FMath::Min(FMath::Max(Extent.Y,Extent.Z)*.5,Extent.X*.08)*GetActorScale3D().GetAbsMax();
            TrailComponent->SetAbsolute(false,false,true);
            const double NozzleRadius = FMath::Max(.015, Radius);
            TrailComponent->SetRelativeScale3D(FVector(2.0 * NozzleRadius, 1.35 * NozzleRadius, 1.35 * NozzleRadius));
            TrailComponent->SetSystemFixedBounds(FBox(FVector(-4,-4,-4),FVector(32,4,4)));
        }
    }
}

void AMissileActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    if(bUseNativeExhaust && NativeTrailSystem)TrailComponent->SetAsset(NativeTrailSystem);
    AlignImportedMeshes();
    UpdateThrusterDetail();
    PositionTrail();
    if (!bInFlight && TrailComponent)
    {
        TrailComponent->DeactivateImmediate();
        TrailComponent->SetVisibility(false);
        TrailComponent->SetHiddenInGame(true);
    }
}

void AMissileActor::SelectFlightBody(const AEagleShipActor* Eagle,double Units)
{
    // Flight actors are pooled across aircraft. The pool restores authored scale.
    if (CompactBody && StandardBody) CompactBody->SetStaticMesh(StandardBody);
    CompactBody=nullptr;
    StandardBody=nullptr;
    if (!Eagle || Units<=0.) return;
    for (auto* Body:TInlineComponentArray<UStaticMeshComponent*>(this))
    {
        UStaticMesh* Original=Body->GetStaticMesh();
        if (!Original || Body==ThrusterDetail) continue;
        UStaticMesh* Rack=Eagle->RackModel(Original->GetFName());
        if (!Rack || !Body->SetStaticMesh(Rack)) continue;
        StandardBody=Original;
        CompactBody=Body;
        const FTransform Frame(GetActorQuat(),GetActorLocation(),FVector(Units));
        const auto Local=Body->GetComponentTransform().GetRelativeTransform(Frame);
        const FVector Size=Rack->GetBoundingBox().TransformBy(Local).GetSize();
        SetActorScale3D(GetActorScale3D()*AEagleShipActor::FitScale(Size));
        return;
    }
}

void AMissileActor::BeginSimulationFlight(bool bIgnited)
{
    MissileFlightPresentation::Release(this);
    SetLifeSpan(0.f);
    bInFlight = true;
    if(bUseNativeExhaust && NativeTrailSystem)TrailComponent->SetAsset(NativeTrailSystem);
    AlignImportedMeshes();
    UpdateThrusterDetail();
    PositionTrail();
    if (bIgnited) IgniteSimulationTrail();
}

void AMissileActor::IgniteSimulationTrail()
{
    SetSimulationExhaust(true,false,1.f);
}

void AMissileActor::SetSimulationExhaust(bool bBurning,bool bPaused,float TimeDilation)
{
    if(!TrailComponent)return;
    const bool Active=bInFlight && bEnableTrail && bBurning && TrailComponent->GetAsset();
    TrailComponent->SetVisibility(Active);TrailComponent->SetHiddenInGame(!Active);
    TrailComponent->SetPaused(bPaused);
    TrailComponent->SetCustomTimeDilation(FMath::IsFinite(TimeDilation)?FMath::Clamp(TimeDilation,0.f,20.f):1.f);
    if(Active && !TrailComponent->IsActive())
    {
        TrailComponent->SetFloatParameter(TEXT("EnginePower"),1.f);
        TrailComponent->SetFloatParameter(TEXT("Throttle"),100.f);
        TrailComponent->SetFloatParameter(TEXT("ThrottleRequest"),100.f);
        TrailComponent->SetFloatParameter(TEXT("User.Emissive_Boost"),5.0f);
        TrailComponent->SetFloatParameter(TEXT("User.Thrusters_SpawnRate"),650.f);
        TrailComponent->SetFloatParameter(TEXT("User.EnergyCore_SpawnRate"),250.f);
        TrailComponent->Activate(true);
    }
    else if(!Active && TrailComponent->IsActive())TrailComponent->DeactivateImmediate();
}

void AMissileActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (TrailComponent) TrailComponent->DeactivateImmediate();
    Super::EndPlay(EndPlayReason);
}
