#include "OrionLiftActor.h"

#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"

void AOrionLiftActor::BeginPlay()
{
    for (int32 Index = 1; Index < Stops.Num() - 1; ++Index)
    {
        auto* Gate = NewObject<UStaticMeshComponent>(this);
        Gate->SetupAttachment(GetRootComponent());
        Gate->SetMobility(EComponentMobility::Movable);
        Gate->SetStaticMesh(LowerGate->GetStaticMesh());
        Gate->SetMaterial(0, LowerGate->GetMaterial(0));
        Gate->SetRelativeLocation(FVector(200.0, 0.0, Stops[Index].Height + 138.0));
        Gate->SetRelativeScale3D(FVector(.10, 3.4, 2.55));
        Gate->SetCollisionResponseToAllChannels(ECR_Block);
        Gate->RegisterComponent();
        IntermediateGates.Add(Gate);

    }
    for (const FOrionLiftStop& Stop : Stops)
        BoardingSigns.Add(AddLabel(GetRootComponent(), FVector(215, 0, Stop.Height + 286),
                                  FRotator::ZeroRotator, FText::GetEmpty(), 14.f));
    Super::BeginPlay();
    if (!Stops.IsEmpty())
    {
        LowerCallLabel->SetVisibility(false);
        UpperCallLabel->SetVisibility(false);
    }

    for (int32 Index = 0; Index < Stops.Num(); ++Index)
    {
        const FVector Scale = Platform->GetRelativeScale3D();
        AddLabel(Platform, GetButtonPosition(Index) / Scale, FRotator::ZeroRotator,
                 FText::AsNumber(Stops[Index].Deck), 15.f);
    }
    if (!Stops.IsEmpty())
        AddLabel(Platform, FVector(-186, 0, 225) / Platform->GetRelativeScale3D(),
                 FRotator::ZeroRotator, INVTEXT("AIM AT DECK + E"), 12.f);
}

UTextRenderComponent* AOrionLiftActor::AddLabel(USceneComponent* Parent, FVector Position, FRotator Rotation,
                             const FText& Caption, float Size)
{
    auto* Label = NewObject<UTextRenderComponent>(this);
    Label->SetupAttachment(Parent);
    Label->SetAbsolute(false, false, true);
    Label->SetRelativeLocation(Position);
    Label->SetRelativeRotation(Rotation);
    Label->SetText(Caption);
    Label->SetWorldSize(Size);
    Label->SetHorizontalAlignment(EHTA_Center);
    Label->SetVerticalAlignment(EVRTA_TextCenter);
    Label->SetTextRenderColor(FColor(144, 221, 255));
    Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Label->SetCastShadow(false);
    Label->RegisterComponent();
    return Label;
}

FVector AOrionLiftActor::GetButtonPosition(int32 Index) const
{
    return FVector(-186, -120 + (Index % 5) * 60, 183 - (Index / 5) * 33);
}

bool AOrionLiftActor::CallFromLanding(const ACharacter& Character)
{
    if (Stops.IsEmpty())
        return Super::CallFromLanding(Character);

    int32 RequestedIndex = INDEX_NONE;
    if (Character.GetMovementBase() == Platform)
    {
        const auto* Controller = Cast<APlayerController>(Character.GetController());
        if (!Controller)
            return false;
        FVector ViewLocation;
        FRotator ViewRotation;
        Controller->GetPlayerViewPoint(ViewLocation, ViewRotation);
        const FTransform Shaft = GetActorTransform();
        const FVector Origin = Shaft.InverseTransformPosition(ViewLocation) - Platform->GetRelativeLocation();
        const FVector Direction = Shaft.InverseTransformVector(ViewRotation.Vector());
        if (Direction.X < -KINDA_SMALL_NUMBER && Origin.X > -186)
        {
            const FVector Target = Origin + Direction * ((-186 - Origin.X) / Direction.X);
            double BestDistance = 24.0;
            for (int32 Index = 0; Index < Stops.Num(); ++Index)
            {
                const double Distance = FVector::Distance(Target, GetButtonPosition(Index));
                if (Distance < BestDistance)
                {
                    BestDistance = Distance;
                    RequestedIndex = Index;
                }
            }
        }
    }
    else
    {
        const FVector Local = GetActorTransform().InverseTransformPosition(Character.GetActorLocation());
        if (Local.X >= 200 && Local.X <= 470 && FMath::Abs(Local.Y) <= 170)
        {
            RequestedIndex = Stops.IndexOfByPredicate([&Local](const FOrionLiftStop& Stop)
            {
                return FMath::Abs(Local.Z - Stop.Height - 110) <= 110;
            });
        }
    }

    if (RequestedIndex == INDEX_NONE)
        return false;
    if (IsIdle() && DestinationIndex != RequestedIndex)
    {
        DestinationIndex = RequestedIndex;
        MoveTo(false);
    }
    return true;
}

float AOrionLiftActor::GetDestinationHeight() const
{
    return Stops.IsValidIndex(DestinationIndex) ? Stops[DestinationIndex].Height
                                                : Super::GetDestinationHeight();
}

void AOrionLiftActor::UpdateLandingGates()
{
    if (Stops.IsEmpty())
    {
        Super::UpdateLandingGates();
        return;
    }

    const auto UpdateGate = [this](UStaticMeshComponent& Gate, int32 Index)
    {
        const bool bDocked = !IsTraveling() && FMath::IsNearlyEqual(Platform->GetRelativeLocation().Z,
                                                 Stops[Index].Height, .01);
        Gate.SetVisibility(!bDocked);
        Gate.SetCollisionEnabled(bDocked ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryOnly);
    };
    UpdateGate(*LowerGate, 0);
    for (int32 Index = 0; Index < IntermediateGates.Num(); ++Index)
        UpdateGate(*IntermediateGates[Index], Index + 1);
    UpdateGate(*UpperGate, Stops.Num() - 1);
    for (int32 Index = 0; Index < BoardingSigns.Num(); ++Index)
    {
        const bool bHere = !IsTraveling() && FMath::IsNearlyEqual(
            Platform->GetRelativeLocation().Z, Stops[Index].Height, .01);
        BoardingSigns[Index]->SetText(bHere ? INVTEXT("LIFT HERE  /  STEP INSIDE")
            : IsTraveling() ? INVTEXT("LIFT IN TRANSIT") : INVTEXT("[ E ]  CALL LIFT"));
    }
}
