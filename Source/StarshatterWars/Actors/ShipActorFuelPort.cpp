#include "ShipActor.h"
#include "Camera.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "NativeShipGeometry.h"
#include "OrionShipActor.h"
#include "ProceduralMeshComponent.h"
#include "Ship.h"
#include "ShipDesign.h"

namespace
{
    // Radius and height of a capped socket, in units of its outer radius.
    const FVector2D Flange[] = {{1., -.22}, {1., .04}, {.88, .22}, {.70, .22}, {.60, .04}};
    const FVector2D Cap[] = {{.60, .04}, {.48, .09}, {0., .09}};

    void BuildRing(UProceduralMeshComponent& Mesh, int32 Section, TConstArrayView<FVector2D> Profile)
    {
        constexpr int32 Sides = 16;
        TArray<FVector> Vertices, Normals;
        TArray<FVector2D> UVs;
        TArray<int32> Triangles;
        for (int32 Ring = 0; Ring + 1 < Profile.Num(); ++Ring)
        {
            const FVector2D Edge = (Profile[Ring + 1] - Profile[Ring]).GetSafeNormal();
            const int32 Base = Vertices.Num();
            for (int32 Side = 0; Side <= Sides; ++Side)
            {
                const double Angle = 2.0 * UE_PI * Side / Sides;
                const FVector Direction(FMath::Cos(Angle), FMath::Sin(Angle), 0.);
                for (int32 Rim = 0; Rim < 2; ++Rim)
                {
                    const auto& Point = Profile[Ring + Rim];
                    Vertices.Add(Direction * Point.X + FVector::UpVector * Point.Y);
                    Normals.Add(Direction * Edge.Y - FVector::UpVector * Edge.X);
                    UVs.Add(FVector2D(double(Side) / Sides, Rim));
                }
                if (Side < Sides)
                {
                    const int32 A = Base + 2 * Side;
                    Triangles.Append({A, A + 1, A + 2});
                    if (Profile[Ring + 1].X > 0.) Triangles.Append({A + 2, A + 1, A + 3});
                }
            }
        }
        Mesh.CreateMeshSection(Section, Vertices, Triangles, Normals, UVs,
            TArray<FColor>(), TArray<FProcMeshTangent>(), false);
    }
}

FName AShipActor::FuelPortCargoItem(EShipFuelService Service)
{
    return Service == EShipFuelService::Aviation ? FName(TEXT("thruster propellant")) : FName(TEXT("fusion propellant"));
}

void AShipActor::RefreshFuelPort()
{
    FuelPortPoses.Reset();
    for (const auto& Entry : FuelPortMeshes)
        if (auto* Mesh = Entry.Value.Get()) Mesh->SetVisibility(false);
    const auto* Vessel = GetRuntimeShip();
    const ShipDesign* Design = Vessel ? Vessel->Design() : PreparedLaunchDesign;
    if (!Design || !HullMesh || !HullMesh->GetStaticMesh()) return;
    const FName DesignName(UTF8_TO_TCHAR(Design->name));
    if (DesignName == TEXT("CameraPod") || DesignName.ToString().StartsWith(TEXT("Hulk-"))) return;
    const auto Type = static_cast<CLASSIFICATION>(Design->type);
    const uint32 TypeMask = static_cast<uint32>(Type);
    const bool bFlightCraft = (TypeMask & static_cast<uint32>(CLASSIFICATION::DROPSHIPS)) || Type == CLASSIFICATION::SWACS;
    if (!bFlightCraft && (!(TypeMask & static_cast<uint32>(CLASSIFICATION::STARSHIPS)) ||
        Type == CLASSIFICATION::STATION || Type == CLASSIFICATION::FARCASTER))
        return;

    const bool bOrion = IsA<AOrionShipActor>();
    const bool bAviationTanker = DesignName == TEXT("IM1906");
    if (!NativeGeometry) NativeGeometry = MakeShared<FNativeShipGeometry>();
    const FTransform Hull = HullMesh->GetComponentTransform();
    const FTransform SimHull = GetSimulationPartTransform(*HullMesh);
    const FBoxSphereBounds Bounds = HullMesh->CalcBounds(SimHull);
    if (Bounds.BoxExtent.Y <= UE_SMALL_NUMBER) return;
    const FVector ShipRight = GetActorRightVector();
    const auto ToWorld = [&](const FVector& Metres) {
        return GetActorLocation() + GetActorQuat().RotateVector(Metres * PresentationUnitsPerMeter);
    };

    for (const auto Service : {EShipFuelService::Propulsion, EShipFuelService::Aviation})
    {
        const bool bAviation = Service == EShipFuelService::Aviation;
        if (!bOrion && !bAviationTanker && bFlightCraft != bAviation) continue;
        FName Socket = bAviation ? TEXT("AviationFuelPort") : TEXT("PropulsionFuelPort");
        if (!bOrion && !bAviationTanker && !HullMesh->DoesSocketExist(Socket)) Socket = TEXT("FuelPort");
        FVector Surface, Normal;
        if (HullMesh->DoesSocketExist(Socket))
        {
            const FTransform Authored = HullMesh->GetSocketTransform(Socket);
            Surface = Authored.GetLocation();
            Normal = Authored.GetUnitAxis(EAxis::Z);
        }
        else
        {
            double Side = bOrion && !bAviation ? -1. : 1.;
            if (const auto* Bay = FindComponentByTag<UStaticMeshComponent>(TEXT("FleetCargoFacilities"));
                Bay && Bay->DoesSocketExist(TEXT("DeckExit")) && Bay->DoesSocketExist(TEXT("DeckSurface")))
            {
                const FVector Mouth = Bay->GetSocketLocation(TEXT("DeckExit"));
                const FVector Pad = Bay->GetSocketLocation(TEXT("DeckSurface"));
                Side = FVector::DotProduct(Mouth - Pad, ShipRight) > 0. ? -1. : 1.;
            }
            Normal = ShipRight * Side;
            const double Forward = (bOrion || bAviationTanker) && !bAviation ? -.24 : .23;
            const FVector Candidate = Bounds.Origin + FVector(Bounds.BoxExtent.X * Forward, 0., Bounds.BoxExtent.Z * .12);
            const double Reach = Bounds.BoxExtent.Y * 1.5 * PresentationUnitsPerMeter;
            if (!NativeGeometry->ProjectHullPort(*this, ToWorld(Candidate), Normal, Reach, Surface, true) &&
                !NativeGeometry->ProjectHullPort(*this, ToWorld(Bounds.Origin), Normal, Reach, Surface, true))
            {
                if (!NativeGeometry->FindHullSurface(*this, ToWorld(Candidate + FVector(0., Side * Bounds.BoxExtent.Y, 0.)), Surface, Normal))
                    continue;
            }
            else
            {
                FVector Nearest, FaceNormal;
                if (NativeGeometry->FindHullSurface(*this, Surface, Nearest, FaceNormal) &&
                    FVector::DotProduct(FaceNormal, Normal) > .35)
                    Normal = FaceNormal;
            }
        }

        const double RadiusMetres = bFlightCraft ? .24 : bAviation ? .72 : 1.0;
        const double Radius = RadiusMetres * PresentationUnitsPerMeter;
        const FQuat Rotation = FRotationMatrix::MakeFromZ(Normal).ToQuat();
        const FTransform Port(Rotation, Surface, FVector(Radius));
        const FTransform Local = Port.GetRelativeTransform(Hull);
        FuelPortPoses.Add(Service, Local);

        if (GetNetMode() == NM_DedicatedServer) continue;
        auto& Entry = FuelPortMeshes.FindOrAdd(Service);
        auto* Panel = Entry.Get();
        if (!Panel)
        {
            Panel = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
            Panel->ComponentTags.Add(bAviation ? TEXT("AviationFuelPort") : TEXT("PropulsionFuelPort"));
            Panel->SetupAttachment(HullMesh);
            Panel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Panel->SetGenerateOverlapEvents(false);
            Panel->SetCanEverAffectNavigation(false);
            Panel->SetCastShadow(false);
            BuildRing(*Panel, 0, Flange);
            BuildRing(*Panel, 1, Cap);
            constexpr auto Titanium = TEXT("/Game/Models/Orion/Equipment/LowerDeckIndustrial/OrionFuelTitanium.OrionFuelTitanium");
            constexpr auto Amber = TEXT("/Game/Models/Orion/Equipment/LowerDeckIndustrial/OrionFuelSafetyAmber.OrionFuelSafetyAmber");
            constexpr auto Gunmetal = TEXT("/Game/Models/Orion/Equipment/LowerDeckIndustrial/OrionFuelGunmetal.OrionFuelGunmetal");
            Panel->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, bAviation ? Amber : Titanium));
            Panel->SetMaterial(1, LoadObject<UMaterialInterface>(nullptr, Gunmetal));
            AddInstanceComponent(Panel);
            Panel->RegisterComponent();
            Entry = Panel;
        }
        Panel->SetRelativeTransform(Local);
        Panel->SetVisibility(true);
    }
}

bool AShipActor::GetFuelPort(EShipFuelService Service, const Camera& Frame, FVector& Connection, FVector& Outward) const
{
    const auto* Local = FuelPortPoses.Find(Service);
    if (!Local || !HullMesh) return false;
    const FTransform Port = *Local * GetSimulationPartTransform(*HullMesh);
    const auto ToLegacy = [&](const FVector& Point) {
        return Frame.vpn() * Point.X + Frame.vrt() * Point.Y + Frame.vup() * Point.Z;
    };
    Connection = Frame.Pos() + ToLegacy(Port.TransformPosition(FVector(0., 0., .09)));
    Outward = ToLegacy(Port.GetUnitAxis(EAxis::Z)).GetSafeNormal();
    return !Connection.ContainsNaN() && !Outward.IsNearlyZero();
}
