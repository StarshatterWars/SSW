#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FlightDeck.h"
#include "Ship.h"
#include "ShipDesign.h"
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
    struct FFit { const ANSICHAR* ShipName; const TCHAR* MeshName; };
    const FFit Fits[] = {
        {"Zodiac", TEXT("SM_ZodiacLCATroopFit")},
        {"ZodiacSWACS", TEXT("SM_ZodiacSWACSFit")},
        {"ZodiacAmbulance", TEXT("SM_ZodiacAmbulanceFit")},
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
            Cabin && (*Cabin)->GetStaticMesh() && (*Cabin)->GetStaticMesh()->GetFName() == FName(Fit.MeshName)))
            return false;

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
#endif
