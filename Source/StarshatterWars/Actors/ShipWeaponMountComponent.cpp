#include "ShipWeaponMountComponent.h"
#include "EagleShipActor.h"
#include "WeaponBlueprintResolver.h"
#include "ShipStorePresentation.h"
#include "Weapon.h"
#include "WeaponDesign.h"
#include "WeaponPresentationFrame.h"
#include "BoltWeaponActor.h"
#include "BeamWeaponActor.h"
#include "TurretCatalog.h"
#include "TurretActor.h"

UShipWeaponMountComponent::UShipWeaponMountComponent()
{
    bEditableWhenInherited=true;
    PrimaryComponentTick.bCanEverTick=false;
}

void UShipWeaponMountComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    if(LauncherVisual){LauncherVisual->DestroyComponent();LauncherVisual=nullptr;}
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UShipWeaponMountComponent::ConfigureProjectileBlueprint(const FString& DefaultPath)
{
    FSoftObjectPath Path(DefaultPath);
    if (ProjectileBlueprint.IsNull() || ProjectileBlueprint.ToSoftObjectPath() == AutoProjectileBlueprint)
        ProjectileBlueprint = TSoftClassPtr<AActor>(Path);
    AutoProjectileBlueprint = Path;
}
UClass* UShipWeaponMountComponent::ResolveProjectileClass() const
{
    return ProjectileBlueprint.LoadSynchronous();
}

void UShipWeaponMountComponent::ConfigureTurretVisual(FName Type)
{
    // Older ship BPs placed fired-projectile actors in the gun/store slot.
    // Preserve their projectile choice, but never display an unfired energy bolt.
    UClass* MountedClass=GetChildActorClass();
    if(MountedClass && (MountedClass->IsChildOf(ABoltWeaponActor::StaticClass()) || MountedClass->IsChildOf(ABeamWeaponActor::StaticClass())))
    {
        if(ProjectileBlueprint.IsNull()) ProjectileBlueprint=TSoftClassPtr<AActor>(MountedClass);
        SetChildActorClass(nullptr);
    }
    UClass* OldAuto=AutoTurretClass.Get();
    const auto Default=TurretCatalog::VisualClass(Type);
    if(!TurretBlueprint || TurretBlueprint==AutoTurretClass)TurretBlueprint=Default;
    AutoTurretClass=Default;
    UClass* Class=TurretBlueprint.Get();
    if(bLoadoutHardpoint)
    {
        // Launchers can coexist with carried stores; never replace a missile actor.
        if(!Class && LauncherVisual){LauncherVisual->DestroyComponent();LauncherVisual=nullptr;}
        if(Class && !LauncherVisual && GetOwner() && GetWorld())
        {
            LauncherVisual=NewObject<UChildActorComponent>(GetOwner(),NAME_None,RF_Transient);
            GetOwner()->AddInstanceComponent(LauncherVisual);LauncherVisual->SetupAttachment(this);
            LauncherVisual->SetChildActorClass(Class);LauncherVisual->RegisterComponent();
        }
        else if(LauncherVisual && LauncherVisual->GetChildActorClass()!=Class)LauncherVisual->SetChildActorClass(Class);
    }
    else if(!GetChildActorClass() || GetChildActorClass()==OldAuto)SetChildActorClass(Class);
    if(auto* Visual=GetTurretVisualActor())Visual->ApplyWeaponDefinition(Type);
}
ATurretActor* UShipWeaponMountComponent::GetTurretVisualActor() const
{
    return Cast<ATurretActor>(bLoadoutHardpoint?(LauncherVisual?LauncherVisual->GetChildActor():nullptr):GetChildActor());
}

void UShipWeaponMountComponent::BindRuntimeWeapon(Weapon* InWeapon,FName InWeaponName,FName InWeaponType)
{
    if (RuntimeWeapon != InWeapon) ClearRuntimeWeapon();
    if (InWeapon && InWeapon->Design() && !InWeapon->Design()->primary
        && (!GetChildActorClass() || GetChildActorClass() == ResolvedStoreClass.Get()))
    {
        if (UClass* Class = WeaponBlueprintResolver::Resolve(
            ANSI_TO_TCHAR(InWeapon->Design()->model.data()), ANSI_TO_TCHAR(InWeapon->Design()->name.data())))
        {
            SetChildActorClass(Class);
            ResolvedStoreClass = Class;
        }
    }
    if (InWeapon && InWeapon->Design())
    {
        const WeaponDesign* Design = InWeapon->Design();
        if (Design->projectile.length())
            ConfigureProjectileBlueprint(WeaponBlueprintResolver::ProjectileClassPath(ANSI_TO_TCHAR(Design->projectile.data())));
        else if (Design->primary && !Design->beam)
            ConfigureProjectileBlueprint(ABoltWeaponActor::BlueprintPathForWeapon(InWeaponType.ToString()));
        else if (!Design->primary)
            if (UClass* Class = WeaponBlueprintResolver::Resolve(ANSI_TO_TCHAR(Design->model.data()), InWeaponType.ToString()))
                ConfigureProjectileBlueprint(Class->GetPathName());
    }
    if(InWeapon)ConfigureTurretVisual(InWeaponType);
    RuntimeWeapon=InWeapon;
    RuntimeWeaponName=InWeaponName;
    RuntimeWeaponType=InWeaponType;
    UpdateRuntimeStore();
}

void UShipWeaponMountComponent::ClearRuntimeWeapon()
{
    if (bRuntimeAimApplied) SetRelativeRotation(RestMountRotation);
    bRuntimeAimApplied = false;
    if (ResolvedStoreClass.IsValid() && GetChildActorClass() == ResolvedStoreClass.Get())
        SetChildActorClass(nullptr);
    ResolvedStoreClass.Reset();
    if(LauncherVisual){LauncherVisual->DestroyComponent();LauncherVisual=nullptr;}
    RuntimeWeapon=nullptr;
    bCarriedStoreSpent = false;
    PresentedRounds = INDEX_NONE;
    RuntimeWeaponName=NAME_None;
    RuntimeWeaponType=NAME_None;
    UpdateRuntimeStore();
}

int32 UShipWeaponMountComponent::GetMuzzleCount() const
{
    return BarrelComponents.Num()>0 ? BarrelComponents.Num() : (LegacyMuzzles.Num()>0 ? LegacyMuzzles.Num() : 1);
}

FVector UShipWeaponMountComponent::GetMuzzleWorldLocation(int32 MuzzleIndex) const
{
    const auto* Turret = GetTurretVisualActor();
    const double Fit = Turret ? Turret->GetMountedVisualScale() : 1.0;
    if (BarrelComponents.IsValidIndex(MuzzleIndex) && BarrelComponents[MuzzleIndex])
        return FMath::Lerp(GetComponentLocation(), BarrelComponents[MuzzleIndex]->GetComponentLocation(), Fit);
    FVector ShipSpaceMuzzle=LegacyMuzzle;
    if (LegacyMuzzles.Num()>0)
    {
        const int32 SafeIndex=FMath::Clamp(MuzzleIndex,0,LegacyMuzzles.Num()-1);
        ShipSpaceMuzzle=LegacyMuzzles[SafeIndex];
    }
    const FVector LegacyDelta=ShipSpaceMuzzle-LegacyLocation;
    // Legacy local: X=right, Y=up, Z=forward
    // UE actor local: X=forward, Y=right, Z=up
    const FVector LocalFromStation(LegacyDelta.Z,LegacyDelta.X,LegacyDelta.Y);
    return GetComponentTransform().TransformPosition(LocalFromStation * Fit);
}

FTransform UShipWeaponMountComponent::GetMuzzleWorldTransform(int32 MuzzleIndex) const
{
    FTransform Result = BarrelComponents.IsValidIndex(MuzzleIndex) && BarrelComponents[MuzzleIndex]
        ? BarrelComponents[MuzzleIndex]->GetComponentTransform() : GetComponentTransform();
    Result.SetLocation(GetMuzzleWorldLocation(MuzzleIndex));
    return Result;
}

void UShipWeaponMountComponent::UpdateRuntimeAim(const Camera& SimShip, const FQuat& DisplayShip)
{
    // Fixed fighter gun/pylon placement must not be rotated by an aim camera.
    if (!RuntimeWeapon || bLoadoutHardpoint || !RuntimeWeapon->Design() || !RuntimeWeapon->Design()->turret.length()) return;
    if (!bRuntimeAimApplied) { RestMountRotation = GetRelativeRotation().Quaternion(); bRuntimeAimApplied = true; }
    const FQuat Aim = WeaponPresentationFrame::Display(RuntimeWeapon->GetTurretAimCamera(), SimShip, DisplayShip);
    // Set the world pose through the component transform so Unreal accounts
    // for reflected parents as well as their rotation.
    SetWorldRotation(Aim);
}

int32 UShipWeaponMountComponent::GetRemainingRounds() const
{
    return RuntimeWeapon ? FMath::Max(0, RuntimeWeapon->Ammo()) : 0;
}
int32 UShipWeaponMountComponent::GetStoreCapacity() const
{
    if (!RuntimeWeapon || !RuntimeWeapon->Design()) return 0;
    return RuntimeWeapon->Design()->nstores>0 ? RuntimeWeapon->GetTurretBarrelCount() :
        FMath::Max(0,RuntimeWeapon->Design()->ammo*RuntimeWeapon->GetTurretBarrelCount());
}
bool UShipWeaponMountComponent::IsStoreAvailable() const
{
    return RuntimeWeapon && RuntimeWeapon->GetAvailability()>1.0;
}
bool UShipWeaponMountComponent::HasCarriedStore() const
{
    return !bCarriedStoreSpent && GetRemainingRounds() > 0;
}

void UShipWeaponMountComponent::UpdateRuntimeStore()
{
    if (!bLoadoutHardpoint) return;
    // Primary guns retain their hull presentation even with an empty magazine.
    if (RuntimeWeapon && RuntimeWeapon->Design() && RuntimeWeapon->Design()->primary)
    {
        if (AActor* Gun = GetChildActor()) Gun->SetActorHiddenInGame(false);
        return;
    }
    const int32 Rounds = GetRemainingRounds();
    // The mesh is one exposed missile. Additional rounds can still be fired
    // from the station without putting the spent mesh back on the rail.
    if (PresentedRounds != INDEX_NONE && Rounds != PresentedRounds)
        bCarriedStoreSpent = Rounds < PresentedRounds;
    const int32 Capacity = GetStoreCapacity();
    const bool Available = IsStoreAvailable();
    AActor* Child = GetChildActor();
    // Empty missile stations should release their carried actor, rather than
    // retain an invisible child for the rest of the fighter's lifetime. Fired
    // missiles are separate world actors managed by the simulation shot.
    if (!HasCarriedStore() && Child)
    {
        DestroyChildActor();
        Child = nullptr;
    }
    else if (HasCarriedStore() && !Child && GetChildActorClass())
    {
        CreateChildActor();
        Child = GetChildActor();
    }
    if (Child) Child->SetActorHiddenInGame(!Available);
    if (PresentedRounds!=Rounds || PresentedCapacity!=Capacity || bPresentedAvailable!=Available || PresentedStore.Get()!=Child)
    {
        if (Child && PresentedStore.Get()!=Child)
            if (const auto* Eagle=Cast<AEagleShipActor>(GetOwner()))
                Eagle->FitCarriedStore(*this,*Child);
        PresentedRounds=Rounds; PresentedCapacity=Capacity; bPresentedAvailable=Available; PresentedStore=Child;
        if (Child && Child->GetClass()->ImplementsInterface(UShipStorePresentation::StaticClass()))
            IShipStorePresentation::Execute_UpdateStorePresentation(Child,Rounds,Capacity,Available);
    }
}
