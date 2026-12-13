#include "OrionCabinetDoorActor.h"

#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Character.h"
#include "Components/WidgetComponent.h"
#include "MissionUIStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

AOrionCabinetDoorActor::AOrionCabinetDoorActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("HingeAnchor")));
    Pivot = CreateDefaultSubobject<USceneComponent>(TEXT("SwingPivot"));
    Pivot->SetupAttachment(GetRootComponent());
    Leaf = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Leaf"));
    Leaf->SetupAttachment(Pivot);
    Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ClosedBarrier = CreateDefaultSubobject<UBoxComponent>(TEXT("ClosedBarrier"));
    ClosedBarrier->SetupAttachment(GetRootComponent());
    ClosedBarrier->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ClosedBarrier->SetCollisionResponseToAllChannels(ECR_Ignore);
    ClosedBarrier->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    ClosedBarrier->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
    ClosedBarrier->SetGenerateOverlapEvents(false);
}

void AOrionCabinetDoorActor::Configure(const FOrionCabinetDoorPlacement& Placement)
{
    Leaf->SetStaticMesh(Placement.Mesh);
    Leaf->SetRelativeTransform(Placement.Leaf);
    SwingDegrees = Placement.SwingDegrees;
    ClosedCollisionExtent = Placement.ClosedCollisionExtent;
}

void AOrionCabinetDoorActor::BeginPlay()
{
    Super::BeginPlay();
    ClosedCenter = GetActorTransform().InverseTransformPosition(Leaf->Bounds.Origin);
    if (ClosedCollisionExtent.GetMin() > 0.0)
    {
        ClosedBarrier->SetBoxExtent(ClosedCollisionExtent);
        ClosedBarrier->SetWorldLocation(Leaf->Bounds.Origin);
        ClosedBarrier->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    }
}

bool AOrionCabinetDoorActor::CanInteract(const ACharacter& Character, double& DistanceSquared) const
{
    const FVector Center = GetActorTransform().TransformPosition(ClosedCenter);
    const FVector Delta = Center - Character.GetActorLocation();
    DistanceSquared = Delta.SizeSquared2D();
    if (DistanceSquared > FMath::Square(175.0) || FMath::Abs(Delta.Z) > 140.0)
        return false;

    const FVector Direction = Delta.GetSafeNormal2D();
    if (!Direction.IsNearlyZero() &&
        FVector::DotProduct(Character.GetControlRotation().Vector().GetSafeNormal2D(), Direction) < .20)
        return false;

    const FCollisionQueryParams Params(SCENE_QUERY_STAT(OrionCabinetDoorAccess), false, &Character);
    FHitResult Hit;
    return !GetWorld()->LineTraceSingleByChannel(Hit, Character.GetPawnViewLocation(), Center, ECC_Visibility, Params)
        || Hit.GetActor() == this;
}

bool AOrionCabinetDoorActor::IsWardrobe() const
{
    const UStaticMesh* Mesh = Leaf->GetStaticMesh();
    return Mesh && Mesh->GetName().Contains(TEXT("ClosetDoor"));
}

void AOrionCabinetDoorActor::ToggleDoor()
{
    SetDoorOpen(!bWantsOpen);
}

void AOrionCabinetDoorActor::SetDoorOpen(bool bOpen)
{
    if (bWantsOpen == bOpen)
        return;

    bWantsOpen = bOpen;
    if (bOpen)
        ClosedBarrier->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetActorTickEnabled(true);
    OnDoorMoving.Broadcast(bOpen);
}

void AOrionCabinetDoorActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const float Target = bWantsOpen ? SwingDegrees : 0.f;
    Angle = FMath::FInterpConstantTo(Angle, Target, DeltaSeconds, 180.f);
    Pivot->SetRelativeRotation(FRotator(0, Angle, 0));
    if (Angle == Target)
    {
        SetActorTickEnabled(false);
        if (!bWantsOpen && ClosedCollisionExtent.GetMin() > 0.0)
            ClosedBarrier->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        OnDoorFinished.Broadcast(bWantsOpen);
    }
}

void AOrionCabinetDoorActor::SetWardrobeIdentity(const FText& Name, const FText& Rank, const FText& Squadron)
{
    if (!Leaf->GetStaticMesh() || Leaf->GetStaticMesh()->GetFName() != TEXT("SM_OrionCarrierClosetDoor"))
        return;

    if (!WardrobePlate)
    {
        WardrobePlate = NewObject<UWidgetComponent>(this, TEXT("WardrobeNameplate"));
        WardrobePlate->SetupAttachment(Leaf);
        WardrobePlate->SetRelativeLocation(FVector(32.2, 2.25, 191.0));
        WardrobePlate->SetRelativeRotation(FRotator(0, 90, 0));
        WardrobePlate->SetRelativeScale3D(FVector(.095));
        WardrobePlate->SetDrawSize(FVector2D(450, 72));
        WardrobePlate->SetBlendMode(EWidgetBlendMode::Opaque);
        WardrobePlate->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        WardrobePlate->SetWindowFocusable(false);
        WardrobePlate->RegisterComponent();
    }

    const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
    const FLinearColor Primary(.72f, .92f, 1.f);
    const FLinearColor Secondary(.58f, .76f, .87f);
    WardrobePlate->SetSlateWidget(
        SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(.22f, .36f, .44f)).Padding(2.f)
        [
            SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(.035f, .073f, .097f))
            .Padding(FMargin(13.f, 1.f))
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().FillHeight(1.f).VAlign(VAlign_Center)
                [
                    SNew(STextBlock).Text(Name).Font(MissionUIStyle::GetSerpentineFont(28))
                    .Justification(ETextJustify::Center).ColorAndOpacity(Primary)
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                ]
                + SVerticalBox::Slot().FillHeight(.7f).VAlign(VAlign_Center)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(.35f)
                    [
                        SNew(STextBlock).Text(Rank).Font(MissionUIStyle::GetSerpentineFont(17))
                        .ColorAndOpacity(Secondary).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    ]
                    + SHorizontalBox::Slot().FillWidth(.65f)
                    [
                        SNew(STextBlock).Text(Squadron).Font(MissionUIStyle::GetSerpentineFont(17))
                        .Justification(ETextJustify::Right).ColorAndOpacity(Secondary)
                        .OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                    ]
                ]
            ]
        ]);
}
