#include "../Actors/OrionArmorVariants.h"
#include "../Actors/DragonShipActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"

// Isolated standalone deck probe only. Reuse the streamed stations and their
// live animations. A Marakan station is a fixture, not a Manticore deck walk.
class FOrionCommandReview
{
public:
    int FrameIndex = 0;
    bool Step(UOrionLaunchBayComponent& Bay, APlayerController& PC, int Second, const FString& Faction)
    {
        using namespace OrionDutyCrew;
        if (Second>=140 || FrameIndex>=(Faction==TEXT("Marakan") ? 113 : 77))
        {
            PC.ConsoleCommand(TEXT("quit"));
            return false;
        }
        if (FrameIndex==28)
        {
            PC.SetViewTarget(PC.GetPawn());
            ++FrameIndex;
            if (FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_DRESS_ONLY"))==TEXT("1"))
                FrameIndex+=12*(Faction==TEXT("Marakan") ? 5 : 2);
            return true;
        }
        if (FrameIndex>=29)
        {
            const int Phase=(FrameIndex-29)%12;
            const int Outfit=(FrameIndex-29)/12;
            const bool Female=Outfit%2==0;
            const bool Dress=Outfit>=(Faction==TEXT("Marakan") ? 5 : 2);
            const FString Side=Dress ? TEXT("Dress") : Outfit==4 ? TEXT("Alliance") : Outfit==2 ? TEXT("Dantari") : Outfit==3 ? TEXT("Pirate") : Faction;
            const bool Red=Dress ? Faction==TEXT("Marakan") : Side==TEXT("Marakan");
            ++FrameIndex;
            auto* P=Cast<AStarshatterWarsCharacter>(PC.GetPawn());
            auto* Players=PC.GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
            if (!P || !Players) return false;
            if (Phase==0)
            {
                // A temporary profile fixture in the probe's IsolatedUser directory.
                auto& Profile=Players->GetMutablePlayerInfo();
                const auto Original=Profile;
                Profile.bOrionDutyJumpsuit=true;
                P->RestoreOrionPilotOutfit();
                Profile.OrionDutyDepartment=Dress ? TEXT("Bridge") : TEXT("Flight");
                Profile.Rank=Female ? 4 : 8;
                Profile.Empire=static_cast<int32>(Dress ? (Red ? EEMPIRE_NAME::Marakan : EEMPIRE_NAME::Terellian) : Outfit==2 ? EEMPIRE_NAME::Dantari : Outfit==3 ? EEMPIRE_NAME::Pirate : Red ? EEMPIRE_NAME::Marakan : EEMPIRE_NAME::Terellian);
                Profile.bOrionDutyJumpsuit=false;
                Profile.PilotSex=Female ? TEXT("F") : TEXT("M");
                Profile.EquippedArmorVariant=OrionArmorVariants::FlightSuit;
                const bool Changed=P->RestoreOrionPilotOutfit() &&
                    P->SetOrionPilotInsignia(FText::FromString(Female ? TEXT("ZURI") : TEXT("MATEO")),FText::GetEmpty(),Outfit==2 ? TEXT("Blood Hawks") : Outfit==3 ? TEXT("2601st DESRON [Marauders]") : Red ? TEXT("Sharks") : TEXT("Stallions"));
                Profile=Original;
                UE_LOG(LogTemp,Display,TEXT("FlightReview %s female=%d dressed=%d"),*Side,Female,Changed);
            }
            if (Phase<2) return true;
            const int Shot=(Phase-2)/2;
            const FTransform Frame=P->GetActorTransform();
            if (Phase%2==0)
            {
                if (Shot==1)
                {
                    for (auto* Part : TInlineComponentArray<USkeletalMeshComponent*>(P))
                    {
                        auto* Asset=Part->GetSkeletalMeshAsset();
                        if (Asset && Asset->GetName().Contains(TEXT("SKM_")))
                            UE_LOG(LogTemp,Display,TEXT("FlightPiece %s visible=%d delta=%s mat=%s"),*Asset->GetName(),Part->IsVisible(),
                                *(Part->Bounds.Origin-P->GetActorLocation()).ToString(),*GetNameSafe(Part->GetMaterial(0)));
                    }
                }
                const FVector Eyes[]={{180,0,5},{Dress ? 47. : 102.,0,44},{14,112,38},{16,-112,38},{-171,0,10}};
                const FVector From=Frame.TransformPosition(Eyes[Shot]);
                const FVector To=Frame.TransformPosition(FVector(0,0,Shot==0 || Shot==4 ? 0 : 38));
                auto* View=PC.GetWorld()->SpawnActor<ACameraActor>(From,(To-From).Rotation());
                if (View) PC.SetViewTarget(View);
            }
            else
            {
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                    FString::Printf(TEXT("Flight_%s_%s_%d.png"),*Side,Female ? TEXT("Zuri") : TEXT("Pilot"),Shot)),false,false);
            }
            return true;
        }
        const bool Female=FrameIndex<14;
        const int Time=FrameIndex%14;
        const FVector Anchor(2200.,Female ? 1100. : -1100.,14545.);
        auto* Post=Bay.WatchPosts.FindByPredicate([&](const FPost& Item){return Item.Anchor.Equals(Anchor,1.);});
        if (!Post || !Post->Room.IsValid()) return true;
        if (Faction==TEXT("Marakan") && Post->BridgeKit==EBridgeKit::Alliance)
        {
            Post->Release();
            Post->BridgeKit=BridgeKitFor(GetDefault<ADragonShipActor>());
            Post->RetryAt=0.;
        }
        if (!Post->Driver.IsValid()) return true;
        auto* Person=Post->Driver->GetOwner();
        auto* Suit=FindObjectFast<USkeletalMeshComponent>(Person,TEXT("Crew_Command"));
        auto* Boots=FindObjectFast<USkeletalMeshComponent>(Person,TEXT("Crew_OrionDutyBoots"));
        const FCommandOutfit Expected(Faction==TEXT("Marakan") ? EBridgeKit::Marakan : EBridgeKit::Alliance,Female);
        const bool Match=Suit && Boots && Suit->IsVisible() && Boots->IsVisible() &&
            Suit->GetSkeletalMeshAsset() && Boots->GetSkeletalMeshAsset() && Suit->GetMaterial(0) &&
            FSoftObjectPath(Suit->GetSkeletalMeshAsset())==Expected.Suit &&
            FSoftObjectPath(Boots->GetSkeletalMeshAsset())==Expected.Boots &&
            FSoftObjectPath(Suit->GetMaterial(0))==Expected.Material;
        ++FrameIndex;
        if (Time<2) return true;
        const int Angle=(Time-2)/2;
        if (Time%2==0)
        {
            const FVector Eye[]={{65,158,86},{2,99,26},{5,-90,19},{-60,-155,80},{93,0,147},{-59,79,147}};
            const FVector Focus[]={{-8,0,71},{19,0,21},{19,0,19},{-5,0,70},{0,0,111},{-9,0,103}};
            const auto Frame=Post->Pose*Post->Room->GetActorTransform();
            const FVector From=Frame.TransformPosition(Eye[Angle]);
            auto* Camera=PC.GetWorld()->SpawnActor<ACameraActor>(From,(Frame.TransformPosition(Focus[Angle])-From).Rotation());
            if (Camera) PC.SetViewTarget(Camera);
        }
        else
        {
            UE_LOG(LogTemp,Display,TEXT("CommandReview %s %d match=%d suit=%s boots=%s material=%s"),*Faction,Angle,Match,
                *GetNameSafe(Suit ? Suit->GetSkeletalMeshAsset() : nullptr),*GetNameSafe(Boots ? Boots->GetSkeletalMeshAsset() : nullptr),
                *GetNameSafe(Suit ? Suit->GetMaterial(0) : nullptr));
            const auto Frame=Post->Pose*Post->Room->GetActorTransform();
            for (FName Bone : {FName("pelvis"),FName("hand_r"),FName("foot_r"),FName("calf_r")})
            {
                const FVector Point=Frame.InverseTransformPosition(Post->Driver->GetSocketLocation(Bone));
                UE_LOG(LogTemp,Display,TEXT("CommandPose %s %s"),*Bone.ToString(),*Point.ToString());
            }
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                FString::Printf(TEXT("%s_%s_%d.png"),*Faction,Female ? TEXT("Zuri") : TEXT("Pilot"),Angle)),false,false);
        }
        return true;
    }
};
