#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FlightDeck.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInterface.h"
#include "NavLightComponent.h"
#include "OrionLaunchBayComponent.h"
#include "OrionShipActor.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "StaticMeshCompiler.h"
#include "../StarshatterWarsCharacter.h"
#include "ZodiacShipActor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FZodiacBoardingTest, "Starshatter.Fighter.ZodiacRampAndCabinFits",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FZodiacBoardingTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    UClass* Class = LoadClass<AZodiacShipActor>(nullptr, TEXT("/Game/Models/Zodiac/BP_Zodiac.BP_Zodiac_C"));
    if (!TestNotNull(TEXT("Zodiac Blueprint loads"), Class))
        return false;

    AZodiacShipActor* Zodiac = World->SpawnActor<AZodiacShipActor>(Class);
    if (!TestNotNull(TEXT("Zodiac Blueprint spawns"), Zodiac))
        return false;
    Zodiac->SetActorScale3D(FVector(10.));
    if (!TestTrue(TEXT("Rear boarding has all moving assets"), Zodiac->HasRearBoarding()))
        return false;
    if (!TestTrue(TEXT("The Zodiac retains its exterior running lights"), Zodiac->NavLights.Num() > 0))
        return false;
    for (const auto* Light : Zodiac->NavLights)
    {
        TestTrue(TEXT("Running light intensity is reduced from its authored floodlight level"),
            Light->Intensity <= Light->GetDefinition().Intensity * .04f);
        TestTrue(TEXT("Running lights have short local spill"),
            Light->AttenuationRadius <= Light->GetDefinition().Radius * .13f);
    }

    const FTransform Hull = Zodiac->HullMesh->GetComponentTransform();
    auto* DeckActor = World->SpawnActor<AActor>();
    auto* DeckSurface = NewObject<UBoxComponent>(DeckActor);
    DeckActor->SetRootComponent(DeckSurface);
    DeckSurface->InitBoxExtent(FVector(6500., 6500., 30.));
    DeckSurface->SetCollisionProfileName(TEXT("BlockAll"));
    DeckSurface->RegisterComponent();
    DeckActor->SetActorLocation(Hull.TransformPosition(FVector(0., -310., -49.)) - FVector(0., 0., 30.));
    TestFalse(TEXT("An unbound shuttle cannot board"), Zodiac->RequestRearRamp(true));

    ShipDesign Design;
    Design.type = static_cast<int>(CLASSIFICATION::LCA);
    Design.integrity = 1000.;
    FlightDeck Dock;
    Dock.SetLaunchDeck();
    struct FFit { const ANSICHAR* ShipName; const TCHAR* MeshName; FLinearColor Paint; float Accent; };
    const FFit Fits[] = {
        {"ZodiacSWACS", TEXT("SM_ZodiacSWACSFit"), FLinearColor(.011f, .21f, .205f), 0.f},
        {"ZodiacAmbulance", TEXT("SM_ZodiacAmbulanceFit"), FLinearColor(.42f, .014f, .025f), 0.f},
        {"Prospector", TEXT("SM_ZodiacLCATroopFit"), FLinearColor(.175f, .073f, .029f), 1.f},
        {"ZodiacCargo", nullptr, FLinearColor(.040f, .040f, .040f), 0.f},
        {"Zodiac", TEXT("SM_ZodiacLCATroopFit"), FLinearColor(.012f, .047f, .136f), 0.f},
    };
    for (const FFit& Fit : Fits)
    {
        FCStringAnsi::Strncpy(Design.name, Fit.ShipName, UE_ARRAY_COUNT(Design.name));
        Ship Shuttle(Fit.ShipName, "", &Design, 1, 0, nullptr, false);
        Shuttle.SetCarrier(nullptr, &Dock);
        Shuttle.SetFlightPhase(EOPSMode::DOCKED);
        Zodiac->BindRuntimeShip(&Shuttle);
        ON_SCOPE_EXIT { Zodiac->BindRuntimeShip(nullptr); };

        const auto Parts = TInlineComponentArray<UStaticMeshComponent*>(Zodiac);
        UStaticMeshComponent* const* Cabin = Parts.FindByPredicate([](const UStaticMeshComponent* Part)
        {
            return Part->GetFName() == TEXT("CabinMissionFit");
        });
        if (!TestTrue(TEXT("The simulation design selects its cabin"),
            Cabin && (Fit.MeshName ? (*Cabin)->GetStaticMesh() &&
                (*Cabin)->GetStaticMesh()->GetFName() == FName(Fit.MeshName) : !(*Cabin)->GetStaticMesh())))
            return false;
        auto* Material = Zodiac->HullMesh->GetMaterial(Zodiac->HullMesh->GetMaterialIndex(TEXT("Main")));
        FLinearColor Paint;
        float Accent = -1.f;
        TestTrue(TEXT("The simulation design selects its paint"), Material &&
            Material->GetVectorParameterValue(FMaterialParameterInfo(TEXT("LiveryTint")), Paint) && Paint.Equals(Fit.Paint));
        TestTrue(TEXT("Only the mining hull uses the gold accent"), Material &&
            Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("LiveryAccentStrength")), Accent) && Accent == Fit.Accent);

        if (!TestTrue(TEXT("Ramp starts deploying when the deck is in range"), Zodiac->RequestRearRamp(true)))
            return false;
        Zodiac->Tick(.60f);
        TestFalse(TEXT("Ramp is not ready halfway through motion"), Zodiac->IsRearRampOpen());
        Zodiac->Tick(.75f);
        TestTrue(TEXT("Parked shuttle deploys the ramp"), Zodiac->IsRearRampOpen());
        TestFalse(TEXT("Swivel faces the aisle during boarding"), Zodiac->IsSwivelFacingFlight());
        const FVector RampLocation = Zodiac->GetRearRampApproach() + Hull.GetRotation().GetForwardVector() * 30. +
            Hull.GetRotation().GetRightVector() * 130.;
        FHitResult WalkSurface;
        World->LineTraceSingleByChannel(WalkSurface, RampLocation + FVector(0., 0., 280.),
            RampLocation - FVector(0., 0., 180.), ECC_Pawn);
        TestTrue(TEXT("Deployed ramp catches a pawn trace"), WalkSurface.GetActor() == Zodiac);
        Zodiac->SetSwivelFacingFlight(true);
        Zodiac->Tick(.85f);
        TestTrue(TEXT("Pilot seat swivels back to the flight position"), Zodiac->IsSwivelFacingFlight());

        Zodiac->RequestRearRamp(false);
        Zodiac->Tick(1.30f);
        TestFalse(TEXT("Ramp retracts before departure"), Zodiac->IsRearRampOpen());
        Shuttle.SetFlightPhase(EOPSMode::LAUNCH);
        TestFalse(TEXT("Ramp cannot deploy during launch"), Zodiac->RequestRearRamp(true));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionZodiacInspectionTest, "Starshatter.Fighter.ZodiacInspectionBerth",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionZodiacInspectionTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    auto* Layout = LoadObject<UOrionLaunchBayLayout>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay.DA_OrionLaunchBay"));
    auto* OrionClass = LoadClass<AOrionShipActor>(nullptr, TEXT("/Game/Models/Orion/BP_Orion.BP_Orion_C"));
    if (!TestNotNull(TEXT("The Orion layout loads"), Layout) || !TestNotNull(TEXT("The Orion class loads"), OrionClass))
        return false;
    TArray<UStaticMesh*> CollisionMeshes;
    for (const auto& Group : Layout->MeshGroups)
        if (Group.bWalkCollision && Group.Mesh)
            CollisionMeshes.AddUnique(Group.Mesh.Get());
    FStaticMeshCompilingManager::Get().FinishCompilation(CollisionMeshes);

    auto* Orion = World->SpawnActor<AOrionShipActor>(OrionClass);
    if (!TestNotNull(TEXT("The Orion spawns"), Orion))
        return false;
    Orion->SetPresentationUnitsPerMeter(100.);
    auto* Bay = Orion->FindComponentByClass<UOrionLaunchBayComponent>();
    if (!TestTrue(TEXT("The live launch bay loads"), Bay && Bay->LoadLayout(*Orion->HullMesh)))
        return false;
    AZodiacShipActor* Zodiac = nullptr;
    for (TActorIterator<AZodiacShipActor> It(World); It; ++It)
        if (It->ActorHasTag(TEXT("OrionZodiacInspection")))
            Zodiac = *It;
    if (!TestNotNull(TEXT("A Zodiac is parked on the inspection apron"), Zodiac))
        return false;
    TestNull(TEXT("Inspection does not use a sortie slot"), Zodiac->GetRuntimeShip());
    TestEqual(TEXT("The parked Zodiac has its gear down"), Zodiac->GetLandingGearDeployment(), 1.f);
    if (!TestTrue(TEXT("The ramp clears the apron and can be lowered"), Zodiac->RequestRearRamp(true)))
        return false;
    Zodiac->Tick(1.4f);
    if (!TestTrue(TEXT("Visitors can use the ramp"), Zodiac->IsRearRampOpen()))
        return false;
    TestFalse(TEXT("The parked seat has swiveled to face the boarding aisle"), Zodiac->IsSwivelFacingFlight());

    const FTransform Hull = Zodiac->HullMesh->GetComponentTransform();
    const FVector Forward = Hull.GetRotation().GetRightVector();
    const FVector Start = Zodiac->GetRearRampApproach() - Forward * 75.;
    FHitResult Apron;
    if (!TestTrue(TEXT("The boarding route starts on the Orion apron"),
        World->LineTraceSingleByChannel(Apron, Start + FVector(0., 0., 160.),
            Start - FVector(0., 0., 120.), ECC_Pawn) && Apron.GetActor() != Zodiac))
        return false;

    const auto* PilotDefaults = GetDefault<AStarshatterWarsCharacter>();
    const double HalfHeight = PilotDefaults->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    auto* Pilot = World->SpawnActor<AStarshatterWarsCharacter>(
        Apron.ImpactPoint + FVector(0., 0., HalfHeight + 2.), Forward.Rotation());
    if (!TestNotNull(TEXT("The on-foot pilot spawns on the apron"), Pilot))
        return false;
    auto* Movement = Pilot->GetCharacterMovement();
    Movement->bRunPhysicsWithNoController = true;
    Movement->SetMovementMode(MOVE_Walking);
    bool bWalkedRamp = false;
    bool bWalkedCabin = false;
    constexpr float Step = 1.f / 60.f;
    for (int32 Frame = 0; Frame < 600 && !bWalkedCabin; ++Frame)
    {
        Pilot->AddMovementInput(Forward);
        Movement->TickComponent(Step, LEVELTICK_All, nullptr);
        const FVector Local = Hull.InverseTransformPosition(Pilot->GetActorLocation());
        const auto* Base = Cast<UPrimitiveComponent>(Pilot->GetMovementBaseObject());
        const bool bOnZodiac = Movement->IsMovingOnGround() && Base && Base->GetOwner() == Zodiac;
        bWalkedRamp |= bOnZodiac && Local.Y < -247.;
        bWalkedCabin = bOnZodiac && Local.Y >= 105.;
    }
    TestTrue(TEXT("The on-foot pilot walks onto the ramp under movement input"), bWalkedRamp);
    TestTrue(TEXT("The pilot crosses the threshold and reaches the cockpit aisle under movement input"), bWalkedCabin);
    AddInfo(FString::Printf(TEXT("Zodiac walking endpoint in hull coordinates: %s"),
        *Hull.InverseTransformPosition(Pilot->GetActorLocation()).ToString()));
    return true;
}
#endif
