#include "ShipyardActor.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "ProductionCatalog.h"
#include "Ship.h"

AShipyardActor::AShipyardActor()
{
    CargoPods = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("YardCargoPods"));
    CargoPods->SetupAttachment(HullMesh);
    CargoPods->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    CargoPods->SetCanEverAffectNavigation(false);
    CargoPods->SetCastShadow(false);
    CargoPods->SetCullDistances(80000,100000);
    CargoPods->SetWorldPositionOffsetDisableDistance(18000);
    CargoPods->SetNumCustomDataFloats(1);
    MaintenanceBots = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("YardMaintenanceBots"));
    MaintenanceBots->SetupAttachment(HullMesh);
    MaintenanceBots->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    MaintenanceBots->SetCanEverAffectNavigation(false);
    MaintenanceBots->SetCastShadow(false);
    MaintenanceBots->SetCullDistances(22000,30000);
    MaintenanceBots->SetWorldPositionOffsetDisableDistance(12000);
}

FString AShipyardActor::YardVariant(const FString& Name)
{
    if (Name.Equals(TEXT("Jarnell Fleet Repair Dock One"), ESearchCase::IgnoreCase) ||
        Name.Equals(TEXT("Jarnell Fleet Repair Dock Two"), ESearchCase::IgnoreCase))
        return TEXT("AllianceRepair");
    // Ownership comes from the facility catalog. Combat IFF depends on the observer.
    const auto& Sites = SSWProductionCatalog::Facilities();
    const auto* Site = Sites.Find(FName(*Name, FNAME_Find));
    if (!Site)
        for (const auto& Pair : Sites)
            if (Pair.Value.Facility.Equals(Name, ESearchCase::IgnoreCase))
            {
                Site = &Pair.Value;
                break;
            }
    if (!Site || Site->ServiceProfile != TEXT("Shipyard")) return {};
    if (Site->Facility == TEXT("Lornas Fleet Yards")) return TEXT("Lornas");
    if (!Site->Empire.Equals(TEXT("Terellian Alliance"), ESearchCase::IgnoreCase)) return {};
    if (Site->Facility == TEXT("Jarnell Fleet Construction Yard")) return TEXT("Jarnell");
    if (Site->Facility == TEXT("Organon Motives Repair Yard")) return TEXT("Thrale");
    return TEXT("AllianceShipyard");
}

void AShipyardActor::ApplyYardVisual(const FString& Name)
{
    const auto* Template = GetClass()->GetDefaultObject<AShipyardActor>()->HullMesh;
    if (!HullMesh || !Template || !Template->GetStaticMesh()) return;

    UStaticMesh* Original = Template->GetStaticMesh();
    UStaticMesh* Mesh = Original;
    FTransform Local = Template->GetRelativeTransform();
    const FString Variant = YardVariant(Name);
    if (!Variant.IsEmpty())
    {
        const FString Asset = Variant == TEXT("AllianceShipyard") ? TEXT("AllianceOrbitalYard") : Variant;
        const FString Path = FString::Printf(TEXT("/Game/Models/Shipyard/SM_%s.SM_%s"), *Asset, *Asset);
        if (auto* Yard = LoadObject<UStaticMesh>(nullptr, *Path))
        {
            // Fit the largest yard to the existing clearance envelope.
            const double Size = Variant == TEXT("Jarnell") ? 1.0 :
                Variant == TEXT("AllianceShipyard") ? 0.83 :
                Variant == TEXT("Lornas") ? 0.72 :
                Variant == TEXT("Thrale") ? 0.64 : 0.60;
            const FBoxSphereBounds OldBounds = Original->GetBounds();
            const FBoxSphereBounds NewBounds = Yard->GetBounds();
            if (NewBounds.SphereRadius > UE_SMALL_NUMBER)
            {
                // Keep the previous station center and clearance envelope.
                const FVector Center = Local.TransformPosition(OldBounds.Origin);
                Local.SetScale3D(Local.GetScale3D() * (Size * OldBounds.SphereRadius / NewBounds.SphereRadius));
                Local.SetTranslation(Center - Local.TransformVector(NewBounds.Origin));
                Mesh = Yard;
            }
        }
    }
    HullMesh->SetRelativeTransform(Local);
    if (HullMesh->GetStaticMesh() != Mesh)
    {
        HullMesh->EmptyOverrideMaterials();
        SetHullMesh(Mesh);
    }

    CargoPods->ClearInstances();
    MaintenanceBots->ClearInstances();
    if (Mesh == Original) return;
    UStaticMesh* Pod = LoadObject<UStaticMesh>(nullptr,TEXT("/Game/Models/CargoPod/SM_CargoPod.SM_CargoPod"));
    if (!Pod) return;
    CargoPods->SetStaticMesh(Pod);
    auto* Bot = LoadObject<UStaticMesh>(nullptr,TEXT("/Game/Models/MaintenanceBot/SM_MaintenanceBot.SM_MaintenanceBot"));
    if (Bot) MaintenanceBots->SetStaticMesh(Bot);
    const FBoxSphereBounds Bounds = Mesh->GetBounds();
    const FVector Scale = Local.GetScale3D().GetAbs();
    // Stage two service craft alongside the outer rail, clear of the approach.
    for (const double Side : {-1.,1.})
    {
        const FVector Offset(Bounds.BoxExtent.X + 450.0 / FMath::Max(Scale.X, .001),
            Side * Bounds.BoxExtent.Y * .48, 0.);
        const int32 PodIndex = CargoPods->AddInstance(FTransform(FRotator(0.,Side * 90.,0.), Bounds.Origin + Offset,
            FTransform::GetSafeScaleReciprocal(Scale)));
        CargoPods->SetCustomDataValue(PodIndex,0,1.f,true);
        if (Bot)
        {
            const FVector Position(-Bounds.BoxExtent.X - 180. / FMath::Max(Scale.X, .001),
                Side * Bounds.BoxExtent.Y * .35, Bounds.BoxExtent.Z*.1);
            MaintenanceBots->AddInstance(FTransform(FRotator(0,180,0),Bounds.Origin + Position,
                FTransform::GetSafeScaleReciprocal(Scale)));
        }
    }
}

void AShipyardActor::BindRuntimeShip(Ship* InShip)
{
    if (InShip && GetNetMode() != NM_DedicatedServer)
        ApplyYardVisual(UTF8_TO_TCHAR(InShip->GetName()));
    Super::BindRuntimeShip(InShip);
}
