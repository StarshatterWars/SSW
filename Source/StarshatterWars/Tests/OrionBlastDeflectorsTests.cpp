#include "OrionLaunchBayComponent.h"
#include "../Actors/OrionLiftActor.h"
#include "../Actors/OrionCorridorPanel.h"
#include "../Actors/OrionHatchActor.h"
#include "../Actors/PersonnelSlidingDoor.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Algo/Count.h"
#include "Components/BoxComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Interfaces/MovementBaseInterface.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "OrionShipActor.h"
#include "ScopedTestWorldContext.h"
#include "StaticMeshCompiler.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionBlastDeflectorsTest, "Starshatter.Presentation.Orion.BlastDeflectors",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionBlastDeflectorsTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    const auto* Layout = LoadObject<UOrionLaunchBayLayout>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay.DA_OrionLaunchBay"));
    if (!TestNotNull(TEXT("Orion launch layout loads"), Layout))
        return false;

    // The isolated test world loads the layout without opening the authoring
    // map. Finish building the cooked collision before registering its meshes.
    TArray<UStaticMesh*> CollisionMeshes;
    for (const FOrionLaunchMeshGroup& Group : Layout->MeshGroups)
    {
        if (Group.bWalkCollision && Group.Mesh)
            CollisionMeshes.AddUnique(Group.Mesh.Get());
    }
    FStaticMeshCompilingManager::Get().FinishCompilation(CollisionMeshes);

    UClass* OrionClass = LoadClass<AOrionShipActor>(nullptr, TEXT("/Game/Models/Orion/BP_Orion.BP_Orion_C"));
    if (!TestNotNull(TEXT("Live Orion Blueprint loads"), OrionClass))
        return false;
    auto* Orion = World->SpawnActor<AOrionShipActor>(OrionClass);
    if (!TestNotNull(TEXT("Live Orion Blueprint spawns"), Orion))
        return false;
    Orion->SetPresentationUnitsPerMeter(100.0);
    auto* Bay = Orion->FindComponentByClass<UOrionLaunchBayComponent>();
    if (!TestNotNull(TEXT("Launch bay presentation"), Bay) ||
        !TestTrue(TEXT("Launch layout loads"), Bay->LoadLayout(*Orion->HullMesh)))
        return false;

    int32 NamedDoors = 0;
    TSet<int32> LabeledDecks;
    for (TActorIterator<AOrionHatchActor> Door(World); Door; ++Door)
    {
        if (Door->PositionCode.IsEmpty()) continue;
        auto* Front = FindObjectFast<UTextRenderComponent>(*Door, TEXT("FrontPositionCode"));
        auto* Rear = FindObjectFast<UTextRenderComponent>(*Door, TEXT("RearPositionCode"));
        if (!Front || !Rear || !Front->Text.EqualTo(Rear->Text) || Front->Text.IsEmpty())
        {
            AddError(TEXT("Missing or inconsistent hatch lettering"));
            continue;
        }
        if (!Front->Text.EqualTo(Door->PositionCode)) ++NamedDoors;
        LabeledDecks.Add(Door->DeckNumber);
        constexpr double Width[] = {55.4,89.6,112.4}, Z[] = {221.55,233.75,253.75}, Depth[] = {17.2,18.6,21.};
        const int32 Kind = int32(Door->HatchType);
        for (auto* Face : {Front, Rear})
        {
            const FVector P = Face->GetRelativeLocation(), Size = Face->GetTextLocalSize();
            const double Gap = FMath::Abs(P.Y) - Depth[Kind];
            if (!Face->IsVisible() || Gap < 0. || Gap > .3 || Size.Y <= 0. || Size.Z <= 0. ||
                2.*FMath::Abs(P.Z-Z[Kind])+Size.Z > 10.4 || 2.*FMath::Abs(P.X)+Size.Y > Width[Kind] ||
                P.Y * Face->GetRelativeRotation().Vector().Y <= 0.)
                AddError(FString::Printf(TEXT("Outside hatch insert %s"), *Face->Text.ToString()));
        }
    }
    AddInfo(FString::Printf(TEXT("Named hatches %d across %d labeled decks"), NamedDoors, LabeledDecks.Num()));
    TestTrue(TEXT("Crew doors and watch rooms use authored names"), NamedDoors >= 508);
    TestEqual(TEXT("Hatch labels cover the ship"), LabeledDecks.Num(), 14);

    // Exercise the same single leaf used at the command offices and D13 shops.
    auto* Probe = AOrionHatchActor::InstallAtOpening(*Orion, FTransform(FVector(0,0,500000)),
        FVector(-52100,300,7305), EOrionHatchType::Single, 174., 210., false);
    if (!TestNotNull(TEXT("Single hatch"), Probe)) return false;
    auto* LeafVisual = FindObjectFast<UStaticMeshComponent>(Probe, TEXT("LeafMesh"));
    if (!TestNotNull(TEXT("Single leaf"), LeafVisual)) return false;
    Probe->ToggleDoor();
    Probe->Tick(.1f);
    TestFalse(TEXT("Moving leaf remains visible"), LeafVisual->bHiddenInGame);
    Probe->Tick(.5f);
    TestTrue(TEXT("Stowed leaf cannot render on either wall face"), LeafVisual->bHiddenInGame);
    Probe->ToggleDoor();
    Probe->Tick(.5f);
    TestFalse(TEXT("Closed leaf is visible again"), LeafVisual->bHiddenInGame);
    Probe->Destroy();

    int32 FrameBulkheads = 0;
    TSet<FString> ExpectedShopDoors;
    for (int32 Shop = 1; Shop <= 7; ++Shop)
    {
        ExpectedShopDoors.Add(FString::Printf(TEXT("11-10-P%d"), Shop));
        ExpectedShopDoors.Add(FString::Printf(TEXT("11-10-S%d"), Shop));
    }
    for (TActorIterator<AOrionHatchActor> It(World); It; ++It)
    {
        if (It->GetOwner() != Orion || It->HatchType != EOrionHatchType::Bulkhead || It->DeckNumber != 11)
            continue;
        const FString Position = It->PositionCode.ToString();
        if (Position.StartsWith(TEXT("11-10-")) && Position.Len() > 7)
            TestEqual(*FString::Printf(TEXT("Unique Deck 11 aft shop door %s"), *Position),
                ExpectedShopDoors.Remove(Position), 1);
        else
            ++FrameBulkheads;
        TestNotEqual(TEXT("F05 to F06 keeps the center passage open"),
                     It->PositionCode.ToString(), FString(TEXT("11-05-C")));
        TestTrue(TEXT("Deck 11 compartment hatch starts closed and opens on approach"),
                 !It->bStartOpen && It->bOpenOnApproach);
        // Open the leaves for the static clearance sweeps. PIE exercises proximity.
        It->DispatchBeginPlay();
        It->ToggleDoor();
        It->Tick(1.f);
    }
    TestEqual(TEXT("All seven port and seven starboard aft shop doors installed"), ExpectedShopDoors.Num(), 0);
    TestEqual(TEXT("Deck 11 has ten spine and twenty transversal bulkheads"), FrameBulkheads, 30);

    const auto Walk = [this, World, Bay](const TCHAR* Label, FVector From, FVector To)
    {
        const FTransform Frame = Bay->GetComponentTransform();
        FHitResult Hit;
        const bool bBlocked = World->SweepSingleByChannel(Hit, Frame.TransformPosition(From),
            Frame.TransformPosition(To), FQuat::Identity, ECC_Pawn, FCollisionShape::MakeCapsule(42.f, 96.f));
        if (bBlocked)
            AddError(FString::Printf(TEXT("%s blocked by %s at %s"), Label,
                *GetNameSafe(Hit.GetComponent()), *Frame.InverseTransformPosition(Hit.Location).ToString()));
        return !bBlocked;
    };
    for (const double AisleX : { 70225., 70340., 70500., 70870., 71075., 71225. })
        Walk(TEXT("Orion terminal aisle"), FVector(AisleX, -1200, -130), FVector(AisleX, 1650, -130));
    Walk(TEXT("Straight Deck 11 passage from Crew Services"),
         FVector(69100, 0, -132), FVector(55000, 0, -132));
    for (const double Y : {-225., 225.})
    {
        Walk(TEXT("Six-tile Orion entrance shoulder"),
             FVector(69100, Y, -132), FVector(57100, Y, -132));
    }
    const FTransform Deck11Frame = Bay->GetComponentTransform();
    for (double X = 59800.; X <= 69600.; X += 50.)
    {
        FHitResult Ground;
        const bool bSupported = World->LineTraceSingleByChannel(Ground,
            Deck11Frame.TransformPosition(FVector(X, 0, -221)),
            Deck11Frame.TransformPosition(FVector(X, 0, -264)), ECC_Pawn);
        TestTrue(*FString::Printf(TEXT("Straight entrance has floor at %.0f cm"), X), bSupported);
    }
    Walk(TEXT("Deck 11 bridge-lift spine join"), FVector(12600, 0, -132), FVector(11700, 0, -132));
    for (const double Side : {-1., 1.})
    {
        Walk(TEXT("Deck 11 accommodation lift passage"), FVector(63415, 0, -132),
             FVector(63415, Side * 750, -132));
        for (const double Y : {350., 550., 750.})
        {
            FHitResult Ground;
            TestTrue(TEXT("Accommodation lift passage has a solid Deck 11 floor"),
                World->LineTraceSingleByChannel(Ground,
                    Deck11Frame.TransformPosition(FVector(63415, Side * Y, -221)),
                    Deck11Frame.TransformPosition(FVector(63415, Side * Y, -264)), ECC_Pawn));
        }
    }
    for (const double X : {-65000., -48000., -44000., -11000., -3900., 7300., 22000., 32900., 45000., 55000.})
    {
        const FString Route = FString::Printf(TEXT("Deck 11 transverse route at %.0f cm"), X);
        Walk(*Route, FVector(X, -2100, -132), FVector(X, 2100, -132));
        const FTransform Frame = Bay->GetComponentTransform();
        for (const double Y : {-2100., -1300., -600., 0., 600., 1300., 2100.})
        {
            FHitResult Ground;
            const bool bFloorFound = World->LineTraceSingleByChannel(Ground,
                Frame.TransformPosition(FVector(X, Y, -220)),
                Frame.TransformPosition(FVector(X, Y, -255)), ECC_Pawn, FCollisionQueryParams(NAME_None, true));
            TestTrue(*FString::Printf(TEXT("%s has floor at Y %.0f cm"), *Route, Y), bFloorFound);
        }
    }
    for (const double Side : {-1., 1.})
    {
        FHitResult Guard;
        TestTrue(TEXT("Mezzanine catwalk glazing blocks a walk off either edge"),
            World->LineTraceSingleByChannel(Guard,
                Deck11Frame.TransformPosition(FVector(67900., 225. * Side, -132.)),
                Deck11Frame.TransformPosition(FVector(67900., 325. * Side, -132.)), ECC_Pawn));
    }
    for (const double X : {-32500., -17000.})
    {
        for (const double Side : {-1., 1.})
        {
            Walk(TEXT("Former fighter-transfer separator is clear"),
                 FVector(X, 150. * Side, -132.), FVector(X, 420. * Side, -132.));
            for (const double Y : {250., 375., 500., 750., 1000., 1500., 2000.})
            {
                FHitResult Ground;
                TestTrue(TEXT("Former separator approach has continuous Deck 11 support"),
                    World->LineTraceSingleByChannel(Ground,
                        Deck11Frame.TransformPosition(FVector(X, Y * Side, -220.)),
                        Deck11Frame.TransformPosition(FVector(X, Y * Side, -260.)), ECC_Pawn));
            }
        }
    }
    TestTrue(TEXT("Door panels are baked with the live layout"), Layout->DoorPanels.Num() >= 9);
    int32 OwnedSlidingDoors = 0;
    for (TActorIterator<APersonnelSlidingDoor> It(World); It; ++It)
    {
        if (const auto* Hatch = Cast<AOrionHatchActor>(*It); Hatch && Hatch->HatchType == EOrionHatchType::Single)
        {
            for (const auto* Box : TInlineComponentArray<UBoxComponent*>(*It))
                if (Box->GetFName() == TEXT("LeafCollision"))
                    TestTrue(TEXT("Single leaf clears both faces of an 18 cm pocket"),
                        FMath::Abs(Box->GetRelativeLocation().Y) + Box->GetUnscaledBoxExtent().Y <= 4.01);
        }
        auto* Panel = Cast<AOrionCorridorPanel>(It->GetOwner());
        if (!Panel)
        {
            continue;
        }
        ++OwnedSlidingDoors;
        TestTrue(TEXT("Sliding door stays attached to its corridor panel"), It->GetAttachParentActor() == Panel);
        TInlineComponentArray<UBoxComponent*> Boxes(*It);
        const UBoxComponent* const* Leaf = Boxes.FindByPredicate([](const UBoxComponent* Box)
        {
            return Box->GetFName() == TEXT("LeafCollision");
        });
        if (TestNotNull(TEXT("Corridor door has a physical leaf collider"), Leaf ? *Leaf : nullptr))
        {
            TestEqual(TEXT("Closed sliding leaf blocks the pawn"), (*Leaf)->GetCollisionResponseToChannel(ECC_Pawn), ECR_Block);
        }
    }
    const int32 ActivePanelCount = Algo::CountIf(Layout->DoorPanels, [](const FOrionDoorPanelPlacement& Panel)
    {
        const FString Label = Panel.DoorLabel.ToString();
        return Label != TEXT("D11 / FORWARD BULKHEAD") && Label != TEXT("D11 / MIDSHIP BULKHEAD") &&
               Label != TEXT("D11 / AFT BULKHEAD");
    });
    TestEqual(TEXT("Every active door panel owns one sliding door"), OwnedSlidingDoors, ActivePanelCount);
    const int32 ReadyRoomTerminalCount = Algo::CountIf(Layout->Terminals, [](const FOrionTerminalPlacement& Terminal)
    {
        return !Terminal.bDisplayOnly && Terminal.Screen!=EOrionReadyRoomScreen::Wayfinding;
    });
    TestEqual(TEXT("All six ready-room terminals are available"), ReadyRoomTerminalCount, 6);
    for (const FOrionTerminalPlacement& Terminal : Layout->Terminals)
    {
        if (Terminal.bDisplayOnly || Terminal.Screen==EOrionReadyRoomScreen::Wayfinding)
            continue;
        const FVector Position = Terminal.Transform.GetLocation();
        TestTrue(TEXT("Terminal is on the left of the lift"), Position.Y < 0.0);
        Walk(TEXT("Orion port aisle"), FVector(70870, 0, -130), FVector(70870, Position.Y, -130));
        Walk(TEXT("Orion terminal approach"), FVector(70870, Position.Y, -130), FVector(Position.X - 180, Position.Y, -130));
    }

    // Directory stations are approached on their own decks. Sweep the gallery
    // with a standing pilot at each edge of the required 3 m clear lane.
    constexpr double GalleryZ=185.8252861+104.;
    Walk(TEXT("D10 engineering entrance"),{-81800,0,GalleryZ},{-84450,0,GalleryZ});
    Walk(TEXT("D10 stair head"),{-84450,0,GalleryZ},{-84450,-450,GalleryZ});
    for (double Offset : {-108.,0.,108.})
    {
        Walk(TEXT("D10 gallery entry"),{-82500+Offset,0,GalleryZ},{-82500+Offset,2500,GalleryZ});
        Walk(TEXT("D10 gallery turn"),{-93700+Offset,-2500,GalleryZ},{-93700+Offset,2500,GalleryZ});
        for (double Y : {-2500.,2500.})
            Walk(TEXT("D10 engine catwalk"),{-82500,Y+Offset,GalleryZ},{-93700,Y+Offset,GalleryZ});
    }
    Walk(TEXT("D14 engineering service passage"),{-83700,-4700,-5396},{-84800,-4700,-5396});
    Walk(TEXT("D14 service stair approach"),{-84800,-4700,-5396},{-84800,-700,-5396});
    Walk(TEXT("D14 service landing"),{-84800,-700,-5396},{-84450,-700,-5396});

    TActorIterator<AOrionCorridorSectionActor> Corridor(World);
    if (!TestTrue(TEXT("Addressable corridor sections load"), static_cast<bool>(Corridor)))
        return false;
    auto* Section = *Corridor;
    UInstancedStaticMeshComponent* Guides = nullptr;
    for (auto* Part : TInlineComponentArray<UInstancedStaticMeshComponent*>(Section))
        if (Part->GetFName() == TEXT("DeckGuides"))
            Guides = Part;
    if (!TestNotNull(TEXT("Section has floor guides"), Guides))
        return false;
    TestEqual(TEXT("Two inset deck guides"), Guides->GetInstanceCount(), 2);
    TestEqual(TEXT("Guide state defaults to light gray"), Guides->GetMaterial(0), Section->Section.NormalGuide.Get());
    TestTrue(TEXT("Section address is selectable"), Bay->SetCorridorSectionAlert(Section->Section.SectionId, EOrionCorridorAlert::Yellow));
    TestEqual(TEXT("Selected section shows yellow"), Guides->GetMaterial(0), Section->Section.YellowGuide.Get());
    Bay->SetLaunchAlert(true);
    TestEqual(TEXT("Launch alert shows red"), Guides->GetMaterial(0), Section->Section.RedGuide.Get());
    Bay->SetLaunchAlert(false);
    TestEqual(TEXT("Section returns to yellow"), Guides->GetMaterial(0), Section->Section.YellowGuide.Get());
    Bay->SetCorridorAlert(EOrionCorridorAlert::Normal);

    TArray<UInstancedStaticMeshComponent*> DoorPanels;
    for (auto* Panel : TInlineComponentArray<UInstancedStaticMeshComponent*>(Orion))
        if (Panel->GetStaticMesh() && Panel->GetStaticMesh()->GetName().StartsWith(TEXT("SM_OrionLaunchTransfer_")))
            DoorPanels.Add(Panel);
    if (!TestEqual(TEXT("Two bespoke transfer shutters load"), DoorPanels.Num(), 2))
        return false;

    TArray<USpotLightComponent*> Floodlights;
    for (auto* Light : TInlineComponentArray<USpotLightComponent*>(Orion))
        if (DoorPanels.Contains(Cast<UInstancedStaticMeshComponent>(Light->GetAttachParent())))
            Floodlights.Add(Light);
    TestEqual(TEXT("Each face has ten attached floodlights"), Floodlights.Num(), 40);
    const auto CheckLampColor = [this, &Floodlights, &DoorPanels](const TCHAR* Label, const FLinearColor& Expected)
    {
        for (const USpotLightComponent* Light : Floodlights)
            TestTrue(Label, Light->GetLightColor().Equals(Expected, .015f));
        for (const UInstancedStaticMeshComponent* Panel : DoorPanels)
        {
            const int32 Slot = Panel->GetMaterialIndex(TEXT("AlertFloodLens"));
            FLinearColor Emissive = FLinearColor::Black;
            UMaterialInterface* Material = Panel->GetMaterial(Slot);
            const bool bHasColor = Material && Material->GetVectorParameterValue(
                FMaterialParameterInfo(TEXT("HatchLampColor")), Emissive);
            TestTrue(TEXT("Emissive door lenses follow the floodlight color"),
                bHasColor && FMath::IsNearlyEqual(Emissive.R, Expected.R * 3.f, .03f) &&
                FMath::IsNearlyEqual(Emissive.G, Expected.G * 3.f, .03f) &&
                FMath::IsNearlyEqual(Emissive.B, Expected.B * 3.f, .03f));
        }
    };
    CheckLampColor(TEXT("Normal transfer lighting is cool white"), FLinearColor(.83f, .91f, 1.f));
    Bay->SetCorridorAlert(EOrionCorridorAlert::Yellow);
    CheckLampColor(TEXT("Yellow alert turns transfer floods amber"), FLinearColor(1.f, .58f, .055f));
    Bay->SetLaunchAlert(true);
    CheckLampColor(TEXT("Launch alert overrides amber with red"), FLinearColor(1.f, .038f, .028f));
    Bay->SetLaunchAlert(false);
    CheckLampColor(TEXT("Transfer floods return to amber after launch"), FLinearColor(1.f, .58f, .055f));
    Bay->SetCorridorAlert(EOrionCorridorAlert::Normal);

    const auto CheckDoorPassage = [this, World, &DoorPanels](bool bExpectBlocked)
    {
        for (const auto* Panel : DoorPanels)
        {
            FTransform Mount;
            if (!TestTrue(TEXT("The shutter has a mounted mesh instance"), Panel->GetInstanceTransform(0, Mount, false)))
                continue;
            const FTransform Frame = Panel->GetAttachParent()->GetComponentTransform();
            const FVector Entrance = Mount.TransformPosition(FVector(0., 0., 750.));
            const FVector Across = Mount.TransformVectorNoScale(FVector(0., 430., 0.));
            FHitResult Hit;
            const bool bBlocked = World->SweepSingleByChannel(Hit, Frame.TransformPosition(Entrance - Across),
                Frame.TransformPosition(Entrance + Across), Frame.GetRotation(), ECC_Pawn,
                FCollisionShape::MakeCapsule(42.f, 96.f));
            TestEqual(bExpectBlocked ? TEXT("Closed shutter blocks the transfer passage") :
                TEXT("Open shutter clears the transfer passage"), bBlocked, bExpectBlocked);
        }
    };
    CheckDoorPassage(true);
    TArray<FVector> ClosedLightPositions;
    for (const auto* Light : Floodlights)
        ClosedLightPositions.Add(Light->GetComponentLocation());
    Bay->SetTransferDoorOpening(1.f);
    for (const auto* Panel : DoorPanels)
        TestEqual(TEXT("The open shutter lowers below the deck"), Panel->GetRelativeLocation().Z, -1680.0);
    for (int32 Index = 0; Index < Floodlights.Num(); ++Index)
        TestTrue(TEXT("Floodlight travels with the shutter"),
            Floodlights[Index]->GetComponentLocation().Equals(ClosedLightPositions[Index] +
                Bay->GetComponentTransform().TransformVector(FVector(0., 0., -1680.)), .1));
    CheckDoorPassage(false);
    Bay->SetTransferDoorOpening(0.f);
    for (const auto* Panel : DoorPanels)
        TestTrue(TEXT("The closed shutter returns to its mounted position"), Panel->GetRelativeLocation().IsNearlyZero());
    CheckDoorPassage(true);

    TArray<USceneComponent*> Hinges;
    for (auto* Plate : TInlineComponentArray<UStaticMeshComponent*>(Orion))
    {
        const auto* Material = Plate->GetMaterial(0);
        if (!Material || Material->GetFName() != TEXT("M_OrionBlastDeflector"))
            continue;
        TestEqual(TEXT("Deflector is visual only"), Plate->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
        TestEqual(TEXT("Deflector is 28 metres wide"), Plate->GetRelativeScale3D().Y, 28.0);
        Hinges.Add(Plate->GetAttachParent());
    }
    if (!TestEqual(TEXT("One separate deflector per launch tube"), Hinges.Num(), 2))
        return false;

    Hinges.Sort([](const USceneComponent& A, const USceneComponent& B)
        { return A.GetRelativeLocation().Y > B.GetRelativeLocation().Y; });
    for (int32 Lane = 0; Lane < Hinges.Num(); ++Lane)
    {
        const FVector Rail(86500.0, Lane == 0 ? 5700.0 : -5700.0, -2000.0);
        const FVector Launch = Bay->GetComponentTransform().TransformPosition(Rail);
        Bay->AlignBlastDeflector(Lane, Launch);
        const FVector Hinge = Hinges[Lane]->GetRelativeLocation();
        TestTrue(TEXT("Deflector sits on the tube centerline just aft of the launch point"),
            FMath::IsNearlyEqual(Hinge.Y, Rail.Y, 0.1) && FMath::IsNearlyEqual(Hinge.X, Rail.X - 1350.0, 0.1));

        FVector Eye, LookAt;
        if (TestTrue(TEXT("Launch camera is available"), Bay->GetLaunchPointCamera(Launch, Eye, LookAt)))
        {
            const FVector LocalEye = Bay->GetComponentTransform().InverseTransformPosition(Eye);
            const FVector LocalTarget = Bay->GetComponentTransform().InverseTransformPosition(LookAt);
            TestTrue(TEXT("Camera is fixed just ahead of the launch point looking aft into the tube"),
                LocalEye.X > Rail.X && LocalTarget.X < Rail.X && FMath::IsNearlyEqual(LocalTarget.Y, Rail.Y, 0.1));
        }
        if (TestTrue(TEXT("Down-tube camera is available"), Bay->GetLaunchPointCamera(Launch, Eye, LookAt, 1.0)))
        {
            const FVector LocalEye = Bay->GetComponentTransform().InverseTransformPosition(Eye);
            const FVector LocalTarget = Bay->GetComponentTransform().InverseTransformPosition(LookAt);
            TestTrue(TEXT("Camera ends behind the launch point looking down the tube"),
                LocalEye.X < Rail.X && LocalTarget.X > Rail.X && FMath::IsNearlyEqual(LocalTarget.Y, Rail.Y, 0.1));
        }
        UStaticMeshComponent* FighterHull = NewObject<UStaticMeshComponent>(Orion);
        FighterHull->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
        FighterHull->AttachToComponent(Bay, FAttachmentTransformRules::KeepRelativeTransform);
        FighterHull->SetRelativeLocation(Rail);
        FighterHull->SetRelativeScale3D(FVector(40.0, 5.0, 3.0));
        FighterHull->RegisterComponent();
        Bay->AlignBlastDeflector(Lane, Launch, FighterHull);
        const double AftHingeX = Hinges[Lane]->GetRelativeLocation().X;
        TestEqual(TEXT("Long fighter's deflector clears its aft hull by 500 cm"), AftHingeX, Rail.X - 2500.0);
        Bay->AlignBlastDeflector(Lane, Launch);
        TestEqual(TEXT("Deflector stays aft while the fighter launches"), Hinges[Lane]->GetRelativeLocation().X, AftHingeX);
        FighterHull->DestroyComponent();

        const uint8 Powered = 1 << Lane;
        Bay->UpdateBlastDeflectors(Powered, 1.f);
        TestEqual(TEXT("Powered deflector passes through 30 degrees halfway through deployment"),
            Hinges[Lane]->GetRelativeRotation().Pitch, -30.0);
        Bay->UpdateBlastDeflectors(Powered, 1.f);
        for (int32 Index = 0; Index < Hinges.Num(); ++Index)
            TestEqual(TEXT("Powered deflector is 60 degrees, others are flush"),
                Hinges[Index]->GetRelativeRotation().Pitch, Index == Lane ? -60.0 : 0.0);
    }
    Bay->UpdateBlastDeflectors(0, 1.f);
    TestEqual(TEXT("Deflector passes through 30 degrees halfway through retraction"),
        Hinges.Last()->GetRelativeRotation().Pitch, -30.0);
    Bay->UpdateBlastDeflectors(0, 1.f);
    for (const auto* Hinge : Hinges)
        TestTrue(TEXT("Deflector returns flush"), Hinge->GetRelativeRotation().IsNearlyZero());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionPilotLiftTest, "Starshatter.Presentation.Orion.PilotLift",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionPilotLiftTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    auto* Orion = World->SpawnActor<AOrionShipActor>();
    auto* Bay = Orion->FindComponentByClass<UOrionLaunchBayComponent>();
    if (!TestTrue(TEXT("Orion live layout loads"), Bay && Bay->LoadLayout(*Orion->HullMesh)))
        return false;
    TActorIterator<AOrionIslandElevator> It(World);
    if (!TestTrue(TEXT("The live layout spawns the pilot lift"), static_cast<bool>(It)))
        return false;
    auto* Lift = *It;
    Lift->DispatchBeginPlay();
    UStaticMeshComponent* Platform = nullptr;
    for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(Lift))
        if (Part->GetFName() == TEXT("Platform"))
            Platform = Part;
    if (!TestNotNull(TEXT("The pilot lift has a moving platform"), Platform))
        return false;

    UClass* MannyClass = LoadClass<ACharacter>(nullptr,
        TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter.BP_ThirdPersonCharacter_C"));
    if (!TestNotNull(TEXT("Manny Blueprint"), MannyClass))
        return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FTransform Frame = Lift->GetActorTransform();
    auto* Character = World->SpawnActor<ACharacter>(MannyClass, Frame.TransformPosition(FVector(260, 0, 1910)), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("Manny at the center-island lift"), Character))
        return false;
    Character->GetCharacterMovement()->SetUpdatedComponent(Character->GetCapsuleComponent());
    // The fixture positions Manny directly on the base and isolates based movement.
    Character->SetActorEnableCollision(false);
    Character->SetActorLocation(Frame.TransformPosition(FVector(270, 0, 1910)));
    FMovementBaseInterfaceData MovementBase(Platform);
    Character->SetBase(&MovementBase);
    TestFalse(TEXT("A based Manny cannot trigger an external island lift call"), Lift->CallFromLanding(*Character));
    Character->SetBase(static_cast<FMovementBaseInterfaceData*>(nullptr));
    TestTrue(TEXT("Upper landing calls the lift"), Lift->CallFromLanding(*Character));
    for (int32 Step = 0; Step < 100; ++Step)
        Lift->Tick(.1f);
    TestTrue(TEXT("The platform rises to the mezzanine"), FMath::IsNearlyEqual(Platform->GetRelativeLocation().Z, 1800.0, .01));

    Character->SetActorLocation(Frame.TransformPosition(FVector(260, 0, 110)));
    TestTrue(TEXT("Lower landing calls the lift"), Lift->CallFromLanding(*Character));
    for (int32 Step = 0; Step < 100; ++Step)
        Lift->Tick(.1f);
    TestTrue(TEXT("The platform returns to the flight deck"), FMath::IsNearlyZero(Platform->GetRelativeLocation().Z));

    auto* Caller = World->SpawnActor<ACharacter>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("Second island landing caller"), Caller))
        return false;
    for (const double FloorHeight : {1800.0, 0.0})
    {
        Character->SetActorLocation(Frame.TransformPosition(FVector(0, 0, Platform->GetRelativeLocation().Z + 110)));
        Character->SetBase(&MovementBase);
        Caller->SetActorLocation(Frame.TransformPosition(FVector(260, 0, FloorHeight + 110)));
        TestTrue(TEXT("The island lift responds to the destination landing"), Lift->CallFromLanding(*Caller));
        for (int32 Step = 0; Step < 100; ++Step)
        {
            Lift->Tick(.1f);
            Character->GetCharacterMovement()->UpdateBasedMovement(.1f);
            Character->GetCharacterMovement()->SaveBaseLocation();
        }
        TestEqual(TEXT("Island lift docks at the requested height"), Platform->GetRelativeLocation().Z, static_cast<double>(FloorHeight), .01);
        TestEqual(TEXT("Manny maintains his height above the island lift platform"),
            Frame.InverseTransformPosition(Character->GetActorLocation()).Z - Platform->GetRelativeLocation().Z, 110.0, 2.0);
        Character->SetBase(static_cast<FMovementBaseInterfaceData*>(nullptr));
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionBridgeLiftStopsTest, "Starshatter.Presentation.Orion.BridgeLiftStops",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionBridgeLiftStopsTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    auto* Orion = World->SpawnActor<AOrionShipActor>();
    auto* Bay = Orion->FindComponentByClass<UOrionLaunchBayComponent>();
    if (!TestTrue(TEXT("Orion live layout loads"), Bay && Bay->LoadLayout(*Orion->HullMesh)))
        return false;
    AOrionLiftActor* Lift = nullptr;
    TArray<AOrionLiftActor*> AccommodationLifts;
    for (TActorIterator<AOrionLiftActor> It(World); It; ++It)
    {
        if (It->Stops.Num() == 9)
            Lift = *It;
        else if (It->Stops.Num() == 3)
        {
            AccommodationLifts.Add(*It);
            TestTrue(TEXT("Accommodation selectors serve decks 10, 11 and 12"),
                It->Stops[0].Deck == 12 && It->Stops[1].Deck == 11 && It->Stops[2].Deck == 10);
            TestEqual(TEXT("Deck 11 stop is midway between the other floors"),
                It->Stops[1].Height, (It->Stops[0].Height + It->Stops[2].Height) / 2.f);
        }
    }
    TestEqual(TEXT("Both accommodation lifts have deck selectors"), AccommodationLifts.Num(), 2);
    if (!TestNotNull(TEXT("The live layout spawns the multi-deck bridge lift"), Lift))
        return false;
    Lift->DispatchBeginPlay();

    UStaticMeshComponent* Platform = nullptr;
    for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(Lift))
        if (Part->GetFName() == TEXT("Platform"))
            Platform = Part;
    if (!TestNotNull(TEXT("The bridge lift has a platform"), Platform)
        || !TestEqual(TEXT("Decks 10 through 2 have landings"), Lift->Stops.Num(), 9))
        return false;

    UClass* MannyClass = LoadClass<ACharacter>(nullptr,
        TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter.BP_ThirdPersonCharacter_C"));
    if (!TestNotNull(TEXT("Manny Blueprint"), MannyClass))
        return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Character = World->SpawnActor<ACharacter>(MannyClass, FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("Manny at the bridge lift"), Character))
        return false;
    Character->GetCharacterMovement()->SetUpdatedComponent(Character->GetCapsuleComponent());
    // The fixture positions Manny directly on the base and isolates based movement.
    Character->SetActorEnableCollision(false);
    const FTransform Frame = Lift->GetActorTransform();
    for (const int32 Direction : {1, -1})
    {
        for (int32 Index = Direction > 0 ? 0 : Lift->Stops.Num() - 1;
             Lift->Stops.IsValidIndex(Index); Index += Direction)
        {
            const FOrionLiftStop& Stop = Lift->Stops[Index];
            Character->SetActorLocation(Frame.TransformPosition(FVector(260, 0, Stop.Height + 110)));
            TestTrue(FString::Printf(TEXT("Deck %d calls the lift"), Stop.Deck), Lift->CallFromLanding(*Character));
            for (int32 Step = 0; Step < 120; ++Step)
                Lift->Tick(.1f);
            const FVector PlatformLocation = Platform->GetRelativeLocation();
            TestTrue(FString::Printf(TEXT("Lift docks vertically at deck %d"), Stop.Deck),
                     PlatformLocation.Equals(FVector(0, 0, Stop.Height), .01));
        }
    }
    for (const int32 Index : {1, 0})
    {
        const FOrionLiftStop& Destination = Lift->Stops[Index];
        Character->SetActorLocation(Frame.TransformPosition(
            FVector(0, 0, Platform->GetRelativeLocation().Z + 110)));
        TestFalse(TEXT("Bridge panel rejects a Manny outside the moving base"), Lift->SelectDeck(Character, Destination.Deck));
        FMovementBaseInterfaceData MovementBase(Platform);
        Character->SetBase(&MovementBase);
        TestTrue(TEXT("Manny on the bridge lift platform can select a deck"), Lift->SelectDeck(Character, Destination.Deck));
        for (int32 Step = 0; Step < 120; ++Step)
        {
            Lift->Tick(.1f);
            Character->GetCharacterMovement()->UpdateBasedMovement(.1f);
            Character->GetCharacterMovement()->SaveBaseLocation();
        }
        TestEqual(TEXT("Bridge lift docks at the requested height"), Platform->GetRelativeLocation().Z, static_cast<double>(Destination.Height), .01);
        TestEqual(TEXT("Manny maintains his height above the bridge lift platform"),
            Frame.InverseTransformPosition(Character->GetActorLocation()).Z - Platform->GetRelativeLocation().Z, 110.0, 2.0);
        Character->SetBase(static_cast<FMovementBaseInterfaceData*>(nullptr));
    }
    for (AOrionLiftActor* AccommodationLift : AccommodationLifts)
    {
        AccommodationLift->DispatchBeginPlay();
        auto* Cab = FindObjectFast<UStaticMeshComponent>(AccommodationLift, FName(TEXT("Platform")));
        if (!TestNotNull(TEXT("Accommodation lift platform"), Cab))
            continue;
        for (const int32 Index : {1, 2, 1, 0})
        {
            const FOrionLiftStop& Stop = AccommodationLift->Stops[Index];
            Character->SetActorLocation(AccommodationLift->GetActorTransform().TransformPosition(
                FVector(260, 0, Stop.Height + 110)));
            TestTrue(TEXT("Accommodation landing calls the cab"), AccommodationLift->CallFromLanding(*Character));
            for (int32 Step = 0; Step < 120; ++Step)
                AccommodationLift->Tick(.1f);
            TestTrue(TEXT("Accommodation cab docks at the requested deck"),
                FMath::IsNearlyEqual(Cab->GetRelativeLocation().Z, Stop.Height, .01));
        }
    }
    return true;
}
#endif
