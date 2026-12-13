#include "OrionCasinoCrew.h"
#include "NpcPilotCharacter.h"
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
    const auto* Name = Names[Index];
    auto* Type = LoadClass<ANpcPilotCharacter>(nullptr,*FString::Printf(
        TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilot_%s/BP_MH_OrionPilot_%s.BP_MH_OrionPilot_%s_C"),Name,Name,Name));
    auto* Source = LoadObject<USkeletalMesh>(nullptr,TEXT("/Game/Casino_Animation/Demo/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
    if (!Type || !Source) return;
    const FVector Points[] = {{958,Side*354,0},{1222,Side*354,0},{-1315,Side*480,0}};
    FActorSpawnParameters Params;
    Params.Owner=GetOwner();
    Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Params.bDeferConstruction=true;
    const FTransform Pose=FTransform(FRotator(0,Index?90:-90,0),Points[Index])*GetOwner()->GetActorTransform();
    auto* Pilot=GetWorld()->SpawnActor<ANpcPilotCharacter>(Type,Pose,Params);
    if (!Pilot) return;
    Pilot->AutoPossessAI=EAutoPossessAI::Disabled;
    Pilot->SetActorEnableCollision(false);
    Pilot->FinishSpawning(Pose);
    Pilot->SetActorTransform(Pose,false,nullptr,ETeleportType::TeleportPhysics);
    Pilot->GetCharacterMovement()->DisableMovement();
    Pilot->GetCharacterMovement()->SetComponentTickEnabled(false);
    Pilot->AttachToActor(GetOwner(),FAttachmentTransformRules::KeepWorldTransform);
    TInlineComponentArray<USkeletalMeshComponent*> Meshes(Pilot);
    for (auto* Mesh:Meshes)
    {
        if (Mesh->GetFName()!=TEXT("OrionLocomotionDriver")) continue;
        Mesh->SetSkeletalMeshAsset(Source);
        Seats[Index].Guest=Pilot;
        Seats[Index].Driver=Mesh;
        return;
    }
    Pilot->Destroy();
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
