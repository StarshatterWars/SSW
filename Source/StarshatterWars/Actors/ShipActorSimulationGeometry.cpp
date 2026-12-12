#include "ShipActor.h"
#include "NativeShipGeometry.h"
#include "Camera.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

void AShipActor::SetPresentationUnitsPerMeter(double UnitsPerMeter)
{
    if (!FMath::IsFinite(UnitsPerMeter) || UnitsPerMeter <= UE_DOUBLE_SMALL_NUMBER ||
        UnitsPerMeter == PresentationUnitsPerMeter) return;
    SetActorScale3D(GetActorScale3D() * (UnitsPerMeter / PresentationUnitsPerMeter));
    PresentationUnitsPerMeter = UnitsPerMeter;
}

FTransform AShipActor::GetSimulationPartTransform(const USceneComponent& Part) const
{
    const FTransform RenderFrame(GetActorQuat(), GetActorLocation(), FVector(PresentationUnitsPerMeter));
    return Part.GetComponentTransform().GetRelativeTransform(RenderFrame);
}
bool AShipActor::GetCargoPort(const Camera& Frame, int32 Index, double CraftRadius, FVector& Berth, FVector& Outward) const
{
    static const FName Ports[] = {TEXT("CargoPortA"), TEXT("CargoPortB")};
    const auto* Facilities = FindComponentByTag<UStaticMeshComponent>(TEXT("FleetCargoFacilities"));
    if (!Facilities || !HullMesh || !HullMesh->GetStaticMesh() || Index < 0 || Index >= UE_ARRAY_COUNT(Ports) ||
        !FMath::IsFinite(CraftRadius) || CraftRadius < 0. || !Facilities->DoesSocketExist(Ports[Index]))
        return false;

    FVector Local = Facilities->GetSocketTransform(Ports[Index], RTS_Component).GetLocation();
    const double Sign = Local.X < 0. ? -1. : 1.;
    const FTransform SimHull = GetSimulationPartTransform(*HullMesh);
    const double LateralScale = FMath::Abs(SimHull.GetScale3D().X);
    if (LateralScale <= UE_DOUBLE_SMALL_NUMBER)
        return false;

    // Keep the approaching craft outside support arms and adjacent cargo tanks.
    const FBox Bounds = HullMesh->GetStaticMesh()->GetBounds().GetBox();
    const double Outboard = FMath::Max(Sign * Local.X, Sign > 0. ? Bounds.Max.X : -Bounds.Min.X);
    Local.X = Sign * (Outboard + (CraftRadius + 35.) / LateralScale);
    const auto ToLegacy = [&Frame](const FVector& V)
    {
        return Frame.vpn()*V.X + Frame.vrt()*V.Y + Frame.vup()*V.Z;
    };
    Berth = Frame.Pos() + ToLegacy(SimHull.TransformPosition(Local));
    Outward = ToLegacy(SimHull.TransformVectorNoScale(FVector(Sign,0,0))).GetSafeNormal();
    return !Berth.ContainsNaN() && !Outward.IsNearlyZero();
}
int32 AShipActor::QueryNativeHullRay(const Camera& Frame,const FVector& Origin,const FVector& Direction,double Length,FVector& Hit,Weapon*& HitWeapon)
{
    if (bRuntimePresentationDormant)
        UpdateTurretActors();
    if (!NativeGeometry)
        NativeGeometry = MakeShared<FNativeShipGeometry>();
    return NativeGeometry->Ray(*this, Frame, Origin, Direction, Length, Hit, HitWeapon);
}
int32 AShipActor::QueryNativeHullOverlap(const Camera& Frame,AShipActor& Other,const Camera& OtherFrame)
{
    if(!NativeGeometry) NativeGeometry=MakeShared<FNativeShipGeometry>();
    if(!Other.NativeGeometry) Other.NativeGeometry=MakeShared<FNativeShipGeometry>();
    return NativeGeometry->Overlap(*this,Frame,*Other.NativeGeometry,Other,OtherFrame);
}
bool AShipActor::GetSimulationWeaponMuzzle(const Camera& Frame,const Weapon* InWeapon,int32 Index,FVector& Position,Camera& MuzzleFrame)
{
    // Simulation may fire before the actor presentation tick; synchronize turret aim first.
    UpdateTurretActors();FTransform Muzzle;
    if(!GetRuntimeWeaponMuzzleTransform(InWeapon,Index,Muzzle)) return false;
    const FQuat Inverse=GetActorQuat().Inverse();
    auto ToSim=[&](const FVector& V){return Frame.vpn()*V.X+Frame.vrt()*V.Y+Frame.vup()*V.Z;};
    Position=Frame.Pos()+ToSim(Inverse.RotateVector(Muzzle.GetLocation()-GetActorLocation()) /
        GetPresentationUnitsPerMeter());
    const FVector Forward=ToSim(Inverse.RotateVector(Muzzle.GetRotation().GetAxisX())).GetSafeNormal();
    const FVector Up=ToSim(Inverse.RotateVector(Muzzle.GetRotation().GetAxisZ())).GetSafeNormal();
    const FVector Right=FVector::CrossProduct(Up,Forward).GetSafeNormal();
    if(Forward.IsNearlyZero() || Right.IsNearlyZero()) return false;
    MuzzleFrame.MoveTo(Position);MuzzleFrame.SetOrientation(Right,FVector::CrossProduct(Forward,Right).GetSafeNormal(),Forward);
    return true;
}
