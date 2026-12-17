#include "OrionDutyCrew.h"
#include "OrionDuty.h"
#include "OrionOfficerQuarters.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Misc/PackageName.h"

namespace OrionDutyCrew
{
    static const TCHAR* ClipName(EActivity Task, bool Alternate)
    {
        if (Alternate)
        {
            if (Task==EActivity::Inspect) return TEXT("General_Worker/AS_Worker_Idle_Alert");
            if (Task==EActivity::Monitor) return TEXT("General_Worker/AS_Worker_Idle");
            if (Task==EActivity::Track) return TEXT("Computer/AS_Click_Loop");
        }
        switch (Task)
        {
        case EActivity::Read: return TEXT("Computer/AS_ReadCodes_Loop");
        case EActivity::Track: return TEXT("Computer/AS_Drag_Loop");
        case EActivity::Inspect: return TEXT("Maintenance/keypad/AS_Keypad_Clicks");
        case EActivity::Monitor: return TEXT("General_Worker/AS_Worker_Idle_Alert");
        default: return TEXT("Computer/AS_PressKeys_Loop");
        }
    }

    static FSoftObjectPath Motion(EActivity Task, bool Alternate)
    {
        const FString Path = FString(TEXT("/Game/Space_Crew_Animation/Animations/")) + ClipName(Task,Alternate);
        return FSoftObjectPath(Path+TEXT(".")+FPackageName::GetShortName(Path));
    }

    static void Play(FPost& Post, UAnimSequence& Clip, double Now)
    {
        const bool Single = Post.Activity==EActivity::Inspect && !Post.bAlternate;
        Post.Driver->PlayAnimation(&Clip,!Single);
        if (Single)
            Post.ChangeAt=Now+Clip.GetPlayLength();
        else
        {
            const float Phase = FMath::Fmod(float(Now+FMath::Abs(Post.Anchor.X)*.013),Clip.GetPlayLength());
            Post.Driver->SetPosition(Phase,false);
            Post.ChangeAt=Now+FMath::Max(1.,FMath::CeilToDouble(8./Clip.GetPlayLength()))*Clip.GetPlayLength()-Phase;
        }
    }

    void FPost::Release()
    {
        if (auto* Mesh = Driver.Get())
            if (AActor* Person = Mesh->GetOwner(); IsValid(Person)) Person->Destroy();
        Driver.Reset();
        Assets.Reset();
        bAlternate=false;
    }

    void RegisterPost(AOrionOfficerQuarters& Room, const FVector& Anchor, TArray<FPost>& Posts)
    {
        // Only the streamed command decks. Never infer a job from an ordinary cabin chair.
        if (Anchor.Z < 10899. || Anchor.Z > 19701.) return;
        FPost Post;
        Post.Room = &Room;
        Post.Anchor = Anchor;
        const auto Find = [&Room](FName Name)
        {
            return Room.Furnishings.FindByPredicate([Name](const FOrionQuarterProp& Prop)
                { return Prop.Mesh && Prop.Mesh->GetFName() == Name; });
        };
        const double Side = Anchor.Y > 0. ? 1. : -1.;
        // Watch duty belongs to the staffed bank, independent of storage furniture.
        const auto Near = [](double A, double B) { return FMath::Abs(A-B) < 1.; };
        const bool bWatchBank =
            (Near(Anchor.Z,19700.) && Near(FMath::Abs(Anchor.Y),2200.) &&
                (Near(Anchor.X,-70900.) || Near(Anchor.X,-69300.))) ||
            (Near(Anchor.Z,14545.) && Near(FMath::Abs(Anchor.Y),1100.) &&
                (Near(Anchor.X,2200.) || Near(Anchor.X,5600.)));
        if (Anchor.Equals(FVector(-55800,2000,10900), 1.) && Find(TEXT("Fenris_Engineering_Prop_ServerRack05_001")))
        {
            // Work at the end of the bank. The keypad reach is 49 cm at 127 cm height.
            Post.Pose = FTransform(FRotator(0,90,0), FVector(-310,30,0));
            Post.Activity = EActivity::Inspect;
        }
        else if (bWatchBank && Find(TEXT("Fenris_Bridge_Prop_Seat01_01")) &&
                 Find(TEXT("SM_OfficeDesk_V2")) && Find(TEXT("Fenris_Bridge_Prop_Monitor03_Screen_001")))
        {
            const auto* Seat = Find(TEXT("Fenris_Bridge_Prop_Seat01_01"));
            const FVector Forward = Seat->Transform.GetUnitAxis(EAxis::Y);
            const FVector Centre = Seat->Transform.TransformPosition(Seat->Mesh->GetBounds().Origin);
            // The controls are 89 cm ahead of the seat pivot. Seated hands reach 44-48 cm.
            Post.Pose = FTransform(Forward.Rotation(), FVector(Centre.X,Centre.Y,0) + Forward*41.);
            Post.Activity = Anchor.Z > 19000. ? EActivity::Type :
                (Side > 0. ? EActivity::Read : EActivity::Track);
        }
        else if (FMath::Abs(Anchor.Z-10900.) < 1. && FMath::Abs(Anchor.X+35200.) < 1. &&
                 Find(TEXT("SM_OrionServiceRack")) && Find(TEXT("SM_OrionVerticalDisplay")))
        {
            Post.Pose = FTransform(FRotator(0,90*Side,0), FVector(0,-108*Side,0));
            Post.Activity = EActivity::Monitor;
        }
        else return;
        Posts.Add(MoveTemp(Post));
    }

    void UpdatePosts(TArray<FPost>& Posts, TConstArrayView<FVector> Walkers, double Now)
    {
        // Called by the existing interior refresh. Preload on approach, keep a
        // wider departure threshold and avoid spawning multiple MetaHumans at once.
        bool bSpawned = false;
        for (int32 I=Posts.Num()-1; I>=0; --I)
        {
            FPost& Post = Posts[I];
            auto* Room = Post.Room.Get();
            if (!Room)
            {
                Post.Release();
                Posts.RemoveAtSwap(I,1,EAllowShrinking::No);
                continue;
            }
            double Distance = MAX_dbl;
            const FVector Feet = Post.Anchor + Post.Pose.GetLocation();
            for (const FVector& Walker : Walkers)
                if (FMath::Abs(Walker.Z-Feet.Z) < 320.)
                    Distance = FMath::Min(Distance,FVector::DistSquared2D(Walker,Feet));
            if (Room->IsHidden() || Distance > FMath::Square(2000.))
            {
                Post.Release();
                continue;
            }
            if (auto* Driver = Post.Driver.Get())
            {
                const bool bVisible = Driver->GetOwner()->WasRecentlyRendered(.8f);
                if (Driver->IsComponentTickEnabled()!=bVisible) Driver->SetComponentTickEnabled(bVisible);
                if (bVisible && Now>=Post.ChangeAt && Post.Activity!=EActivity::Type && Post.Activity!=EActivity::Read)
                {
                    auto* Next=Cast<UAnimSequence>(Motion(Post.Activity,!Post.bAlternate).ResolveObject());
                    if (Next && Next->GetPlayLength()>0.f && Next->GetSkeleton()==Driver->GetSkeletalMeshAsset()->GetSkeleton())
                    {
                        Post.bAlternate=!Post.bAlternate;
                        Play(Post,*Next,Now);
                    }
                    else Post.ChangeAt=Now+30.;
                }
                continue;
            }
            if (Now < Post.RetryAt) continue;
            const TCHAR* Name = Post.Activity==EActivity::Inspect ? TEXT("Omari") :
                (Post.Anchor.Y>0 ? TEXT("Aera") : TEXT("Isaiah"));
            if (!Post.Assets)
            {
                const FString BP = FString::Printf(TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilot_%s/BP_MH_OrionPilot_%s"),Name,Name);
                TArray<FSoftObjectPath> Paths = {
                    Motion(Post.Activity,false),
                    FSoftObjectPath(BP+TEXT(".")+FPackageName::GetShortName(BP)+TEXT("_C")),
                    FSoftObjectPath(TEXT("/Game/Space_Crew_Animation/Demo/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"))
                };
                Paths.AddUnique(Motion(Post.Activity,true));
                Post.Assets = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
                if (!Post.Assets) Post.RetryAt=Now+30.;
                continue;
            }
            if (bSpawned || Distance>FMath::Square(1450.) || !Post.Assets->HasLoadCompleted()) continue;
            auto* Clip = Cast<UAnimSequence>(Motion(Post.Activity,false).ResolveObject());
            auto* Mesh = Clip && Clip->GetPlayLength()>0.f ? Staff(*Room->GetRootComponent(),Post.Pose,Name,TEXT("Space_Crew_Animation")) : nullptr;
            bSpawned=true;
            if (!Mesh || !Mesh->GetSkeletalMeshAsset() || Clip->GetSkeleton()!=Mesh->GetSkeletalMeshAsset()->GetSkeleton())
            {
                if (Mesh) Mesh->GetOwner()->Destroy();
                Post.Assets.Reset();
                Post.RetryAt=Now+30.;
                continue;
            }
            Post.Driver=Mesh;
            if (auto* Duty=Mesh->GetOwner()->FindComponentByClass<UOrionDuty>())
            {
                Duty->Department=Post.Activity==EActivity::Inspect ? TEXT("Engineering") : TEXT("Command");
                Duty->Rank=2;
            }
            Post.bAlternate=false;
            Play(Post,*Clip,Now);
        }
    }
}
