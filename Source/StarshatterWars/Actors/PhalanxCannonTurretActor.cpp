#include "PhalanxCannonTurretActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "UObject/ConstructorHelpers.h"
#include "Ship.h"
#include "ShipActor.h"
#include "ShipWeaponMountComponent.h"
APhalanxCannonTurretActor::APhalanxCannonTurretActor()
{
    WeaponType=TEXT("Phalanx Cannon");
    LegacyGunModel=TEXT("PhalanxCannonTurret");
    LegacyBaseModel=TEXT("");
    LegacyModelScale=0.3f;
    BaseAxis=0;
    LegacyMuzzles.Add(FVector(16.00638,-.04213,128.00925));
    LegacyMuzzles.Add(FVector(-16.00913,-.04213,128.00925));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> CaseMesh(TEXT("/Game/Models/Weapons/Turret/PhalanxCannon/SM_PhalanxHousing.SM_PhalanxHousing"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Tube(TEXT("/Game/Models/Weapons/Turret/PhalanxCannon/SM_PhalanxSlide.SM_PhalanxSlide"));
    Housing = CaseMesh.Object;
    for (int32 I=0; I<2; ++I)
    {
        auto* Part=CreateDefaultSubobject<UStaticMeshComponent>(I ? TEXT("PortSlide") : TEXT("StarboardSlide"));
        Slides[I]=Part;
        Part->SetupAttachment(GunPivot);
        Part->SetStaticMesh(Tube.Object);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
        Part->SetCastShadow(false);
    }
}

void APhalanxCannonTurretActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    const bool Complete=Housing && Slides[0]->GetStaticMesh() && LegacyMuzzles.Num()==2;
    if (Complete)
    {
        GunMesh->SetStaticMesh(Housing);
        GunMesh->EmptyOverrideMaterials();
        GunMesh->SetRelativeTransform(FTransform::Identity);
    }
    for (int32 I=0; I<2; ++I)
    {
        Slides[I]->SetVisibility(Complete);
        if (!Complete) continue;
        const FVector P=LegacyMuzzles[I];
        Rest[I]=FVector(P.Z-128.009,P.X,P.Y);
        Slides[I]->SetRelativeLocation(Rest[I]);
    }
}

double APhalanxCannonTurretActor::Stroke(double Age)
{
    if (Age<0. || Age>=.175) return 0.;
    const double T=Age<.033 ? Age/.033 : (.175-Age)/.142;
    return 12.*T*T*(3.-2.*T);
}

void APhalanxCannonTurretActor::NotifyRelease(const Ship& OwnerShip,const Weapon& Mount,int32 Index)
{
    if (Index<0 || Index>=2 || !IsInGameThread()) return;
    auto* Hull=OwnerShip.GetNativePresentation();
    if (!Hull) return;
    for (const auto& Point:Hull->NativeWeaponHardpoints)
    {
        auto* Hardpoint=Cast<UShipWeaponMountComponent>(Point.Get());
        if (!Hardpoint || Hardpoint->RuntimeWeapon!=&Mount) continue;
        if (auto* Gun=Cast<APhalanxCannonTurretActor>(Hardpoint->GetTurretVisualActor()))
        {
            Gun->Release[Index]=Gun->GetWorld()->GetTimeSeconds();
            Gun->Moving=true;
        }
        break;
    }
}

void APhalanxCannonTurretActor::UpdateSlides()
{
    if (!Moving) return;
    const double Now=GetWorld()->GetTimeSeconds();
    Moving=false;
    for (int32 I=0; I<2; ++I)
    {
        if (Release[I]<0.) continue;
        const double Age=Now-Release[I];
        Slides[I]->SetRelativeLocation(Rest[I]-FVector(Stroke(Age),0,0));
        if (Age>=.175 || Age<0.) Release[I]=-1.;
        else Moving=true;
    }
}
