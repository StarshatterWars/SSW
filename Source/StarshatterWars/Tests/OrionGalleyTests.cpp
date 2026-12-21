#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionLaunchBayComponent.h"
#include "OrionDutyCrew.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Engine/StreamableManager.h"
#include "ScopedTestWorldContext.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "OrionReadyRoomTerminal.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionGalleyTest, "Starshatter.Orion.Galleys",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionGalleyTest::RunTest(const FString&)
{
    const auto* Layout = LoadObject<UOrionLaunchBayLayout>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay.DA_OrionLaunchBay"));
    if (!TestNotNull(TEXT("Orion layout"), Layout)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    int32 Rooms = 0, Tables = 0, Seats = 0;
    for (const auto& Ref : Layout->InteriorSections)
    {
        auto* Section = Ref.Asset.LoadSynchronous();
        if (!TestNotNull(TEXT("Streamed room section"), Section)) continue;
        for (const auto& Placement : Section->Rooms)
        {
            TArray<FBoxSphereBounds> Tops;
            TMap<FName, int32> Counts;
            TArray<const FOrionQuarterProp*> Chairs;
            bool bKitchen = false;
            for (const auto& Prop : Placement.Furnishings)
            {
                if (!Prop.Mesh) continue;
                const auto Name = Prop.Mesh->GetFName();
                ++Counts.FindOrAdd(Name);
                bKitchen |= Name == TEXT("SM_OrionGalleyRange");
                if (Name == TEXT("SM_OrionMessTable") || Name == TEXT("SM_OrionEnlistedTable"))
                    Tops.Add(Prop.Mesh->GetBounds().TransformBy(Prop.Transform));
                if (Name == TEXT("SM_OrionMessSeat")) Chairs.Add(&Prop);
            }
            if (!bKitchen) continue;
            ++Rooms;
            Tables += Tops.Num();
            Seats += Chairs.Num();
            for (const TCHAR* Asset : { TEXT("SM_OrionCoffeeStation"), TEXT("SM_OrionWasteBin"), TEXT("SM_OrionTrayReturn"), TEXT("SM_OrionHotSign"), TEXT("SM_OrionMessServingLine") })
                TestEqual(Asset, Counts.FindRef(FName(Asset)), 1);
            TestEqual(TEXT("Cold drinks"), Counts.FindRef(TEXT("SM_OrionMessDrinkStation")), 2);
            TestEqual(TEXT("Cold placards"), Counts.FindRef(TEXT("SM_OrionColdSign")), 2);
            for (const auto& Top : Tops)
            {
                int32 Left = 0, Right = 0;
                const int32 Expected = Top.BoxExtent.X > 260 ? 7 : Top.BoxExtent.X > 150 ? 5 : 2;
                for (auto* Chair : Chairs)
                {
                    const FVector Delta = Chair->Transform.TransformPosition(Chair->Mesh->GetBounds().Origin) - Top.Origin;
                    if (FMath::Abs(Delta.X) > Top.BoxExtent.X || FMath::Abs(FMath::Abs(Delta.Y)-86.) > .5) continue;
                    if (Delta.Y > 0.) ++Right; else ++Left;
                    TestTrue(TEXT("Backrest faces away from table"), Chair->Transform.GetUnitAxis(EAxis::X).Y * Delta.Y > 85.);
                }
                TestEqual(TEXT("Left row"), Left, Expected);
                TestEqual(TEXT("Right row"), Right, Expected);
            }
            const auto Mount = Placement.Transform;
            auto* Room = World->SpawnActorDeferred<AOrionOfficerQuarters>(Placement.RoomClass, Mount,
                nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            if (!TestNotNull(TEXT("Mess spawn"), Room)) continue;
            Room->Furnishings = Placement.Furnishings;
            TArray<OrionDutyCrew::FPost> Diners;
            OrionDutyCrew::RegisterMess(*Room,Mount,Diners);
            OrionDutyCrew::RegisterMess(*Room,Mount,Diners);
            if (TestEqual(TEXT("Two pairs, stove and sink, no duplicate claims"),Diners.Num(),6))
            {
                for (int32 I=0; I<4; ++I)
                {
                    const FVector Delta=Room->DutySeats[I^1]-Room->DutySeats[I];
                    TestTrue(TEXT("Diners face each other"),Delta.Equals(Diners[I].Pose.GetUnitAxis(EAxis::X)*172.,1.));
                    TestTrue(TEXT("Room rotation accounted for"),(Diners[I].Anchor+Diners[I].ShipOffset).Equals(
                        Mount.TransformPosition(Diners[I].Pose.GetLocation()),.1));
                }
            }
            if (Rooms==1 && Diners.Num()==6)
            {
                // Use the watch-crew preview world so the MetaHuman receives BeginPlay
                // and installs the same animation driver as a running game.
                UWorld* Preview=UWorld::CreateWorld(EWorldType::EditorPreview,false);
                FScopedSSWTestWorldContext Context(Preview);
                auto* Mess=Preview->SpawnActor<AOrionOfficerQuarters>();
                Mess->Furnishings=Placement.Furnishings;
                Diners.Reset();
                OrionDutyCrew::RegisterMess(*Mess,Mount,Diners);
                TestEqual(TEXT("Crew in the preview"),Diners.Num(),6);
                const TArray<FVector> Near={Mount.GetLocation()+FVector(0,0,96)};
                OrionDutyCrew::UpdatePosts(Diners,Near,1.);
                for (auto& D : Diners)
                    if (TestTrue(TEXT("Dining assets queued"),D.Assets.IsValid())) D.Assets->WaitUntilComplete();
                for (int32 Step=0; Step<6; ++Step) OrionDutyCrew::UpdatePosts(Diners,Near,2.+Step);
                for (auto& D : Diners)
                    TestTrue(TEXT("Compatible dining or cooking driver"),D.Driver.IsValid());
                int32 Trays=0, Meals=0, CookCount=0, WashCount=0;
                for (const auto& D : Diners)
                {
                    if (D.Activity==OrionDutyCrew::EActivity::Cook) ++CookCount;
                    if (D.Activity==OrionDutyCrew::EActivity::Wash) ++WashCount;
                    if (!D.Driver.IsValid()) continue;
                    if (D.Activity==OrionDutyCrew::EActivity::Wash)
                    {
                        auto* Driver=D.Driver.Get();
                        if (!TestNotNull(TEXT("Wash playback"),Driver->GetSingleNodeInstance())) continue;
                        for (const auto& Item : Mess->Furnishings)
                        {
                            if (!Item.Mesh || Item.Mesh->GetFName()!=TEXT("SM_OrionGalleySink")) continue;
                            const auto Bounds=Item.Mesh->GetBounds().TransformBy(Item.Transform);
                            const FVector Rim(Bounds.Origin.X+Bounds.BoxExtent.X*.367,Bounds.Origin.Y+Bounds.BoxExtent.Y*.21,104.);
                            UStaticMeshComponent* Fruit=nullptr;
                            for (auto* Part:TInlineComponentArray<UStaticMeshComponent*>(Driver->GetOwner()))
                                if (Part->GetStaticMesh() && Part->GetStaticMesh()->GetFName()==TEXT("SM_Apple"))
                                    Fruit=Part;
                            if (!TestNotNull(TEXT("Apple for washing"),Fruit)) continue;
                            TestTrue(TEXT("Apple follows the right hand"),Fruit->GetAttachParent()==Driver &&
                                Fruit->GetAttachSocketName()==TEXT("hand_r") && Fruit->IsVisible());
                            const auto Relative=[&](FName Bone)
                            {
                                return Mess->GetActorTransform().InverseTransformPosition(Driver->GetSocketLocation(Bone))-Rim;
                            };
                            for (int32 Sample=0; Sample<16; ++Sample)
                            {
                                Driver->SetPosition(Driver->GetSingleNodeInstance()->GetLength()*Sample/16.f,false);
                                Driver->TickAnimation(0.f,false);
                                Driver->RefreshBoneTransforms();
                                const auto Left=Relative(TEXT("middle_01_l"));
                                const auto Right=Relative(TEXT("middle_01_r"));
                                const FVector Grip=(Left+Right)*.5;
                                const auto Apple=Mess->GetActorTransform().InverseTransformPosition(
                                    Fruit->GetComponentTransform().TransformPosition(Fruit->GetStaticMesh()->GetBounds().Origin))-Rim;
                                TestTrue(TEXT("Grip under tap"),Grip.Size2D()<3.);
                                TestTrue(TEXT("Hands close above rim"),Right.Z>2. && Right.Z<8. && Left.Z>9. && Left.Z<16.);
                                TestTrue(TEXT("Fruit remains between hands"),(Apple-Grip).Size()<1.5);
                                TestTrue(TEXT("Boot at deck level"),FMath::Abs(Relative(TEXT("ball_l")).Z+Rim.Z)<2.);
                            }
                        }
                    }
                    for (const auto* Item : TInlineComponentArray<UStaticMeshComponent*>(D.Driver->GetOwner()))
                        if (Item->GetStaticMesh())
                        {
                            const FName Name=Item->GetStaticMesh()->GetFName();
                            if (Name==TEXT("SM_FoodTray")) ++Trays;
                            if (Name==TEXT("SM_Meat_Steak_Grilled")) ++Meals;
                        }
                }
                TestEqual(TEXT("Stove staffed"),CookCount,1);
                TestEqual(TEXT("Sink staffed"),WashCount,1);
                TestEqual(TEXT("Place settings"),Trays,4);
                TestEqual(TEXT("Meals on trays"),Meals,4);
                OrionDutyCrew::UpdatePosts(Diners,{},9.);
                for (auto& D : Diners)
                    TestFalse(TEXT("Dining post released"),D.Driver.IsValid() || D.Assets.IsValid());
                Preview->DestroyWorld(false);
            }
            Room->FinishSpawning(Mount);
            int32 Sinks=0;
            for (auto* Part:TInlineComponentArray<UStaticMeshComponent*>(Room))
                if (Part->GetStaticMesh() && Part->GetStaticMesh()->GetFName()==TEXT("SM_OrionGalleySink"))
                {
                    ++Sinks;
                    const auto Bounds=Part->GetStaticMesh()->GetBounds().TransformBy(Part->GetRelativeTransform());
                    TestTrue(TEXT("Raised sink rim at working height"),FMath::IsNearlyEqual(
                        Bounds.Origin.Z-Bounds.BoxExtent.Z+2.*Bounds.BoxExtent.Z*(45./94.),104.,.1));
                }
            TestEqual(TEXT("One sink per galley"),Sinks,1);
            int32 Rails = 0, Feet = 0;
            for (auto* Batch : TInlineComponentArray<UInstancedStaticMeshComponent*>(Room))
            {
                if (!Batch->ComponentHasTag(TEXT("OrionSeatMounts"))) continue;
                TestFalse(TEXT("Mounts leave aisles clear"), Batch->IsCollisionEnabled());
                for (int32 Part = 0; Part < Batch->GetInstanceCount(); ++Part)
                {
                    FTransform Pose;
                    Batch->GetInstanceTransform(Part, Pose);
                    if (Pose.GetScale3D().X > .8) ++Rails;
                    if (FMath::IsNearlyEqual(Pose.GetLocation().Z,1.,.01)) ++Feet;
                }
            }
            TestEqual(TEXT("Continuous banks on both sides"), Rails, 2*Tops.Num());
            TestEqual(TEXT("Floor plate per chair"), Feet, Chairs.Num());
            if (!Room->HasActorBegunPlay()) Room->DispatchBeginPlay();
            TArray<AActor*> Children;
            Room->GetAttachedActors(Children);
            int32 Feeds = 0;
            for (AActor* Child : Children)
                if (const auto* Screen = Cast<AOrionReadyRoomTerminal>(Child))
                    if (Screen->Screen == EOrionReadyRoomScreen::Footage && Screen->bDisplayOnly) ++Feeds;
            TestEqual(TEXT("One video screen per galley"), Feeds, 1);
        }
    }
    TestEqual(TEXT("Partitioned galleys"), Rooms, 13);
    TestEqual(TEXT("Dining tables"), Tables, 54);
    TestEqual(TEXT("Dining chairs"), Seats, 468);
    World->DestroyWorld(false);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionRegistryLighting.h"
#include "OrionHatchActor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionAccessTest, "Starshatter.Orion.RegistryAndAccess",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionAccessTest::RunTest(const FString&)
{
    const auto* Layout=LoadObject<UOrionLaunchBayLayout>(nullptr,TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay"));
    if (!TestNotNull(TEXT("Layout"),Layout)) return false;
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false);
    auto* Owner=World->SpawnActor<AActor>();
    auto* Root=NewObject<USceneComponent>(Owner);
    Owner->SetRootComponent(Root);
    Root->RegisterComponent();
    int32 Names=0,Outer=0,Entries=0,Seals=0;
    for (const auto& G:Layout->MeshGroups)
    {
        if (!G.Mesh) continue;
        if (G.Mesh->GetFName()==TEXT("SM_OrionHatch_Single_Frame") && !G.bWalkCollision)
            Outer+=G.Transforms.Num();
        if (G.Mesh->GetFName()!=TEXT("SM_OrionRegistry")) continue;
        Names+=G.Transforms.Num();
        auto* Piece=NewObject<UInstancedStaticMeshComponent>(Owner);
        Piece->SetupAttachment(Root);
        Piece->SetStaticMesh(G.Mesh);
        OrionRegistry::Install(*Root,*Piece);
        Piece->RegisterComponent();
        TestTrue(TEXT("Registry receives light channel 2"),Piece->LightingChannels.bChannel2);
    }
    TInlineComponentArray<USpotLightComponent*> Lights(Owner);
    TestEqual(TEXT("Four registry lights"),Lights.Num(),4);
    for (auto* Light:Lights)
    {
        TestTrue(TEXT("Exterior only"),Light->LightingChannels.bChannel2 && !Light->LightingChannels.bChannel0);
        TestFalse(TEXT("No movable shadow cost"),Light->CastShadows!=0);
    }
    for (const auto& Mark:Layout->Decals)
        if (Mark.Material && Mark.Material->GetFName()==TEXT("M_OrionSeal")) ++Seals;
    for (const auto& Sign:Layout->InteriorSigns)
    {
        if (!Sign.Text.ToString().StartsWith(TEXT("EVA AIRLOCK"))) continue;
        const FVector Pos=Sign.Transform.GetLocation();
        const auto* Inner=Layout->CrewBulkheadDoors.FindByPredicate([&](const FTransform& T)
        { return FVector::Dist2D(Pos,T.GetLocation())<20. && FMath::Abs(Pos.Z-T.GetLocation().Z-159.)<1.; });
        if (!TestNotNull(TEXT("Inner pressure hatch"),Inner)) continue;
        auto* Hatch=AOrionHatchActor::InstallAtOpening(*Owner,*Inner,Inner->GetLocation(),EOrionHatchType::Single,174.,210.,false);
        if (TestNotNull(TEXT("Spawn personnel hatch"),Hatch)) ++Entries;
    }
    TestEqual(TEXT("Registry sides"),Names,2);
    TestEqual(TEXT("Seal sides"),Seals,2);
    TestTrue(TEXT("Exterior hatches"),Outer>=104);
    TestEqual(TEXT("EVA entry hatches"),Entries,14);
    World->DestroyWorld(false);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionWeldTest, "Starshatter.Orion.ParkedMaintenance",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionWeldTest::RunTest(const FString&)
{
    auto* Layout = LoadObject<UOrionLaunchBayLayout>(nullptr,TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay"));
    if (!TestNotNull(TEXT("Orion layout"),Layout)) return false;
    const auto* Berth = Layout->AircraftBerths.FindByPredicate([](const FOrionAircraftBerth& B)
        {return B.Mesh && B.Design==TEXT("Falcon");});
    if (!TestNotNull(TEXT("Actual parked Falcon"),Berth)) return false;
    auto* World = UWorld::CreateWorld(EWorldType::Game,false);
    auto* Owner = World->SpawnActor<AActor>();
    auto* Bay = NewObject<UOrionLaunchBayComponent>(Owner);
    Owner->SetRootComponent(Bay);
    Bay->RegisterComponent();
    Bay->LoadWeldingTools();
    auto* Hull = NewObject<UStaticMeshComponent>(Owner);
    Hull->SetupAttachment(Bay);
    Hull->SetStaticMesh(Berth->Mesh);
    Hull->SetRelativeTransform(Berth->Transform);
    Hull->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Hull->RegisterComponent();
    Bay->UpdateWelder(Hull);
    if (TestEqual(TEXT("Tool contacts Falcon"),Bay->WeldingParts.Num(),8))
    {
        const FVector Initial=Bay->WeldingParts[0]->GetRelativeLocation();
        Bay->WeldStarted-=2.;
        Bay->AnimateWelder();
        TestTrue(TEXT("Torch active"),Bay->WeldingParts[2]->IsVisible());
        TestFalse(TEXT("Service bot moves"),Initial.Equals(Bay->WeldingParts[0]->GetRelativeLocation()));
        Bay->UpdateWelder(Hull);
        TestEqual(TEXT("Service is singleton"),Bay->WeldingParts.Num(),8);
        for (const auto& Part : Bay->WeldingParts)
            TestFalse(TEXT("No physical obstruction"),Part->IsCollisionEnabled());
    }
    Bay->UpdateWelder(nullptr);
    TestTrue(TEXT("Tools removed before taxi"),Bay->WeldingParts.IsEmpty());
    TestFalse(TEXT("Timer stopped"),Bay->WeldingTimer.IsValid());
    int32 Sofas=0;
    for (const auto& G : Layout->MeshGroups)
        if (G.Mesh && G.Mesh->GetFName()==TEXT("SM_Sofa_LoveSeat_V008"))
            for (const auto& T : G.Transforms)
                if (T.GetLocation().X < -82700. && T.GetLocation().X > -83500.)
                {
                    ++Sofas;
                    TestTrue(TEXT("Rest room upholstery"),G.Materials.IsValidIndex(1) && G.Materials[1] &&
                        G.Materials[1]->GetFName()==TEXT("MI_OrionRestLeather"));
                }
    TestEqual(TEXT("Engineering rest room"),Sofas,4);
    World->DestroyWorld(false);
    return true;
}
#endif
