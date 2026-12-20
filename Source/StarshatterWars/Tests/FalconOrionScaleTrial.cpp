#include "WorldPresentationScale.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AssetCompilingManager.h"
#include "CameraManager.h"
#include "Components/LightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DataTable.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "FarcasterEffectActor.h"
#include "FlightDeck.h"
#include "GameStructs_System.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "LandingGear.h"
#include "Templates/UnrealTemplate.h"
#include "OrionShipActor.h"
#include "OrionTowComponent.h"
#include "OrionDeckRoles.h"
#include "OrionLaunchBayComponent.h"
#include "FighterActor.h"
#include "FighterLandingGearComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NativeShipGeometry.h"
#include "NavLightComponent.h"
#include "NiagaraComponent.h"
#include "QuantumEffectsActor.h"
#include "RenderingThread.h"
#include "ScopedTestWorldContext.h"
#include "ShaderCompiler.h"
#include "Ship.h"
#include "SpaceBoost.h"
#include "ShipActor.h"
#include "ShipDesignRegistry.h"
#include "ShipVisualCatalog.h"
#include "Sim.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "StarshatterShipDesignSubsystem.h"
#include "StarshatterWeaponDesignSubsystem.h"
#include "TravelEffectScale.h"
#include "TravelVortexActor.h"
#include "WeaponDesignRegistry.h"

namespace
{
class FScaleTrialSimulation : public Sim
{
public:
    explicit FScaleTrialSimulation(StarSystem& System) : Sim(nullptr) { star_system = &System; }
};
class FScaleTrialCamera : public CameraManager
{
public:
    explicit FScaleTrialCamera(CameraManager* PreviousCamera) : Previous(PreviousCamera) {}
    ~FScaleTrialCamera() override { instance = Previous; }
private:
    CameraManager* Previous;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFalconOrionScaleTrial, "Starshatter.Presentation.WorldScale.FalconOnOrion",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFalconOrionScaleTrial::RunTest(const FString&)
{
    using namespace SSWWorldPresentation;
    UDataTable* Table = NewObject<UDataTable>();
    if (!TestTrue(TEXT("Live ship catalog imported"), UStarshatterShipDesignSubsystem::ImportJsonCatalog(
        *Table, FPaths::ProjectContentDir() / TEXT("GameData/Ships/ships.json")))) return false;

    const FShipDesign* FalconRow = Table->FindRow<FShipDesign>(TEXT("Falcon"), TEXT("Scale trial"));
    const FShipDesign* OrionRow = Table->FindRow<FShipDesign>(TEXT("Orion"), TEXT("Scale trial"));
    if (!TestNotNull(TEXT("Falcon design"), FalconRow) || !TestNotNull(TEXT("Orion design"), OrionRow) ||
        !TestTrue(TEXT("Orion has an authored launch slot"), !OrionRow->FlightDeck.IsEmpty() &&
            !OrionRow->FlightDeck[0].Slots.IsEmpty())) return false;

    const auto PreviousDesigns = ShipDesignRegistry::GetAll();
    const auto PreviousWeapons = WeaponDesignRegistry::GetAll();
    ON_SCOPE_EXIT
    {
        ShipDesignRegistry::Clear();
        WeaponDesignRegistry::Clear();
        for (const auto& Entry : PreviousWeapons)
            WeaponDesignRegistry::RegisterDesign(Entry.Key, Entry.Value);
        for (const auto& Entry : PreviousDesigns)
            ShipDesignRegistry::RegisterDesign(Entry.Key, Entry.Value);
    };
    UDataTable* Weapons = NewObject<UDataTable>();
    if (!TestTrue(TEXT("Live weapon dependencies imported"),
        UStarshatterWeaponDesignSubsystem::ImportJsonCatalog(*Weapons,
            FPaths::ProjectContentDir() / TEXT("GameData/Weapons/wep.json")))) return false;
    for (const auto& Entry : Weapons->GetRowMap())
        WeaponDesignRegistry::RegisterDesign(Entry.Key, *reinterpret_cast<const FWeaponDesign*>(Entry.Value));
    const FName TestDesign(TEXT("ScaleTrialFalcon"));
    const FName CarrierDesign(TEXT("ScaleTrialOrion"));
    ShipDesignRegistry::RegisterDesign(TestDesign, *FalconRow);
    ShipDesignRegistry::RegisterDesign(CarrierDesign, *OrionRow);
    auto* Design = ShipDesignRegistry::FindLegacy(TestDesign);
    auto* NativeCarrier = ShipDesignRegistry::FindLegacy(CarrierDesign);
    if (!TestNotNull(TEXT("Native Falcon design"), Design) ||
        !TestNotNull(TEXT("Native Orion design"), NativeCarrier)) return false;
    Ship Fighter("Falcon", "", Design, 1, 0, nullptr, false);
    Ship Carrier("Orion", "", NativeCarrier, 1, 0, nullptr, false);
    TestEqual(TEXT("Falcon retains its dry limit"), Fighter.GetVLimit(), 290.);
    TestEqual(TEXT("Renamed trial hull keeps standard boost"), SSWBoost::Limit(Fighter), Fighter.GetVLimit()*1.5);
    TestEqual(TEXT("Carrier retains its original boost envelope"), SSWBoost::Limit(Carrier), Carrier.GetVLimit()*1.5);

    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    UClass* FalconClass = ShipVisualCatalog::Resolve(TEXT("Falcon"), FalconRow->Model);
    UClass* OrionClass = ShipVisualCatalog::Resolve(TEXT("Orion"), OrionRow->Model);
    if (!TestNotNull(TEXT("Falcon visual class"), FalconClass) || !TestNotNull(TEXT("Orion visual class"), OrionClass))
        return false;
    auto* Falcon = World->SpawnActor<AShipActor>(FalconClass);
    auto* Orion = World->SpawnActor<AShipActor>(OrionClass);
    if (!TestNotNull(TEXT("Falcon visual"), Falcon) || !TestNotNull(TEXT("Orion visual"), Orion) ||
        !TestNotNull(TEXT("Falcon hull"), Falcon->HullMesh) || !TestNotNull(TEXT("Orion hull"), Orion->HullMesh))
        return false;
    Falcon->BindRuntimeShip(&Fighter);
    Orion->BindRuntimeShip(&Carrier);
    ON_SCOPE_EXIT { Falcon->BindRuntimeShip(nullptr); Orion->BindRuntimeShip(nullptr); };

    const FVector Slot = ToUnrealAxes(OrionRow->FlightDeck[0].Slots[0].Location);
    Falcon->SetActorLocation(Slot);
    const FTransform FalconSimulationHull = Falcon->GetSimulationPartTransform(*Falcon->HullMesh);
    const FVector FalconDimensions = Falcon->HullMesh->GetStaticMesh()->GetBoundingBox()
        .TransformBy(FalconSimulationHull).GetSize();
    TestTrue(TEXT("Falcon hull stays within 20 cm of the authored dimensions"),
        FalconDimensions.Equals(FVector(24.0, 18.0, 4.5), 0.2));
    const FTransform OrionSimulationHull = Orion->GetSimulationPartTransform(*Orion->HullMesh);
    const FQuat HullHeading = Falcon->HullMesh->GetComponentQuat();
    const FVector Chase = Fighter.GetChaseLocation();
    const double Radius = FMath::Max(double(Fighter.GetRadius()), 1.0);
    const FVector CameraOffset(-FMath::Max(FMath::Abs(Chase.Y), Radius * 3.0), 0,
        FMath::Max(FMath::Abs(Chase.Z), Radius * 1.25));
    const FVector LegacyAim = Slot;
    const FVector LegacyCamera = LegacyAim + CameraOffset;
    const FRotator ViewRotation = (LegacyAim - LegacyCamera).Rotation();

    auto* CaptureCamera = World->SpawnActor<ASceneCapture2D>();
    auto* Light = World->SpawnActor<ADirectionalLight>();
    Light->SetActorRotation(FRotator(-35, -25, 0));
    Light->GetLightComponent()->SetCastShadows(false);
    auto* Capture = CaptureCamera->GetCaptureComponent2D();
    Capture->bCaptureEveryFrame = false;
    Capture->bCaptureOnMovement = false;
    Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
    Capture->ShowOnlyActorComponents(Falcon, true);
    Capture->ShowOnlyActorComponents(Orion, true);
    Capture->CaptureSource = SCS_FinalColorLDR;
    Capture->FOVAngle = 75.f;
    auto* Target = NewObject<UTextureRenderTarget2D>(Capture);
    constexpr int32 Width = 960;
    constexpr int32 Height = 540;
    Target->InitCustomFormat(Width, Height, PF_B8G8R8A8, false);
    Target->UpdateResourceImmediate();
    Capture->TextureTarget = Target;
    const FString OutputDir = FPaths::ProjectSavedDir() / TEXT("Automation/Phase6FalconOrion");
    IFileManager::Get().MakeDirectory(*OutputDir, true);

    const auto SaveView = [&](const TCHAR* Name, const FVector& Position, const FRotator& Rotation,
        TArray<FColor>* CapturedPixels = nullptr)
    {
        CaptureCamera->SetActorLocationAndRotation(Position, Rotation);
        World->SendAllEndOfFrameUpdates();
        Capture->CaptureScene();
        FlushRenderingCommands();
        FAssetCompilingManager::Get().FinishAllCompilation();
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
        Capture->CaptureScene();
        FlushRenderingCommands();
        TArray<FColor> Pixels;
        auto* Resource = Target->GameThread_GetRenderTargetResource();
        if (!Resource)
        {
            AddError(TEXT("Falcon scale captures require a rendering device. Run without -nullrhi."));
            return false;
        }
        if (!Resource->ReadPixels(Pixels)) return false;
        const bool bHasGeometry = Pixels.ContainsByPredicate([](const FColor& Pixel)
            { return Pixel.R > 10 || Pixel.G > 10 || Pixel.B > 10; });
        TArray64<uint8> PNG;
        FImageUtils::PNGCompressImageArray(Width, Height, Pixels, PNG);
        if (CapturedPixels) *CapturedPixels = MoveTemp(Pixels);
        return bHasGeometry && FFileHelper::SaveArrayToFile(PNG, *(OutputDir / Name));
    };

    TestTrue(TEXT("Baseline is visible on the integrated renderer"), SaveView(TEXT("Legacy.png"), LegacyCamera, ViewRotation));
    const FVector LegacyExtent = Falcon->HullMesh->Bounds.BoxExtent;
    Orion->SetPresentationUnitsPerMeter(FullSizeUnitsPerMeter);
    Falcon->SetPresentationUnitsPerMeter(FullSizeUnitsPerMeter);
    Falcon->SetActorLocation(Slot * FullSizeUnitsPerMeter);
    TestTrue(TEXT("Falcon collision part retains the same simulation transform"),
        Falcon->GetSimulationPartTransform(*Falcon->HullMesh).Equals(FalconSimulationHull, 0.0001));
    TestTrue(TEXT("Orion collision part retains the same simulation transform"),
        Orion->GetSimulationPartTransform(*Orion->HullMesh).Equals(OrionSimulationHull, 0.0001));
    TestTrue(TEXT("Falcon world bounds grow by exactly 100"), Falcon->HullMesh->Bounds.BoxExtent.Equals(
        LegacyExtent * FullSizeUnitsPerMeter, 0.25));
    TestTrue(TEXT("Scale preserves the cooked Falcon hull orientation"), Falcon->HullMesh->GetComponentQuat().Equals(
        HullHeading, UE_KINDA_SMALL_NUMBER));
    AddInfo(FString::Printf(TEXT("Falcon cooked hull relative rotation: %s"), *Falcon->HullMesh->GetRelativeRotation().ToString()));
    const FVector ScaledCamera = LegacyCamera * FullSizeUnitsPerMeter;
    TestTrue(TEXT("Camera-to-Falcon distance grows by exactly 100"),
        (Falcon->GetActorLocation() - ScaledCamera).Equals((LegacyAim - LegacyCamera) * FullSizeUnitsPerMeter));
    TestTrue(TEXT("Full-scale scene is visible"), SaveView(TEXT("FullScale.png"), ScaledCamera, ViewRotation));
    const TInlineComponentArray<UNavLightComponent*> Lights(Falcon);
    TestTrue(TEXT("Falcon has functional point lights"), !Lights.IsEmpty());
    // Treat the rescaled light as newly installed, as it will be at mission spawn.
    // Updating a registered preview light between same-frame captures can leave stale GPU Scene data.
    for (UNavLightComponent* NavLight : Lights) NavLight->UnregisterComponent();
    FlushRenderingCommands();
    for (UNavLightComponent* NavLight : Lights)
    {
        const float LegacyRadius = NavLight->AttenuationRadius;
        NavLight->SetGlobalMultipliers(1.f, static_cast<float>(FullSizeUnitsPerMeter));
        TestTrue(TEXT("Point-light range follows the visual scale"),
            FMath::IsNearlyEqual(double(NavLight->AttenuationRadius), LegacyRadius * FullSizeUnitsPerMeter, 0.1));
        NavLight->RegisterComponent();
    }
    TArray<FColor> DeckPixels;
    TestTrue(TEXT("Scale-adjusted nav-light scene is visible"),
        SaveView(TEXT("FullScaleNavLights.png"), ScaledCamera, ViewRotation, &DeckPixels));
    const FVector BayDirection = ToUnrealAxes(OrionRow->FlightDeck[0].EndPoint - OrionRow->FlightDeck[0].StartPoint);
    TestTrue(TEXT("The cooked Falcon faces toward the launch exit"),
        FVector::DotProduct(Falcon->GetActorForwardVector(), BayDirection) > 0);
    Falcon->SetActorRotation(FRotator(0, 180, 0));
    TestTrue(TEXT("The extra 180-degree yaw faces away from the launch exit"),
        FVector::DotProduct(Falcon->GetActorForwardVector(), BayDirection) < 0);
    TestTrue(TEXT("180-degree candidate is visible for heading comparison"),
        SaveView(TEXT("FullScaleYaw180.png"), ScaledCamera, ViewRotation));
    Falcon->SetActorRotation(FRotator::ZeroRotator);
    const FVector ExteriorOffset = FVector(9000, -7000, 3500) * FullSizeUnitsPerMeter;
    TestTrue(TEXT("Full-scale Orion exterior is visible with the Falcon at the bay"),
        SaveView(TEXT("FullScaleExterior.png"), Falcon->GetActorLocation() + ExteriorOffset,
            (-ExteriorOffset).Rotation()));

    if (!TestNull(TEXT("Camera handoff requires an idle legacy simulation"), Sim::GetSim())) return false;
    {

        StarSystem System("Falcon scale trial", FVector::ZeroVector);
        FScaleTrialCamera FlightCamera(CameraManager::GetInstance());
        FScaleTrialSimulation FlightSimulation(System);
        auto* TugCarrier = CastChecked<AOrionShipActor>(Orion);
        auto* Airframe = CastChecked<AFighterActor>(Falcon);
        Carrier.BindNativePresentation(Orion);
        Fighter.BindNativePresentation(Falcon);
        ON_SCOPE_EXIT { Carrier.BindNativePresentation(nullptr); Fighter.BindNativePresentation(nullptr); };
        if (!TestTrue(TEXT("Production flight deck installed"),TugCarrier->LaunchBayPresentation->LoadLayout(*TugCarrier->HullMesh))) return false;
        Capture->ClearShowOnlyComponents();
        Capture->ShowOnlyActorComponents(Falcon,true);
        Capture->ShowOnlyActorComponents(Orion,true);
        TugCarrier->LaunchBayPresentation->SetTransferDoorOpening(1.f);
        TugCarrier->LoadFighterStartPoints(TEXT("Orion.json"), *TugCarrier->LaunchBayPresentation);
        auto CheckTow = [&](const TCHAR* Stage, bool bExpected)
        {
            Falcon->SetActorLocation(TugCarrier->ConvertDeckFighterToUE(&Fighter));
            AddInfo(FString::Printf(TEXT("Stage %s pos %s carrier=%s flight=%d gear=%.2f"), Stage,
                *Falcon->GetActorLocation().ToString(),*GetNameSafe(Carrier.GetNativePresentation()),int(Fighter.GetFlightPhase()),Airframe->GetLandingGearDeployment()));
            TugCarrier->RefreshDeckTugs();
            if (!TestEqual(Stage, TugCarrier->ActiveTugs.Num(), int32(bExpected)) || !bExpected) return;
            auto* Tug = TugCarrier->ActiveTugs.CreateConstIterator().Value().Get();
            if (!TestNotNull(TEXT("Tug presentation"), Tug)) return;
            auto* Motion = CastChecked<UOrionTowComponent>(Tug);
            FVector TowEye, TowTarget;
            const bool Recovering = Fighter.GetDock() && Fighter.GetDock()->IsRecoveryTransferring(&Fighter);
            if (!Motion->IsCoupled()) TestFalse(TEXT("No camera cut during tug approach"),
                TugCarrier->GetTowCamera(2, Falcon, TowEye, TowTarget));
            Motion->Advance(1.f);
            if (Recovering)
                TestTrue(TEXT("Coupled recovery tug has a bay shot"),
                    TugCarrier->GetTowCamera(2, Falcon, TowEye, TowTarget) &&
                    FVector::Dist(TowEye, TowTarget) > 10. * TugCarrier->GetPresentationUnitsPerMeter());
            auto* Nose = Airframe->LandingGearActors[0].Get();
            TestTrue(TEXT("Tractor is coupled to the deployed nose assembly"), Tug->GetAttachParent() == Nose);
            TestTrue(TEXT("Tug is visible"), Tug->IsVisible() && !Tug->bHiddenInGame);
            TestTrue(TEXT("Tractor cannot push the player capsule"), Tug->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
            const FVector LocalAxle = Tug->GetComponentTransform().InverseTransformPosition(Nose->GetComponentLocation());
            AddInfo(FString::Printf(TEXT("%s fork %s world %s"), Stage, *LocalAxle.ToString(), *Tug->GetComponentLocation().ToString()));
            TestTrue(TEXT("Nose remains centered between fork arms"), FMath::Abs(LocalAxle.X-302.)<1. && FMath::Abs(LocalAxle.Y)<1. && FMath::Abs(LocalAxle.Z)<.1);
            int32 Drivers=0;
            TArray<UStaticMeshComponent*> Rolling;
            TArray<FQuat> Initial;
            const FVector Up=TugCarrier->LaunchBayPresentation->GetUpVector();
            const FVector Floor=TugCarrier->LaunchBayPresentation->GetComponentTransform().TransformPosition(FVector(0,0,-2034.1747));
            TestTrue(TEXT("Nose on deck"), FMath::Abs(FVector::DotProduct(Nose->GetComponentLocation()-Floor,Up))<.5);
            for (auto* Parent : {static_cast<AActor*>(TugCarrier), Airframe->LandingGearActors[0]->GetChildActor(),
                    Airframe->LandingGearActors[1]->GetChildActor(), Airframe->LandingGearActors[2]->GetChildActor()})
                for (auto* Part : TInlineComponentArray<UStaticMeshComponent*>(Parent))
                    if (Part->IsAttachedTo(Tug) || (Parent!=Orion && GetNameSafe(Part->GetStaticMesh()).Contains(TEXT("GearWheel"))))
                    {
                        if (GetNameSafe(Part->GetStaticMesh())==TEXT("TugHandler"))
                        {
                            ++Drivers;
                            const int32 UniformSlot=Part->GetMaterialIndex(TEXT("DeckHandler"));
                            const FString HandlerColour=OrionDeckRoles::For(OrionDeckRoles::EJob::Handler).Colour;
                            TestTrue(TEXT("Tug operator wears the deck handler duty colour"),
                                UniformSlot!=INDEX_NONE && GetNameSafe(Part->GetMaterial(UniformSlot))==TEXT("M_OrionFlightArmor")+HandlerColour);
                            const int32 GlassSlot=Part->GetMaterialIndex(TEXT("Faceplate"));
                            TestTrue(TEXT("Tug operator has a clear faceplate"),
                                GlassSlot!=INDEX_NONE && GetNameSafe(Part->GetMaterial(GlassSlot))==TEXT("M_ClearVisor"));
                            TestTrue(TEXT("Driver rides in the cab without collision or tick"),
                                Part->GetAttachParent()==Tug && Part->GetRelativeTransform().Equals(FTransform::Identity)
                                && Part->GetCollisionEnabled()==ECollisionEnabled::NoCollision
                                && Part->IsVisible() && !Part->IsComponentTickEnabled());
                            Capture->ShowOnlyComponent(Part);
                            continue;
                        }
                        Rolling.Add(Part);
                        Initial.Add(Part->GetRelativeRotation().Quaternion());
                        Capture->ShowOnlyComponent(Part);
                    }
            TestEqual(TEXT("One driver per active tug"), Drivers, 1);
            TestEqual(TEXT("Four tractor wheels and three gear wheels"),Rolling.Num(),7);
            const FVector Origin=Falcon->GetActorLocation();
            const FVector CarrierOrigin=Orion->GetActorLocation();
            const FVector Travel=Tug->GetForwardVector()*50.;
            Orion->SetActorLocation(CarrierOrigin+Travel);
            Falcon->SetActorLocation(Origin+Travel);
            Motion->Advance(.05f);
            for (int32 i=0;i<Rolling.Num();++i)
                TestTrue(TEXT("No rotation from carrier translation"),Initial[i].Equals(Rolling[i]->GetRelativeRotation().Quaternion(),.001));
            Orion->SetActorLocation(CarrierOrigin);
            Motion->Advance(.05f);
            for (int32 i=0;i<Rolling.Num();++i)
            {
                auto* Wheel=Rolling[i];
                const double Radius=Wheel->GetStaticMesh()->GetBoundingBox().GetExtent().Z*Wheel->GetComponentScale().Z;
                const double Angle=Initial[i].AngularDistance(Wheel->GetRelativeRotation().Quaternion());
                TestTrue(*FString::Printf(TEXT("%s rolls 50 cm (%.2f)"),*GetNameSafe(Wheel->GetStaticMesh()),Radius*Angle),
                    FMath::Abs(Radius*Angle-50.)<.2);
            }
            Falcon->SetActorLocation(Origin);
            Motion->Advance(.05f);
            for (int32 i=0;i<Rolling.Num();++i)
                TestTrue(TEXT("Reversing unwinds each wheel"),Initial[i].Equals(Rolling[i]->GetRelativeRotation().Quaternion(),.001));
            Capture->ShowOnlyComponent(Tug);
            const FVector Focus = Nose->GetComponentLocation();
            const FVector Eye = Focus + FVector(460., -1250., 245.);
            TestTrue(TEXT("Transfer view rendered"), SaveView(Stage,Eye,(Focus-Eye).Rotation()));
            if (Recovering)
            {
                const FTransform Cab=Tug->GetComponentTransform();
                const FVector Seat=Cab.TransformPosition(FVector(-231.,-74.,142.));
                const FVector Side=Cab.TransformPosition(FVector(-279.,-253.,190.));
                TestTrue(TEXT("Driver cab view rendered"), SaveView(TEXT("DriverCab.png"),Side,(Seat-Side).Rotation()));
                const FVector EyePoint=Cab.TransformPosition(FVector(-243.,-75.,188.));
                const FVector Front=Cab.TransformPosition(FVector(-302.,-101.,189.));
                TestTrue(TEXT("Driver visor view rendered"), SaveView(TEXT("DriverVisor.png"),Front,(EyePoint-Front).Rotation()));
            }
            Capture->RemoveShowOnlyComponent(Tug);
            for (auto* Wheel:Rolling) Capture->RemoveShowOnlyComponent(Wheel);
        };
        {
            SimRegion LaunchRegion(&FlightSimulation, "Orion launch trial", SimRegion::REAL_SPACE);
            Carrier.SetRegion(&LaunchRegion);
            ON_SCOPE_EXIT { Carrier.SetRegion(nullptr); };
            Ship Wingman("Falcon wingman", "", Design, 1, 0, nullptr, false);
            FlightDeck* LaunchDeck = Carrier.GetFlightDeck(0);
            if (!TestNotNull(TEXT("Orion authored launch deck"), LaunchDeck))
                return false;
            auto* OrionActor = Cast<AOrionShipActor>(Orion);
            if (!TestNotNull(TEXT("Orion lift controller"), OrionActor))
                return false;
            TestFalse(TEXT("Live Orion starts on the normal launch deck"), OrionActor->bUseExperimentalLaunchLift);
            TGuardValue<bool> EnableLiftForFixture(OrionActor->bUseExperimentalLaunchLift, true);
            int32 FalconSlot = -1, WingmanSlot = -1;
            if (!TestTrue(TEXT("Falcon and wingman fit Orion's deck queue"),
                LaunchDeck->Spot(&Fighter, FalconSlot) && LaunchDeck->Spot(&Wingman, WingmanSlot)))
                return false;
            ON_SCOPE_EXIT { LaunchDeck->Clear(FalconSlot); LaunchDeck->Clear(WingmanSlot); };
            {
                TGuardValue<bool> ProductionPath(OrionActor->bUseExperimentalLaunchLift, false);
                TGuardValue<bool> Transferring(OrionActor->bFighterTransferInProgress, true);
                TGuardValue<float> Progress(OrionActor->FighterTransferProgress, 0.f);
                Airframe->SynchronizeLandingGearMarkers();
                CheckTow(TEXT("Awaiting boarding"),false);
                TGuardValue<float> Elapsed(OrionActor->FighterTransferElapsed, 2.f);
                OrionActor->FighterTransferProgress = .2f;
                CheckTow(TEXT("TowLaunchEarly.png"),true);
                const FVector Early = Falcon->GetActorLocation();
                OrionActor->FighterTransferProgress = .8f;
                CheckTow(TEXT("TowLaunchLate.png"),true);
                TestTrue(TEXT("Boarded fighter moved toward the rail"), FVector::Dist(Early,Falcon->GetActorLocation())>100.);
                OrionActor->FighterTransferProgress = 1.f;
                CheckTow(TEXT("Tug leaves before launch"),false);
                for (auto* Tow : TInlineComponentArray<UOrionTowComponent*>(TugCarrier)) Tow->Advance(1.f);
            }
            const FVector FalconDeckSpot = Fighter.GetLocation();
            const FVector WingmanDeckSpot = Wingman.GetLocation();
            if (!TestTrue(TEXT("Launch requests enter the normal deck queue"),
                LaunchDeck->Launch(FalconSlot) && LaunchDeck->Launch(WingmanSlot)))
                return false;
            LaunchDeck->ExecFrame(1.0);
            const FVector LiftStart = Fighter.GetLocation();
            TestTrue(TEXT("Falcon rises first while the wingman waits"),
                !LiftStart.Equals(FalconDeckSpot) && Wingman.GetLocation().Equals(WingmanDeckSpot));
            LaunchDeck->ExecFrame(2.0);
            TestTrue(TEXT("Falcon rises with the lift"),
                FVector::DotProduct(Fighter.GetLocation() - LiftStart, Carrier.GetCam().vup()) > 0);
            FVector LiftFloor, Threshold;
            if (!TestNotNull(TEXT("Falcon has landing gear"), Fighter.GetGear()) ||
                !TestTrue(TEXT("Orion provides the raised lift plane"),
                    OrionActor->UpdateLaunchTransfer(false, 3.0, LiftFloor, Threshold)))
                return false;
            const double FighterOriginHeight = FVector::DotProduct(
                Fighter.GetLocation() - Carrier.GetLocation(), Carrier.GetCam().vup());
            TestTrue(TEXT("Falcon gear contact sits on the raised platform"),
                FMath::IsNearlyEqual(FighterOriginHeight + Fighter.GetGear()->GetClearance(), LiftFloor.Z, 0.1));
            LaunchDeck->ExecFrame(7.0);
            TestTrue(TEXT("Falcon hands off at the authored deck spot"),
                Fighter.GetFlightPhase() == EOPSMode::LOCKED && Fighter.GetLocation().Equals(FalconDeckSpot, 0.1));
        }
        {
            SimRegion RecoveryRegion(&FlightSimulation, "Orion recovery trial", SimRegion::REAL_SPACE);
            Carrier.SetRegion(&RecoveryRegion);
            ON_SCOPE_EXIT { Carrier.SetRegion(nullptr); };
            FlightDeck* Recovery = Carrier.GetFlightDeck(2);
            if (!TestNotNull(TEXT("Orion recovery deck"), Recovery)) return false;
            InboundSlot Arrival(&Fighter,Recovery,0,0);
            Fighter.SetFlightPhase(EOPSMode::ACTIVE);
            Fighter.SetInbound(&Arrival);
            ON_SCOPE_EXIT { Fighter.SetInbound(nullptr); Fighter.SetCarrier(nullptr,nullptr); };
            Arrival.Clear();
            Fighter.GetGear()->SetState(LandingGear::GEAR_DOWN);
            Fighter.GetGear()->ExecFrame(0);
            Airframe->SynchronizeLandingGearMarkers();
            const auto Stop = TugCarrier->GetRecoveryDoorStop(2);
            const auto Direction = (TugCarrier->GetRecoveryElevatorStop(2)-Stop).GetSafeNormal();
            const FVector Entry = Stop - Direction*48.;
            const auto& Frame = Carrier.GetCam();
            Fighter.MoveTo(Carrier.GetLocation()+Frame.vpn()*Entry.X+Frame.vrt()*Entry.Y+Frame.vup()*Entry.Z);
            Fighter.SetVelocity(Carrier.GetVelocity());
            CheckTow(TEXT("No tug before capture"), false);
            if (!TestTrue(TEXT("Recovery accepts cleared Falcon"),Recovery->Dock(&Fighter))) return false;
            ON_SCOPE_EXIT { Recovery->Clear(0); TugCarrier->RefreshDeckTugs(); };
            AddInfo(FString::Printf(TEXT("Recovery index=%d bay=%d stop=%d transfer=%d hull=%s dead=%d state=%d"),Recovery->GetIndex(),TugCarrier->HasRecoveryBay(2),Recovery->HasRecoveryDoorStop(),Recovery->IsRecoveryTransferring(&Fighter),*GetNameSafe(Orion->HullMesh->GetStaticMesh()),int(Fighter.IsDead()||Fighter.IsDying()),Recovery->State(0)));
            Recovery->ExecFrame(.2);
            const FVector Held=Fighter.GetLocation();
            for (int32 Step=0; Step<10; ++Step) Recovery->ExecFrame(.2);
            TestTrue(TEXT("Arresting hold is stationary"),Held.Equals(Fighter.GetLocation(),.01));
            for (int32 Step=0; Step<30; ++Step) Recovery->ExecFrame(.2);
            CheckTow(TEXT("TowRecoveryEarly.png"),true);
            const FVector Early = Falcon->GetActorLocation();
            for (int32 Step=0; Step<15; ++Step) Recovery->ExecFrame(.2);
            CheckTow(TEXT("TowRecoveryLate.png"),true);
            TestTrue(TEXT("Recovery moved fighter toward elevator"), FVector::Dist(Early,Falcon->GetActorLocation())>10.);
            Recovery->Clear(0);
            CheckTow(TEXT("Tug released on deck clearance"),false);
        }
        FlightDeck Deck;
        Deck.SetLaunchDeck();
        Deck.SetCarrier(&Carrier);
        FVector SimSlot = OrionRow->FlightDeck[0].Slots[0].Location;
        Fighter.MoveTo(SimSlot);
        Fighter.SetCarrier(&Carrier, &Deck);
        ON_SCOPE_EXIT { FlightCamera.SetShip(nullptr); Fighter.SetCarrier(nullptr, nullptr); };
        Fighter.SetFlightPhase(EOPSMode::ALERT);
        FlightCamera.SetShip(&Fighter);
        TestTrue(TEXT("Native launch camera holds while staged"), FlightCamera.IsCarrierLaunchCameraHeld());
        const FVector BayCameraPosition = FlightCamera.GetCamera()->Pos();
        Fighter.SetFlightPhase(EOPSMode::LAUNCH);
        Fighter.MoveTo(SimSlot + Fighter.GetCam().vpn() * 100);
        FlightCamera.ExecFrame(1.0 / 60.0);
        TestTrue(TEXT("Native launch camera stays anchored while the Falcon moves down the tube"),
            FlightCamera.IsCarrierLaunchCameraHeld() && FlightCamera.GetCamera()->Pos().Equals(BayCameraPosition));

        Fighter.MoveTo(SimSlot + Fighter.GetCam().vpn() * 8000);
        Fighter.SetFlightPhase(EOPSMode::ACTIVE);
        FlightCamera.ExecFrame(1.0 / 60.0);
        TestFalse(TEXT("Native camera hands off once flight is active"), FlightCamera.IsCarrierLaunchCameraHeld());
        const Camera& ChaseView = *FlightCamera.GetCamera();
        const FVector ChasePosition = ProjectRegionPoint(FVector::ZeroVector, ChaseView.Pos(), FullSizeUnitsPerMeter);
        Falcon->SetActorLocation(ProjectRegionPoint(FVector::ZeroVector, Fighter.GetLocation(), FullSizeUnitsPerMeter));
        const FVector Separation = Falcon->GetActorLocation() - ChasePosition;
        TestTrue(TEXT("Full-scale chase camera trails the Falcon after handoff"),
            FVector::DotProduct(Separation, ToUnrealAxes(Fighter.GetCam().vpn())) > 0);
        TestTrue(TEXT("Full-scale chase view renders after the native camera handoff"),
            SaveView(TEXT("FullScaleChase.png"), ChasePosition, ToUnrealAxes(ChaseView.vpn()).Rotation()));
        Fighter.MoveTo(SimSlot);
        Falcon->SetActorLocation(Slot * FullSizeUnitsPerMeter);
    }

    FNativeShipGeometry Geometry;
    TestTrue(TEXT("Falcon has nav-light bulbs"), !Falcon->NavLightBulbMeshes.IsEmpty());
    for (const auto& Bulb : Falcon->NavLightBulbMeshes)
    {
        FVector Surface, Normal;
        if (!Bulb || !Bulb->GetStaticMesh() ||
            !TestTrue(TEXT("Falcon bulb can be measured against the scaled hull"),
                Geometry.FindHullSurface(*Falcon, Bulb->GetComponentLocation(), Surface, Normal))) continue;
        const FVector Offset = Bulb->GetComponentLocation() - Surface;
        const double RadiusLocal = Bulb->GetStaticMesh()->GetBounds().BoxExtent.GetMin();
        TestTrue(TEXT("Falcon bulb touches the hull"), Bulb->GetComponentTransform().InverseTransformVector(Offset).Size()
            <= RadiusLocal * 1.001);
        TestTrue(TEXT("Falcon bulb is above the hull"), FVector::DotProduct(Offset, Normal) > 0);
    }

    auto* Quantum = World->SpawnActor<AQuantumEffectsActor>();
    if (!TestNotNull(TEXT("Quantum flash actor"), Quantum)) return false;
    // Show the jump ahead of the fighter so the cockpit/hull cannot occlude the flash.
    Quantum->SetActorLocation(Falcon->GetActorLocation() + FVector(120, 0, 35) * FullSizeUnitsPerMeter);
    Quantum->SetActorScale3D(FVector(FullSizeUnitsPerMeter));
    Quantum->PlayExplosion();
    Quantum->NiagaraEffect->AdvanceSimulation(8, 1.f / 60.f);
    TestTrue(TEXT("Quantum Niagara system receives the restored full-size scale"),
        Quantum->NiagaraSystem && FMath::IsNearlyEqual(Quantum->NiagaraEffect->GetComponentScale().X, 2.0, 0.0001));
    TArray<FColor> QuantumPixels;
    const FVector QuantumEye = Quantum->GetActorLocation() + FVector(-100, 0, 15) * FullSizeUnitsPerMeter;
    const FRotator QuantumView = (Quantum->GetActorLocation() - QuantumEye).Rotation();
    Capture->ClearShowOnlyComponents();
    TArray<FColor> EmptyQuantumPixels;
    SaveView(TEXT("QuantumBaseline.png"), QuantumEye, QuantumView, &EmptyQuantumPixels);
    TestFalse(TEXT("Capture a baseline for the quantum flash"), EmptyQuantumPixels.IsEmpty());
    Capture->ShowOnlyActorComponents(Quantum);
    TestTrue(TEXT("Quantum flash scene is visible"),
        SaveView(TEXT("Quantum.png"), QuantumEye, QuantumView, &QuantumPixels));
    int32 ChangedPixels = 0;
    for (int32 Index = 0; Index < FMath::Min(EmptyQuantumPixels.Num(), QuantumPixels.Num()); ++Index)
    {
        const FColor Before = EmptyQuantumPixels[Index];
        const FColor After = QuantumPixels[Index];
        if (FMath::Abs(int32(Before.B) - int32(After.B)) > 30) ++ChangedPixels;
    }
    TestTrue(TEXT("Quantum flash changes the rendered frame"), ChangedPixels > 200);

    const FShipDesign* GateRow = Table->FindRow<FShipDesign>(TEXT("Farcaster"), TEXT("Scale trial"));
    if (!TestNotNull(TEXT("Farcaster design"), GateRow)) return false;
    UClass* GateClass = ShipVisualCatalog::Resolve(TEXT("Farcaster"), GateRow->Model);
    if (!TestNotNull(TEXT("Farcaster model"), GateClass)) return false;
    auto* Gate = World->SpawnActor<AShipActor>(GateClass);
    if (!TestNotNull(TEXT("Farcaster actor"), Gate) || !TestNotNull(TEXT("Farcaster hull"), Gate->HullMesh)) return false;
    Gate->SetActorLocation(FVector(6000000, 0, 0));
    Gate->SetActorScale3D(Gate->GetActorScale3D() * FullSizeUnitsPerMeter);
    AFarcasterEffectActor::InstallOn(*Gate, false);
    TArray<AActor*> Children;
    Gate->GetAllChildActors(Children);
    AFarcasterEffectActor* Effect = nullptr;
    for (AActor* Child : Children)
        if ((Effect = Cast<AFarcasterEffectActor>(Child))) break;
    if (!TestNotNull(TEXT("Installed Farcaster effect"), Effect)) return false;
    Effect->SetOpening(1.f);
    TArray<AActor*> Attached;
    Effect->GetAttachedActors(Attached);
    ATravelVortexActor* Portal = nullptr;
    for (AActor* Child : Attached)
        if ((Portal = Cast<ATravelVortexActor>(Child))) break;
    if (!TestNotNull(TEXT("Scaled gate opens its procedural portal"), Portal)) return false;
    TestTrue(TEXT("Gate portal is independent of the parent scale"),
        Portal->GetActorScale3D().Equals(FVector::OneVector));
    Capture->ClearShowOnlyComponents();
    Capture->ShowOnlyActorComponents(Gate);
    Capture->ShowOnlyActorComponents(Effect);
    Capture->ShowOnlyActorComponents(Portal);
    const FVector GateOffset = FVector(-1.0, -0.35, 0.15) * FMath::Max(
        Gate->HullMesh->Bounds.BoxExtent.Y * 2.5, 1000.0);
    const FVector GateCamera = Effect->GetActorLocation() + GateOffset;
    const FRotator GateView = (-GateOffset).Rotation();
    TestTrue(TEXT("Farcaster departure scene is visible"), SaveView(TEXT("FarcasterDeparture.png"), GateCamera, GateView));
    Effect->FlashArrival();
    TestTrue(TEXT("Farcaster changes to arrival presentation"), Effect->IsArrivalEffect());
    TestTrue(TEXT("Farcaster arrival scene is visible"), SaveView(TEXT("FarcasterArrival.png"), GateCamera, GateView));
    Effect->ClosePortal();
    TestTrue(TEXT("Farcaster closes cleanly"), Portal->IsHidden());
    return true;
}
#endif
