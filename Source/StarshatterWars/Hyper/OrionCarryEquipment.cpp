#include "../StarshatterWarsCharacter.h"

#include "../Actors/OrionRangeScore.h"
#include "../OrionCharacterMovement.h"
#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/SpringArmComponent.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "TimerManager.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "StarshatterPlayerSubsystem.h"
#include "Components/PointLightComponent.h"
#include "Materials/MaterialInterface.h"

namespace OrionKit
{
    const FName ModuleTag(TEXT("Orion.Equipment.Module"));

    void RemoveModules(UMeshComponent* Item)
    {
        if (!Item) return;
        TArray<USceneComponent*> Children;
        Item->GetChildrenComponents(false, Children);
        for (auto* Child : Children)
            if (Child && Child->ComponentHasTag(ModuleTag))
                Child->DestroyComponent();
    }

    void UpdateModules(UMeshComponent* Item, const FOrionEquipmentPreset& Kit, bool bStowed)
    {
        RemoveModules(Item);
        if (!Kit.bDutyMarker && !Kit.bWorkLight) return;
        const FBoxSphereBounds Bounds = Item->CalcBounds(FTransform::Identity);
        const FVector Edge = Bounds.Origin + FVector(0,Bounds.BoxExtent.Y,0);
        if (Kit.bDutyMarker)
        {
            auto* Mesh = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
            auto* Finish = LoadObject<UMaterialInterface>(nullptr,
                TEXT("/Game/Models/Orion/Equipment/LowerDeckIndustrial/OrionIndustrialMarker.OrionIndustrialMarker"));
            if (Mesh && Finish)
            {
                auto* Badge = NewObject<UStaticMeshComponent>(Item->GetOwner(), NAME_None, RF_Transient);
                Badge->ComponentTags.Add(ModuleTag);
                Badge->SetStaticMesh(Mesh);
                Badge->SetMaterial(0, Finish);
                Badge->SetCastShadow(false);
                Badge->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Badge->SetCanEverAffectNavigation(false);
                Badge->SetupAttachment(Item);
                Badge->SetRelativeLocation(Edge);
                Badge->SetRelativeScale3D(FVector(.038,.006,.017));
                Badge->RegisterComponent();
            }
        }
        if (Kit.bWorkLight && !bStowed && !Kit.bSidearm)
        {
            auto* Light = NewObject<UPointLightComponent>(Item->GetOwner(), NAME_None, RF_Transient);
            Light->ComponentTags.Add(ModuleTag);
            Light->SetupAttachment(Item);
            Light->SetRelativeLocation(Edge);
            Light->SetIntensityUnits(ELightUnits::Lumens);
            Light->SetIntensity(320.f);
            Light->SetAttenuationRadius(320.f);
            Light->SetCastShadows(false);
            Light->RegisterComponent();
        }
    }
}

bool AStarshatterWarsCharacter::ApplyOrionEquipmentPreset(const FOrionEquipmentPreset& Preset)
{
    auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!Players || !Players->HasLoaded() || !CanChooseOrionCarryItem() ||
        (Preset.bSidearm && (Preset.bWorkLight || !CanCarryOrionSidearm()))) return false;
    auto& Profile = Players->GetMutablePlayerInfo();
    const auto Old = Profile.OrionEquippedModules;
    const bool bIssued = Profile.bOrionCarryItemIssued;
    const bool bWeapon = Profile.bOrionCarryWeaponSelected;
    const bool bStowed = Profile.bOrionCarryItemHolstered;
    Profile.OrionEquippedModules = Preset;
    if (!ConfigureOrionCarryItem(true, Preset.bSidearm))
    {
        Profile.OrionEquippedModules = Old;
        return false;
    }
    Profile.bOrionCarryItemIssued = true;
    Profile.bOrionCarryWeaponSelected = Preset.bSidearm;
    Profile.bOrionCarryItemHolstered = true;
    Players->MarkDirty();
    if (Players->SaveActivePlayerProgress()) return true;
    Profile.OrionEquippedModules = Old;
    Profile.bOrionCarryItemIssued = bIssued;
    Profile.bOrionCarryWeaponSelected = bWeapon;
    Profile.bOrionCarryItemHolstered = bStowed;
    if (!bIssued || !ConfigureOrionCarryItem(bStowed,bWeapon))
    {
        OrionKit::RemoveModules(OrionCarryItem);
        OrionCarryItem->DestroyComponent();
        OrionCarryItem = nullptr;
        bOrionCarryWeaponSelected = bWeapon;
        bOrionCarryItemHolstered = bStowed;
    }
    return false;
}

bool AStarshatterWarsCharacter::SetOrionCarryItemHolstered(bool bHolstered)
{
    return ConfigureOrionCarryItem(bHolstered, bOrionCarryWeaponSelected);
}

bool AStarshatterWarsCharacter::ConfigureOrionCarryItem(bool bHolstered, bool bWeapon)
{
    if (!bUseOrionWalkCamera || !HasOrionPilotBody() || (bWeapon && !CanCarryOrionSidearm()))
        return false;

    const bool bReplaceItem = !OrionCarryItem || bWeapon != bOrionCarryWeaponSelected;
    UMeshComponent* Item = OrionCarryItem;
    if (bReplaceItem)
    {
        if (bWeapon)
        {
            static const TSoftObjectPtr<USkeletalMesh> DefaultSidearm(FSoftObjectPath(
                TEXT("/Game/Models/Orion/Equipment/SK_OrionPPG.SK_OrionPPG")));
            USkeletalMesh* WeaponMesh = (OrionCarryWeaponMesh.IsNull() ? DefaultSidearm : OrionCarryWeaponMesh).LoadSynchronous();
            if (!WeaponMesh)
                return false;
            auto* Weapon = NewObject<USkeletalMeshComponent>(this, NAME_None, RF_Transient);
            Weapon->SetSkeletalMeshAsset(WeaponMesh);
            Item = Weapon;
        }
        else
        {
            static const TSoftObjectPtr<UStaticMesh> DefaultTool(FSoftObjectPath(
                TEXT("/Game/Models/Orion/RoomEquipment/SM_OrionCorridorExtinguisher.SM_OrionCorridorExtinguisher")));
            UStaticMesh* ToolMesh = (OrionCarryItemMesh.IsNull() ? DefaultTool : OrionCarryItemMesh).LoadSynchronous();
            if (!ToolMesh)
                return false;
            auto* Tool = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
            Tool->SetStaticMesh(ToolMesh);
            Item = Tool;
        }
        Item->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Item->RegisterComponent();
    }

    const ESSWEquipmentMount StowMount = bWeapon ? ESSWEquipmentMount::Hip : ESSWEquipmentMount::Back;
    const FTransform& HandOffset = bWeapon ? OrionWeaponHandOffset : OrionCarryHandOffset;
    const FTransform& StowOffset = bWeapon ? OrionWeaponStowOffset : OrionCarryStowOffset;
    if (!AttachEquipment(Item, bHolstered ? StowMount : ESSWEquipmentMount::RightHand,
        bHolstered ? StowOffset : HandOffset))
    {
        if (bReplaceItem)
            Item->DestroyComponent();
        return false;
    }

    if (bReplaceItem && OrionCarryItem)
    {
        OrionKit::RemoveModules(OrionCarryItem);
        OrionCarryItem->DestroyComponent();
    }
    if (auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr)
    {
        const auto& Kit = Players->GetPlayerInfo().OrionEquippedModules;
        OrionKit::UpdateModules(Item,Kit.bSidearm == bWeapon ? Kit : FOrionEquipmentPreset(),bHolstered);
    }
    OrionCarryItem = Item;
    if (bHolstered || !bWeapon)
        StopOrionGroundAim();
    bOrionCarryWeaponSelected = bWeapon;
    bOrionCarryItemHolstered = bHolstered;
    return true;
}

void AStarshatterWarsCharacter::RestoreOrionCarryItem()
{
    if (const auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
        Players && Players->GetPlayerInfo().bOrionCarryItemIssued)
    {
        const auto& Profile = Players->GetPlayerInfo();
        if (!ConfigureOrionCarryItem(Profile.bOrionCarryItemHolstered, Profile.bOrionCarryWeaponSelected)
            && Profile.bOrionCarryWeaponSelected)
            ConfigureOrionCarryItem(true, false);
    }
}

void AStarshatterWarsCharacter::ToggleOrionCarryItem()
{
    if (!IsLocallyControlled() || IsMoveInputIgnored() || !GetActivePoseAction().IsNone() || !IsOrionPilotDressed())
        return;

    if (SetOrionCarryItemHolstered(!bOrionCarryItemHolstered))
        SaveOrionCarrySelection();
}

bool AStarshatterWarsCharacter::CanChooseOrionCarryItem() const
{
    return bUseOrionWalkCamera && IsLocallyControlled() && !IsMoveInputIgnored()
        && GetActivePoseAction().IsNone() && IsOrionPilotDressed();
}

bool AStarshatterWarsCharacter::CanCarryOrionSidearm() const
{
    const auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    return Players && Players->GetPlayerInfo().CanOwnOrionSidearm()
        && !Players->GetPlayerInfo().bOrionSidearmInCabinSafe
        && Players->GetPlayerInfo().OwnedPersonalArms.Contains(TEXT("PersonalArms/OrionPPG"));
}

bool AStarshatterWarsCharacter::ChooseOrionCarryItem(bool bWeapon)
{
    if (!CanChooseOrionCarryItem() || !ConfigureOrionCarryItem(true, bWeapon))
        return false;

    SaveOrionCarrySelection();
    return true;
}

bool AStarshatterWarsCharacter::TransferOrionSidearmAtSafe()
{
    auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!CanChooseOrionCarryItem() || !Players || !Players->HasLoaded())
        return false;

    auto& Profile = Players->GetMutablePlayerInfo();
    if (!Profile.CanOwnOrionSidearm() || !Profile.OwnedPersonalArms.Contains(TEXT("PersonalArms/OrionPPG")))
        return false;

    const bool bDeposit = !Profile.bOrionSidearmInCabinSafe;
    const bool bWasWeapon = bOrionCarryWeaponSelected;
    const bool bWasHolstered = bOrionCarryItemHolstered;
    const bool bWasIssued = Profile.bOrionCarryItemIssued;
    const bool bSavedWeapon = Profile.bOrionCarryWeaponSelected;
    const bool bSavedHolstered = Profile.bOrionCarryItemHolstered;
    Profile.bOrionSidearmInCabinSafe = bDeposit;
    if ((!bDeposit || bWasWeapon) && !ConfigureOrionCarryItem(true, !bDeposit))
    {
        Profile.bOrionSidearmInCabinSafe = !bDeposit;
        return false;
    }

    Profile.bOrionCarryItemIssued = bWasIssued || !bDeposit;
    Profile.bOrionCarryWeaponSelected = bOrionCarryWeaponSelected;
    Profile.bOrionCarryItemHolstered = bOrionCarryItemHolstered;
    Players->MarkDirty();
    if (Players->SaveActivePlayerProgress())
        return true;

    Profile.bOrionSidearmInCabinSafe = !bDeposit;
    Profile.bOrionCarryItemIssued = bWasIssued;
    Profile.bOrionCarryWeaponSelected = bSavedWeapon;
    Profile.bOrionCarryItemHolstered = bSavedHolstered;
    if (bWasIssued || bWasWeapon)
        ConfigureOrionCarryItem(bWasHolstered, bWasWeapon);
    else if (OrionCarryItem)
    {
        OrionKit::RemoveModules(OrionCarryItem);
        OrionCarryItem->DestroyComponent();
        OrionCarryItem = nullptr;
        bOrionCarryWeaponSelected = bWasWeapon;
        bOrionCarryItemHolstered = bWasHolstered;
    }
    return false;
}

void AStarshatterWarsCharacter::SaveOrionCarrySelection()
{
    if (auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr)
    {
        auto& Profile = Players->GetMutablePlayerInfo();
        Profile.bOrionCarryItemIssued = true;
        Profile.bOrionCarryItemHolstered = bOrionCarryItemHolstered;
        Profile.bOrionCarryWeaponSelected = bOrionCarryWeaponSelected;
        Players->SaveActivePlayerProgress();
    }
}

void AStarshatterWarsCharacter::StartOrionGroundAim()
{
    if (!CanChooseOrionCarryItem() || !FollowCamera || OrionAimOriginalFov.IsSet())
        return;
    const bool bDrawn = bOrionCarryWeaponSelected && !bOrionCarryItemHolstered && OrionCarryItem;
    if (!bDrawn && !AOrionRangeScore::FindFiringLane(*this))
        return;

    OrionAimOriginalFov = FollowCamera->FieldOfView;
    FollowCamera->SetFieldOfView(FMath::Max(50.f, OrionAimOriginalFov.GetValue() - 15.f));
    if (bDrawn)
        if (auto* Movement = Cast<UOrionCharacterMovement>(GetCharacterMovement()))
            Movement->SetCameraRelativeStrafing(true);
}

void AStarshatterWarsCharacter::StopOrionGroundAim()
{
    if (OrionAimOriginalFov.IsSet())
        if (auto* Movement = Cast<UOrionCharacterMovement>(GetCharacterMovement()))
            Movement->SetCameraRelativeStrafing(bOrionFirstPerson || bOrionThirdPersonStrafe);
    if (FollowCamera && OrionAimOriginalFov.IsSet())
        FollowCamera->SetFieldOfView(OrionAimOriginalFov.GetValue());
    OrionAimOriginalFov.Reset();
}

bool AStarshatterWarsCharacter::IsOrionAimingSidearm() const
{
    return OrionAimOriginalFov.IsSet() && bOrionCarryWeaponSelected && !bOrionCarryItemHolstered &&
        IsValid(OrionCarryItem) && GetActivePoseAction().IsNone();
}

bool AStarshatterWarsCharacter::ApplyOrionSightView(float DeltaTime, FMinimalViewInfo& View)
{
    const bool bAiming = IsOrionAimingSidearm();
    OrionSightViewWeight = FMath::FInterpConstantTo(OrionSightViewWeight, bAiming ? 1.f : 0.f, DeltaTime, 7.f);
    if (OrionSightViewWeight <= 0.f || !OrionCarryItem || !bOrionCarryWeaponSelected || bOrionCarryItemHolstered)
        return false;

    const FVector Sight = OrionCarryItem->DoesSocketExist(TEXT("AimSocket"))
        ? OrionCarryItem->GetSocketLocation(TEXT("AimSocket"))
        : OrionCarryItem->GetComponentTransform().TransformPosition(OrionPPGSightOffset);
    const FVector DesiredEye = Sight - View.Rotation.Vector() * 28.0;
    const auto* Capsule = GetCapsuleComponent();
    const double EyeHeight = FMath::Clamp(double(BaseEyeHeight), 0.0, Capsule->GetScaledCapsuleHalfHeight() - 6.0);
    const FVector Eye = Capsule->GetComponentLocation() + GetActorUpVector() * EyeHeight;
    if (FVector::DistSquared(Eye, DesiredEye) > FMath::Square(95.0))
        return false;

    FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionSidearmSight), false, this);
    if (const auto* Appearance = OrionPilotAppearance.Get(); Appearance && Appearance->GetChildActor())
        Query.AddIgnoredActor(Appearance->GetChildActor());
    FHitResult Hit;
    const FVector Location = FMath::Lerp(View.Location, DesiredEye, OrionSightViewWeight);
    if (GetWorld()->SweepSingleByChannel(Hit, Eye, Location, FQuat::Identity, CameraBoom->ProbeChannel,
        FCollisionShape::MakeSphere(4.f), Query))
        return false;

    View.Location = Location;
    View.FOV = FMath::Lerp(View.FOV, 63.f, OrionSightViewWeight);
    View.PerspectiveNearClipPlane = 3.f;
    SetOrionCloseView(UsesOrionFirstPersonView() || OrionSightViewWeight > .60f, true);
    return true;
}

namespace
{
void TraceOrionSidearm(UWorld& World, FHitResult& Impact, const FVector& Origin, const FVector& End,
    const FCollisionQueryParams& Query)
{
    World.LineTraceSingleByChannel(Impact, Origin, End, ECC_Visibility, Query);
    FHitResult Bulkhead;
    // The ship uses this channel for its walkable hull and bulkhead colliders.
    if (World.LineTraceSingleByChannel(Bulkhead, Origin, End, ECC_GameTraceChannel1, Query)
        && (!Impact.bBlockingHit || Bulkhead.Distance < Impact.Distance))
    {
        Impact = Bulkhead;
    }
}

void PlayOrionSidearmEffects(UWorld& World, const FVector& Muzzle, const FVector& Direction,
    const FHitResult& Impact, bool bTraining)
{
    static const TSoftObjectPtr<UNiagaraSystem> Pulse(FSoftObjectPath(
        TEXT("/Game/Effects/Weapons/NS_SSW_Bolt_OrangeYellow.NS_SSW_Bolt_OrangeYellow")));
    static const TSoftObjectPtr<UNiagaraSystem> Sparks(FSoftObjectPath(
        TEXT("/Game/Beam_and_laserFX01/Particles/Niagara/NS_ky_hit01.NS_ky_hit01")));
    if (auto* System = Pulse.LoadSynchronous())
    {
        const FVector FlashLocation = Muzzle + Direction * FMath::Min(16.0,
            Impact.bBlockingHit ? Impact.Distance * .5 : 16.0);
        const FRotator Rotation = (-Direction).Rotation();
        if (auto* Flash = UNiagaraFunctionLibrary::SpawnSystemAtLocation(&World, System, FlashLocation, Rotation,
            FVector(.40), true, false))
        {
            Flash->SetVariableLinearColor(TEXT("User.Color"), bTraining
                ? FLinearColor(.35f, .78f, 1.f) : FLinearColor(1.f, .49f, .16f));
            Flash->SetVariableFloat(TEXT("User.Emissive_Boost"), 14.f);
            Flash->Activate(true);
            FTimerHandle Stop;
            World.GetTimerManager().SetTimer(Stop, FTimerDelegate::CreateWeakLambda(Flash, [Flash]()
            {
                Flash->DestroyComponent();
            }), .095f, false);
        }
    }

    if (Impact.bBlockingHit)
        if (auto* System = Sparks.LoadSynchronous())
            UNiagaraFunctionLibrary::SpawnSystemAtLocation(&World, System,
                Impact.ImpactPoint + Impact.ImpactNormal*2.0, Impact.ImpactNormal.Rotation(), FVector(.25));
}
}

void AStarshatterWarsCharacter::FireOrionGroundShot()
{
    AController* AimController = GetController();
    UWorld* World = GetWorld();
    if (!CanChooseOrionCarryItem() || !HasAuthority() || !World || !AimController || OrionActionMenu.IsValid()
        || World->GetTimeSeconds() < NextOrionGroundShot)
        return;

    FVector ViewOrigin;
    FRotator Aim;
    AimController->GetPlayerViewPoint(ViewOrigin, Aim);
    const FVector Direction = Aim.Vector();
    auto* Lane = AOrionRangeScore::FindFiringLane(*this);
    const bool bTrainingShot = Lane && Lane->AcceptsAim(Direction);
    const bool bDrawn = bOrionCarryWeaponSelected && !bOrionCarryItemHolstered && OrionCarryItem;
    if ((Lane && !bTrainingShot) || (!Lane && (!bDrawn || !CanCarryOrionSidearm())))
        return;

    NextOrionGroundShot = World->GetTimeSeconds() + 0.25;
    const FVector ShotOrigin = bDrawn && OrionCarryItem->DoesSocketExist(TEXT("Muzzle"))
        ? OrionCarryItem->GetSocketLocation(TEXT("Muzzle")) : GetPawnViewLocation();
    const FVector AimEnd = ViewOrigin + Direction * (bTrainingShot ? 2500.0 : 5000.0);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionSidearmShot), true, this);
    FHitResult ViewImpact;
    TraceOrionSidearm(*World, ViewImpact, ViewOrigin, AimEnd, Query);
    FHitResult Impact;
    TraceOrionSidearm(*World, Impact, ShotOrigin,
        ViewImpact.bBlockingHit ? ViewImpact.ImpactPoint + Direction * 5.0 : AimEnd, Query);
    PlayOrionSidearmEffects(*World, ShotOrigin, Direction, Impact, bTrainingShot);

    if (bTrainingShot)
        Lane->RecordShot(Impact);
    else if (AActor* HitActor = Impact.GetActor(); IsValid(HitActor))
        UGameplayStatics::ApplyPointDamage(HitActor, 18.f, Direction, Impact, AimController, this, nullptr);
    OnOrionSidearmShot(ShotOrigin, Impact);
}
