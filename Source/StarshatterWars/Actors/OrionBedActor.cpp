#include "OrionBedActor.h"
#include "../Display/FleetRegister.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "Animation/AnimSequence.h"
#include "Components/SceneComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Canvas.h"
#include "Engine/CanvasRenderTarget2D.h"
#include "Engine/Engine.h"
#include "Components/SpotLightComponent.h"
#include "GameFramework/PlayerController.h"
#include "TimerSubsystem.h"
#include "Engine/GameInstance.h"
#include "UObject/ConstructorHelpers.h"

AOrionPoseAnchorActor::AOrionPoseAnchorActor()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("PoseMeshAnchor")));
}

FName AOrionPoseAnchorActor::GetFurniturePose(const UStaticMesh* Mesh)
{
    if (!Mesh)
        return NAME_None;
    const FString Name = Mesh->GetName();
    if (Name.Contains(TEXT("Chair")) || Name.Contains(TEXT("Seat"))
        || Name.Contains(TEXT("Stool")) || Name.Contains(TEXT("Sofa")) || Name.Contains(TEXT("Couch")))
        return TEXT("Sit");
    if (Name.Contains(TEXT("BunkBed")) || Name.Contains(TEXT("Mattress")) || Name.Contains(TEXT("BedFrame")))
        return TEXT("Sleep");
    return NAME_None;
}

FTransform AOrionPoseAnchorActor::GetFurniturePoseAnchor(
    const UStaticMesh* Mesh, const FTransform& Transform, float FloorZ)
{
    if (!Mesh)
        return Transform;
    const FBoxSphereBounds Bounds = Mesh->GetBounds();
    FVector Position = Transform.TransformPosition(Bounds.Origin);
    FQuat Rotation = Transform.GetRotation();
    if (GetFurniturePose(Mesh) == TEXT("Sleep"))
    {
        const bool bBunk = Mesh->GetName().Contains(TEXT("BunkBed"));
        const float Surface = bBunk ? Bounds.Origin.Z - Bounds.BoxExtent.Z * .5f
                                   : Bounds.Origin.Z + Bounds.BoxExtent.Z;
        Position.Z = Transform.TransformPosition(FVector(Bounds.Origin.X, Bounds.Origin.Y, Surface)).Z + 5.f;
        if (Bounds.BoxExtent.Y > Bounds.BoxExtent.X)
            Rotation *= FQuat(FVector::UpVector, UE_HALF_PI);
    }
    else
    {
        Position += Rotation.GetRightVector() * 30.33f;
        Position.Z = FloorZ + 2.f;
    }
    return FTransform(Rotation, Position);
}

FTransform AOrionBedActor::FitBedding(const UStaticMesh& Mesh, const FTransform& Transform,
    TConstArrayView<FVector> MattressCenters, bool bMovePillowToOppositeEnd)
{
    const FName Name = Mesh.GetFName();
    const auto MeshBounds = Mesh.GetBounds();
    const FVector Center = Transform.TransformPosition(MeshBounds.Origin);
    FTransform Placement = Transform;
    FVector Target = Center;
    const bool bFrame = Name == TEXT("SM_BedFrameV001") || Name == TEXT("SM_OrionQuartersBedFrame");
    if (Name == TEXT("SM_Mattress") || bFrame)
    {
        // Lengthen the frame and mattress together so the bedding clears both end panels.
        FVector Scale = Transform.GetScale3D();
        const int32 LengthAxis = MeshBounds.BoxExtent.X * FMath::Abs(Scale.X) >=
            MeshBounds.BoxExtent.Y * FMath::Abs(Scale.Y) ? 0 : 1;
        Scale[LengthAxis] *= 1.09;
        Placement.SetScale3D(Scale);
    }
    else if (Name == TEXT("SM_BedroomPillow") && bMovePillowToOppositeEnd)
    {
        const FVector* Nearest = nullptr;
        double BestDistance = FMath::Square(120.0);
        for (const FVector& Mattress : MattressCenters)
        {
            const double Distance = FVector::DistSquared(Center, Mattress);
            if (Distance < BestDistance)
            {
                Nearest = &Mattress;
                BestDistance = Distance;
            }
        }
        if (!Nearest)
            return Transform;
        Target = FVector(2.0 * Nearest->X - Center.X, 2.0 * Nearest->Y - Center.Y, Center.Z);
    }
    else if (Name != TEXT("SM_BedroomPillow"))
        return Transform;
    if (!bFrame)
        Placement.ConcatenateRotation(FQuat(FVector::UpVector, UE_PI));
    Placement.AddToTranslation(Target - Placement.TransformPosition(MeshBounds.Origin));
    return Placement;
}

AOrionBedActor::AOrionBedActor()
{
    PoseAction = TEXT("Sleep");
    static const ConstructorHelpers::FObjectFinder<UAnimSequence> SleepClip(
        TEXT("/Game/ThirdPerson/Animations/Orion/SSW_A_LaySide_Bed.SSW_A_LaySide_Bed"));
    PoseAnimation = SleepClip.Object;
}

namespace
{
void DrawBedLabel(UCanvas& Canvas, const FString& Text, FVector2D Position, float Scale)
{
    Canvas.K2_DrawText(GEngine->GetLargeFont(), Text, Position, FVector2D(Scale, Scale),
        FLinearColor(.44f, .88f, 1.f), 0.f, FLinearColor::Transparent, FVector2D::ZeroVector);
}

UCanvasRenderTarget2D* BindBedDisplay(UStaticMeshComponent& Frame, FName SlotName, int32 Width, int32 Height)
{
    const int32 Slot = Frame.GetMaterialIndex(SlotName);
    if (Slot == INDEX_NONE)
        return nullptr;
    UMaterialInstanceDynamic* Material = Frame.CreateDynamicMaterialInstance(Slot);
    if (!Material)
        return nullptr;
    auto* Target = UCanvasRenderTarget2D::CreateCanvasRenderTarget2D(&Frame,
        UCanvasRenderTarget2D::StaticClass(), Width, Height);
    if (Target)
        Material->SetTextureParameterValue(TEXT("BedDisplay"), Target);
    return Target;
}
}

void AOrionBedActor::ConfigureDisplays(UStaticMeshComponent& Frame)
{
    if (BedFrame.IsValid() || GetNetMode() == NM_DedicatedServer)
        return;
    BedFrame = &Frame;
    TemperatureDisplay = BindBedDisplay(Frame, TEXT("BedTemperature"), 256, 128);
    OverheadDisplay = BindBedDisplay(Frame, TEXT("BedOverhead"), 768, 192);
    if (TemperatureDisplay)
        TemperatureDisplay->OnCanvasRenderTargetUpdate.AddDynamic(this, &AOrionBedActor::DrawTemperature);
    if (OverheadDisplay)
        OverheadDisplay->OnCanvasRenderTargetUpdate.AddDynamic(this, &AOrionBedActor::DrawOverhead);

    ReadingLight = NewObject<USpotLightComponent>(this);
    ReadingLight->SetupAttachment(&Frame);
    const FBoxSphereBounds Bounds = Frame.GetStaticMesh()->GetBounds();
    ReadingLight->SetRelativeLocation(FVector(Bounds.Origin.X + Bounds.BoxExtent.X * .36,
        Bounds.Origin.Y, Bounds.Origin.Z + Bounds.BoxExtent.Z * .65));
    ReadingLight->SetRelativeRotation(FRotator(-90.f, 0.f, 0.f));
    ReadingLight->SetMobility(EComponentMobility::Movable);
    ReadingLight->SetIntensity(90.f);
    ReadingLight->SetAttenuationRadius(165.f);
    ReadingLight->SetInnerConeAngle(14.f);
    ReadingLight->SetOuterConeAngle(23.f);
    ReadingLight->SetCastShadows(false);
    ReadingLight->SetVisibility(false);
    ReadingLight->RegisterComponent();
    ClockDisplay = BindBedDisplay(Frame, TEXT("BedClock"), 384, 168);
    if (ClockDisplay)
        ClockDisplay->OnCanvasRenderTargetUpdate.AddDynamic(this, &AOrionBedActor::DrawClock);
    if (UGameInstance* Game = GetGameInstance())
        if (UTimerSubsystem* Clock = Game->GetSubsystem<UTimerSubsystem>())
        {
            Clock->OnUniverseSecond.AddUObject(this, &AOrionBedActor::UpdateClock);
            UpdateClock(Clock->GetUniverseTimeSeconds());
        }
    SetTemperatureSetpoint(TemperatureSetpoint);
}

void AOrionBedActor::SetTemperatureSetpoint(int32 Celsius)
{
    TemperatureSetpoint = FMath::Clamp(Celsius, 16, 30);
    if (TemperatureDisplay)
        TemperatureDisplay->UpdateResource();
    if (OverheadDisplay)
        OverheadDisplay->UpdateResource();
}

void AOrionBedActor::SetReadingLight(bool bEnabled)
{
    if (ReadingLight)
        ReadingLight->SetVisibility(bEnabled);
    if (OverheadDisplay)
        OverheadDisplay->UpdateResource();
}

void AOrionBedActor::DrawTemperature(UCanvas* Canvas, int32, int32)
{
    DrawBedLabel(*Canvas, TEXT("SET TEMP"), FVector2D(73, 14), 1.f);
    DrawBedLabel(*Canvas, FString::Printf(TEXT("<    %d C    >"), TemperatureSetpoint), FVector2D(12, 49), 1.6f);
}

void AOrionBedActor::DrawOverhead(UCanvas* Canvas, int32, int32)
{
    DrawBedLabel(*Canvas, FleetRegister::CarrierPanel().Label+TEXT(" / BERTH"), FVector2D(18, 18), 1.5f);
    DrawBedLabel(*Canvas, TEXT("CLIMATE SETPOINT"), FVector2D(18, 72), 1.1f);
    DrawBedLabel(*Canvas, FString::Printf(TEXT("%d C"), TemperatureSetpoint), FVector2D(18, 108), 2.f);
    DrawBedLabel(*Canvas, TEXT("READING LIGHT"), FVector2D(278, 72), 1.1f);
    DrawBedLabel(*Canvas, ReadingLight && ReadingLight->IsVisible() ? TEXT("ON") : TEXT("OFF"), FVector2D(278, 108), 2.f);
    DrawBedLabel(*Canvas, TEXT("DUTY CYCLE"), FVector2D(538, 72), 1.1f);
    DrawBedLabel(*Canvas, bDayWatch ? TEXT("DAY WATCH") : TEXT("NIGHT WATCH"), FVector2D(538, 108), 1.45f);
}

void AOrionBedActor::DrawClock(UCanvas* Canvas, int32, int32)
{
    const UGameInstance* Game = GetGameInstance();
    const UTimerSubsystem* Clock = Game ? Game->GetSubsystem<UTimerSubsystem>() : nullptr;
    if (!Clock || !GEngine)
        return;
    const FDateTime Now = Clock->GetUniverseDateTime();
    static const TCHAR* const Months[] = {
        TEXT("Jan"), TEXT("Feb"), TEXT("Mar"), TEXT("Apr"), TEXT("May"), TEXT("Jun"),
        TEXT("Jul"), TEXT("Aug"), TEXT("Sep"), TEXT("Oct"), TEXT("Nov"), TEXT("Dec")
    };
    const FString Date = FString::Printf(TEXT("%02d %s %04d"), Now.GetDay(), Months[Now.GetMonth() - 1], Now.GetYear());
    const FString Time = Now.ToString(TEXT("%H:%M:%S Z"));
    Canvas->K2_DrawText(GEngine->GetLargeFont(), Date, FVector2D(192, 48), FVector2D(2.4, 2.4),
        FLinearColor(.25f, .95f, .80f), 0.f, FLinearColor::Transparent, FVector2D::ZeroVector, true, true);
    Canvas->K2_DrawText(GEngine->GetLargeFont(), Time, FVector2D(192, 119), FVector2D(2.4, 2.4),
        FLinearColor(.25f, .95f, .80f), 0.f, FLinearColor::Transparent, FVector2D::ZeroVector, true, true);
}

void AOrionBedActor::UpdateClock(uint64)
{
    const UGameInstance* Game = GetGameInstance();
    const UTimerSubsystem* Clock = Game ? Game->GetSubsystem<UTimerSubsystem>() : nullptr;
    if (!Clock)
        return;
    const int32 Hour = Clock->GetUniverseDateTime().GetHour();
    const bool bNewDayWatch = Hour >= 6 && Hour < 18;
    if (ClockDisplay)
        ClockDisplay->UpdateResource();
    if (bNewDayWatch != bDayWatch)
    {
        bDayWatch = bNewDayWatch;
        if (ReadingLight)
            ReadingLight->SetIntensity(bDayWatch ? 90.f : 35.f);
        if (OverheadDisplay)
            OverheadDisplay->UpdateResource();
    }
}

void AOrionBedActor::EndPlay(const EEndPlayReason::Type Reason)
{
    if (UGameInstance* Game = GetGameInstance())
        if (UTimerSubsystem* Clock = Game->GetSubsystem<UTimerSubsystem>())
            Clock->OnUniverseSecond.RemoveAll(this);
    Super::EndPlay(Reason);
}

bool AOrionBedActor::TryPressTemperatureButton(const APawn& Pawn, const APlayerController& Player, bool bExecute)
{
    const UStaticMeshComponent* Frame = BedFrame.Get();
    if (!Frame || !TemperatureDisplay)
        return false;
    FVector Eye;
    FRotator Aim;
    Player.GetPlayerViewPoint(Eye, Aim);
    const FTransform Transform = Frame->GetComponentTransform();
    const FVector Origin = Transform.InverseTransformPosition(Eye);
    const FVector Direction = Transform.InverseTransformVector(Aim.Vector());
    const FBoxSphereBounds Bounds = Frame->GetStaticMesh()->GetBounds();
    const double Side = Origin.Y > Bounds.Origin.Y ? 1.0 : -1.0;
    if (Direction.Y * Side >= -UE_SMALL_NUMBER)
        return false;
    const double ScreenPlane = Bounds.Origin.Y + Side * Bounds.BoxExtent.Y;
    const double Distance = (ScreenPlane - Origin.Y) / Direction.Y;
    if (Distance <= 0.0 || Distance > 400.0)
        return false;
    const FVector Hit = Origin + Direction * Distance;
    const FVector WorldHit = Transform.TransformPosition(Hit);
    if (FVector::DistSquared(Pawn.GetActorLocation(), WorldHit) > FMath::Square(170.0))
        return false;
    const double ScreenX = Hit.X - (Bounds.Origin.X - Bounds.BoxExtent.X) - 6.9;
    const double ScreenZ = Hit.Z - (Bounds.Origin.Z - Bounds.BoxExtent.Z) - 163.6;
    if (ScreenX < 0.0 || ScreenX > 12.0 || ScreenZ < 0.0 || ScreenZ > 10.5)
        return false;
    FHitResult Obstruction;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionBedControl), true, &Pawn);
    if (GetWorld()->LineTraceSingleByChannel(Obstruction, Eye, WorldHit, ECC_Visibility, Query)
        && Obstruction.Component.Get() != Frame)
        return false;
    if (!bExecute)
        return true;
    const double U = Side > 0.0 ? 1.0 - ScreenX / 12.0 : ScreenX / 12.0;
    if (U < .27 || U > .73)
        SetTemperatureSetpoint(TemperatureSetpoint + (U < .27 ? -1 : 1));
    else
        SetReadingLight(ReadingLight && !ReadingLight->IsVisible());
    return true;
}

AOrionUpholsteredSeat::AOrionUpholsteredSeat()
{
    SeatMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SeatMesh"));
    SeatMesh->SetupAttachment(GetRootComponent());
    SeatMesh->SetCollisionProfileName(TEXT("BlockAllDynamic"));
}

void AOrionUpholsteredSeat::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    ApplyUpholsteryColor();
}

void AOrionUpholsteredSeat::BeginPlay()
{
    Super::BeginPlay();
    ApplyUpholsteryColor();
}

void AOrionUpholsteredSeat::SetUpholsteryColor(FLinearColor Color)
{
    UpholsteryColor = Color;
    ApplyUpholsteryColor();
}

void AOrionUpholsteredSeat::ApplyUpholsteryColor()
{
    static const FName TintParameter(TEXT("UpholsteryTint"));
    const int32 Index = SeatMesh->GetMaterialIndex(UpholsterySlot);
    if (Index == INDEX_NONE)
        return;

    UMaterialInterface* Material = SeatMesh->GetMaterial(Index);
    FLinearColor DefaultTint;
    if (!Material || !Material->GetVectorParameterValue(FMaterialParameterInfo(TintParameter), DefaultTint))
        return;

    UMaterialInstanceDynamic* Dynamic = SeatMesh->CreateDynamicMaterialInstance(Index);
    if (Dynamic)
        Dynamic->SetVectorParameterValue(TintParameter, UpholsteryColor);
}

AChairActor::AChairActor()
{
    PoseAction = TEXT("Sit");
    InteractionDistance = 135.f;
    static const ConstructorHelpers::FObjectFinder<UAnimSequence> SeatClip(
        TEXT("/Game/ThirdPerson/Animations/Orion/SSW_A_chair_sit_01.SSW_A_chair_sit_01"));
    PoseAnimation = SeatClip.Object;
}
