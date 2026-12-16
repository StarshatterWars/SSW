#include "OrionCasinoCrew.h"
#include "OrionDutyCrew.h"
#include "OrionOfficerQuarters.h"
#include "Engine/StaticMesh.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "TimerManager.h"

void UOrionCasinoCrew::BeginPlay()
{
    Super::BeginPlay();
    GetWorld()->GetTimerManager().SetTimer(Timer,this,&UOrionCasinoCrew::UpdateSeats,.5f,true);
}

void UOrionCasinoCrew::Seat(int32 Index, double Side)
{
    const TCHAR* Names[] = {TEXT("Aera"),TEXT("Isaiah"),TEXT("Omari")};

    // OrionDutyCrew::Staff accepts +X forward and does the Manny conversion once.
    // The recreation chairs face mesh +Y. Use their actual instance transforms.
    const auto* Room = Cast<AOrionOfficerQuarters>(GetOwner());
    if (!Room) return;
    const bool bStanding = Index == 2;
    const FName Model = bStanding ? TEXT("SM_ArcadeMachine") : TEXT("SM_Chair");
    const FVector Marks[] = {{958,Side*354,0},{1222,Side*354,0},{-1425,Side*480,0}};
    const FOrionQuarterProp* Fixture = nullptr;
    double Nearest = FMath::Square(55.);
    for (const auto& Prop : Room->Furnishings)
    {
        if (!Prop.Mesh || Prop.Mesh->GetFName() != Model) continue;
        const FVector Center = Prop.Transform.TransformPosition(Prop.Mesh->GetBounds().Origin);
        const double Distance = FVector::DistSquared2D(Center, Marks[Index]);
        if (Distance < Nearest)
        {
            Nearest = Distance;
            Fixture = &Prop;
        }
    }
    if (!Fixture) return;
    const auto& Transform = Fixture->Transform;
    const FBoxSphereBounds Bounds = Fixture->Mesh->GetBounds();
    FVector Position = Transform.TransformPosition(Bounds.Origin);
    Position.Z -= Bounds.BoxExtent.Z * FMath::Abs(Transform.GetScale3D().Z);
    FVector Forward = Transform.GetUnitAxis(EAxis::Y);
    if (bStanding)
    {
        Forward = Transform.GetUnitAxis(EAxis::X);
        Position -= Forward * 110.;
    }
    else
    {
        // The seated clips have a 74 cm pelvis and a 94 cm hand height.
        Position.Z -= 12.;
    }
    const FTransform Pose(Forward.Rotation(),Position);
    if (auto* Driver = OrionDutyCrew::Staff(*GetOwner()->GetRootComponent(), Pose,
        Names[Index], TEXT("Casino_Animation")))
    {
        Seats[Index].Guest = Driver->GetOwner();
        Seats[Index].Driver = Driver;
    }
}

void UOrionCasinoCrew::UpdateSeats()
{
    const auto* PC=GetWorld()->GetFirstPlayerController();
    const APawn* Pawn=PC?PC->GetPawn():nullptr;
    const auto Room=GetOwner()->GetActorTransform();
    if (!Pawn || GetOwner()->IsHidden()) { ClearSeats(); return; }
    const auto Local=Room.InverseTransformPosition(Pawn->GetActorLocation());
    if (FMath::Abs(Local.Z)>450 || Local.SizeSquared2D()>FMath::Square(2400.)) { ClearSeats(); return; }
    const double Now=GetWorld()->GetTimeSeconds();
    for (int32 I=0;I<3;++I)
    {
        auto& S=Seats[I];
        if (!S.Guest.IsValid() && Now>=S.Next)
        {
            Seat(I,BankSide);
            if (!S.Driver.IsValid()) { S.Next=Now+30; continue; }
        }
        auto* Driver=S.Driver.Get();
        if (!Driver || !S.Guest.IsValid()) continue;
        const bool Visible=!S.Step || S.Guest->WasRecentlyRendered(.8f);
        Driver->SetComponentTickEnabled(Visible);
        if (!Visible || Now<S.Next) continue;
        const TCHAR* Cards[]={TEXT("Blackjack/Player/AS_Player_BJ_Idle"),TEXT("Blackjack/Player/AS_Player_BJ_Place_Bet"),
            TEXT("Blackjack/Player/AS_Player_BJ_Idle"),TEXT("Blackjack/Player/AS_Player_BJ_Collect_Chips")};
        const TCHAR* Slots[]={TEXT("Slot_Machine/Waiting_Result/AS_Slot_Waiting_Result_Loop"),TEXT("Slot_Machine/AS_Slot_Press_Button"),
            TEXT("Slot_Machine/Waiting_Result/AS_Slot_Waiting_Result_Loop"),TEXT("Slot_Machine/Waiting_Result/AS_Slot_Waiting_Result_Lose1")};
        const int32 Step=S.Step++%4;
        auto* Clip=LoadObject<UAnimSequence>(nullptr,*(FString(TEXT("/Game/Casino_Animation/Animation/"))+(I==2?Slots[Step]:Cards[Step])));
        if (!Clip) { S.Next=Now+1; continue; }
        Driver->PlayAnimation(Clip,Step%2==0);
        S.Next=Now+(Step%2==0?3.+I*1.35:Clip->GetPlayLength());
    }
}

void UOrionCasinoCrew::ClearSeats()
{
    for (auto& S:Seats)
    {
        if (S.Guest.IsValid()) S.Guest->Destroy();
        S=FSeat{};
    }
}
void UOrionCasinoCrew::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorld()->GetTimerManager().ClearTimer(Timer);
    ClearSeats();
    Super::EndPlay(Reason);
}
