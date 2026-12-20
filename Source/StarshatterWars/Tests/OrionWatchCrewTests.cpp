#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionDutyCrew.h"
#include "OrionDuty.h"
#include "DragonShipActor.h"
#include "Materials/MaterialInterface.h"
#include "OrionLaunchBayComponent.h"
#include "ScopedTestWorldContext.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionWatchCrewTest, "Starshatter.Presentation.Orion.WatchCrew",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionWatchCrewTest::RunTest(const FString&)
{
    using namespace OrionDutyCrew;
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Layout = LoadObject<UOrionLaunchBayLayout>(nullptr,TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay"));
    if (!TestNotNull(TEXT("Orion layout"),Layout)) return false;
    TArray<FPost> Posts;
    TSet<EActivity> Tested;
    for (const auto& Ref : Layout->InteriorSections)
    {
        if (Ref.Cell.Z!=49 && Ref.Cell.Z!=36 && Ref.Cell.Z!=27) continue;
        const auto* Section = Ref.Asset.LoadSynchronous();
        if (!TestNotNull(TEXT("Command section"),Section)) continue;
        for (const auto& Placement : Section->Rooms)
        {
            if (Placement.RoomClass!=AOrionOfficerQuarters::StaticClass()) continue;
            auto* Room=World->SpawnActor<AOrionOfficerQuarters>();
            Room->Furnishings=Placement.Furnishings;
            RegisterPost(*Room,Placement.Transform.GetLocation(),Posts);
        }
    }
    TestEqual(TEXT("Eight console operators, two relay watches and one core technician"),Posts.Num(),11);
    TestEqual(TEXT("Only the eight bridge stations wear command"),Posts.FilterByPredicate(
        [](const FPost& P){return P.BridgeKit==EBridgeKit::Alliance;}).Num(),8);
    const auto Marakan = BridgeKitFor(GetDefault<ADragonShipActor>());
    TestTrue(TEXT("Manticore selects Marakan"), Marakan==EBridgeKit::Marakan);
    TSet<FString> Verified;
    for (FPost& Post : Posts)
    {
        const bool Bridge = Post.BridgeKit!=EBridgeKit::None;
        if (!Bridge && Tested.Contains(Post.Activity)) continue;
        Tested.Add(Post.Activity);
        for (const auto Kit : {Post.BridgeKit,Marakan})
        {
            if (!Bridge && Kit==Marakan) continue;
            const FString Size=Post.Anchor.Y>0 ? TEXT("Zuri") : TEXT("Pilot");
            const FString Material=FString::Printf(TEXT("MI_%s_%s_Command"),Kit==Marakan ? TEXT("Marakan") : TEXT("Alliance"),*Size);
            if (Bridge && Verified.Contains(Material) && Post.Activity==EActivity::Type) continue;
            const TArray<FVector> Near = {Post.Anchor+FVector(0,0,96)};
            TArray<FPost> Single = {Post};
            Single[0].BridgeKit=Kit;
            UpdatePosts(Single,Near,1.);
            if (!TestTrue(TEXT("Station queued its assets"),Single[0].Assets.IsValid())) continue;
            Single[0].Assets->WaitUntilComplete();
            UpdatePosts(Single,Near,2.);
            auto* Driver=Single[0].Driver.Get();
            if (!TestNotNull(TEXT("Station driver"),Driver)) continue;
            TWeakObjectPtr<AActor> Person=Driver->GetOwner();
            auto* Suit=FindObjectFast<USkeletalMeshComponent>(Person.Get(),TEXT("Crew_Command"));
            TestTrue(TEXT("Only bridge staff have command suits"),(Suit!=nullptr)==Bridge);
            if (Bridge && Suit)
            {
                auto* Boots=FindObjectFast<USkeletalMeshComponent>(Person.Get(),TEXT("Crew_OrionDutyBoots"));
                TestTrue(TEXT("Fitted duty boots"),Boots && Boots->GetSkeletalMeshAsset() &&
                    Boots->GetSkeletalMeshAsset()->GetName()==TEXT("SKM_")+Size+TEXT("_DutyBoots"));
                TestTrue(TEXT("Matching command material"),Suit->GetMaterial(0) && Suit->GetMaterial(0)->GetName()==Material);
                TestTrue(TEXT("Matching command suit"),Suit->GetSkeletalMeshAsset() &&
                    Suit->GetSkeletalMeshAsset()->GetName()==TEXT("SKM_")+Size+TEXT("_Duty"));
                TestNull(TEXT("No extra cargo trousers"),FindObjectFast<USkeletalMeshComponent>(Person.Get(),TEXT("Crew_Pants_Cargo")));
                Verified.Add(Material);
            }
            auto* Instance=Driver->GetSingleNodeInstance();
            auto* Clip=Instance ? Cast<UAnimSequence>(Instance->GetCurrentAsset()) : nullptr;
            TestTrue(TEXT("Matching animated skeleton"),Clip && Driver->IsPlaying() &&
                Clip->GetSkeleton()==Driver->GetSkeletalMeshAsset()->GetSkeleton());
            const auto* Duty=Person->FindComponentByClass<UOrionDuty>();
            TestTrue(TEXT("Crew have the correct assignment"), Duty && Duty->Department==
                FName(Post.Activity==EActivity::Inspect ? TEXT("Engineering") : TEXT("Command")));
            TestFalse(TEXT("Does not impede walking"),Person->GetActorEnableCollision());
            UpdatePosts(Single,Near,2.2);
            TestTrue(TEXT("No duplicate on refresh"),Single[0].Driver.Get()==Driver);
            UpdatePosts(Single,{},3.);
            TestFalse(TEXT("Released when walking stops"),Person.IsValid() || Single[0].Assets.IsValid());
        }
    }
    TestEqual(TEXT("Both sizes on both factions"),Verified.Num(),4);
    TestEqual(TEXT("All activity types verified"),Tested.Num(),5);
    return true;
}
#endif
