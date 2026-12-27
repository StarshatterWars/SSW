#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ShipMFDPreview.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LineBatchComponent.h"
#include "Components/SkyLightComponent.h"
#include "PreviewScene.h"
#include "WaypointActor.h"
#include "ProceduralMeshComponent.h"
#include "GameStructs_System.h"
#include "Engine/StaticMesh.h"
#include "Engine/DataTable.h"
#include "Sim.h"
#include "Engine/World.h"
#include "Engine/SceneCapture2D.h"
#include "Components/SceneCaptureComponent2D.h"
#include "FighterHUDDetails.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "AssetCompilingManager.h"
#include "ShaderCompiler.h"
#include "ContentStreaming.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPreviewWorldTearDownTest, "Starshatter.MFD.PreviewWorldTearDown",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPreviewWorldTearDownTest::RunTest(const FString& Parameters)
{
    const auto Settings = FPreviewScene::ConstructionValues().SetEditor(false).SetCreatePhysicsScene(false);
    FPreviewScene Scene(Settings);
    FPreviewScene Other(Settings);
    UActorComponent* Directional = Scene.DirectionalLight;
    UActorComponent* Sky = Scene.SkyLight;
    UActorComponent* Lines = Scene.GetLineBatcher();
    if (!TestTrue(TEXT("The preview starts with three registered components"),
        Directional && Directional->IsRegistered() && Sky && Sky->IsRegistered() && Lines && Lines->IsRegistered()))
        return false;

    Other.GetWorld()->BeginTearingDown();
    TestTrue(TEXT("Tearing down another world leaves this preview registered"),
        Directional->IsRegistered() && Sky->IsRegistered() && Lines->IsRegistered());
    Scene.GetWorld()->BeginTearingDown();
    TestFalse(TEXT("Directional light is unregistered before world cleanup"), Directional->IsRegistered());
    TestFalse(TEXT("Sky light is unregistered before world cleanup"), Sky->IsRegistered());
    TestFalse(TEXT("Line batcher is unregistered before world cleanup"), Lines->IsRegistered());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShipMFDisolationTest,"Starshatter.MFD.PreviewIsolationAndTargetReplacement",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FShipMFDisolationTest::RunTest(const FString& Parameters)
{
    Sim* Before=Sim::GetSim();
    FShipMFDPreview Player(true),Target(true);
    auto* Table=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_ShipDesign.DT_ShipDesign"));
    if(!TestNotNull(TEXT("Ship design table"),Table))return false;
    for(const TCHAR* Name:{TEXT("Falcon"),TEXT("Thunderbolt"),TEXT("Eagle"),TEXT("Orion")})
    {
        const auto* Design=Table->FindRow<FShipDesign>(FName(Name),TEXT("MFD tests"));
        if(!TestNotNull(Name,Design))continue;
        TestTrue(TEXT("Actual player model creates an isolated 3D preview"),Player.SetDesign(Design));
        TestTrue(TEXT("Target replacement resolves the actual model"),Target.SetDesign(Design));
        TestTrue(TEXT("Target capture is ready"),Target.IsReady());
        TestTrue(TEXT("Repeated samples reuse the existing preview"),Target.SetDesign(Design));
        TestTrue(TEXT("Preview does not create or replace gameplay Sim"),Sim::GetSim()==Before);
    }
    TestFalse(TEXT("Lost target clears its preview"),Target.SetDesign(nullptr));
    TestFalse(TEXT("Lost target retains no stale model"),Target.IsReady());
    TestTrue(TEXT("Clearing target preserves player preview"),Player.IsReady());
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerMFDRenderTest,"Starshatter.MFD.PlayerTransparentPanel",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FPlayerMFDRenderTest::RunTest(const FString& Parameters)
{
    auto* Table=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_ShipDesign.DT_ShipDesign"));
    const auto* Design=Table?Table->FindRow<FShipDesign>(TEXT("Falcon"),TEXT("Player MFD render")):nullptr;
    if(!TestNotNull(TEXT("Falcon design"),Design))return false;
    FShipMFDPreview Player(true),Target(true);
    if(!TestTrue(TEXT("Player preview created"),Player.SetDesign(Design)))return false;
    FVector2D Projected;
    const FVector RawCenter=Player.ModelToPreview.InverseTransformPosition(FVector::ZeroVector);
    const FVector Mount(RawCenter.Y*Player.DesignScale,RawCenter.Z*Player.DesignScale,RawCenter.X*Player.DesignScale);
    TestTrue(TEXT("Component locations project into the model image"),Player.ProjectSystemLocation(Mount,Projected));
    TestTrue(TEXT("Component origin aligns with the centered model"),Projected.Equals(FVector2D(.5,.5),.001));
    TestFalse(TEXT("Out-of-frame component locations are rejected"),Player.ProjectSystemLocation(FVector(1e12,1e12,1e12),Projected));
    FShipMFDPreview Nav(true);
    const FRotator InitialWaypointRotation(0, 25, 0);
    TestTrue(TEXT("Target MFD waypoint preview exists"),Nav.SetWaypoint(InitialWaypointRotation));
    auto* Waypoint=Cast<AWaypointActor>(Nav.Visual.Get());
    if(TestNotNull(TEXT("MFD uses the native waypoint actor"),Waypoint))
    {
        const auto* PreviewCamera = Nav.Capture->GetCaptureComponent2D();
        TestFalse(TEXT("Waypoint preview skips scene lighting and Nanite"),
            PreviewCamera->ShowFlags.DynamicShadows || PreviewCamera->ShowFlags.LumenGlobalIllumination ||
            PreviewCamera->ShowFlags.LumenReflections || PreviewCamera->ShowFlags.NaniteMeshes);
        TestTrue(TEXT("MFD starts at the mission waypoint angle"),
            Waypoint->WaypointMarker->GetRelativeRotation().Equals(InitialWaypointRotation));
        const FRotator AdvancedWaypointRotation(0, 35, 0);
        Nav.NextStaticCaptureAt = 0;
        Nav.SetWaypoint(AdvancedWaypointRotation);
        TestTrue(TEXT("MFD follows the mission waypoint rotation"),
            Waypoint->WaypointMarker->GetRelativeRotation().Equals(AdvancedWaypointRotation));
        TestTrue(TEXT("MFD waypoint capture uses an oblique view"),
            FMath::Abs(Nav.Capture->GetActorForwardVector().Z) < .75);
        TestTrue(TEXT("MFD waypoint remains upright while rotating"),Waypoint->WaypointMarker->GetUpVector().Equals(FVector::UpVector,.001));
        float Intensity=0;auto* Glow=Cast<UMaterialInstanceDynamic>(Waypoint->WaypointMarker->GetMaterial(0));
        TestTrue(TEXT("MFD waypoint has pulsing material brightness"),Glow && Glow->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Intensity")),Intensity));
        TestTrue(TEXT("MFD pulse uses the same gentle brightness range"),Intensity>=1.875f-.001f && Intensity<=2.5f+.001f);
    }
    TestTrue(TEXT("Player uses full-width capture"),Player.GetBrush().ImageSize.Equals(FVector2D(512,256)));
    auto* Material=Cast<UMaterialInstanceDynamic>(Player.GetBrush().GetResourceObject());
    TestTrue(TEXT("Player UI blends transparent background"),Material && Material->GetBlendMode()==BLEND_Translucent);
    TestTrue(TEXT("Target remains available"),Target.SetDesign(Design));
    TestTrue(TEXT("Target uses full panel dimensions"),Target.GetBrush().ImageSize.Equals(FVector2D(512,256)));
    auto* TargetMaterial=Cast<UMaterialInstanceDynamic>(Target.GetBrush().GetResourceObject());
    TestTrue(TEXT("Target uses transparent UI material"),TargetMaterial && TargetMaterial->GetBlendMode()==BLEND_Translucent);
    TestTrue(TEXT("Same IFF is friendly even when mission team is zero"),SFighterHUDDetails::IdentificationColor(1,1).Equals(FLinearColor(0.25f,0.65f,1.f)));
    TestTrue(TEXT("Opposing IFF is red"),SFighterHUDDetails::IdentificationColor(2,1).Equals(FLinearColor::Red));
    TestTrue(TEXT("Neutral contact is yellow"),SFighterHUDDetails::IdentificationColor(0,1).Equals(FLinearColor(1.f,0.85f,0.f)));
    if(GUsingNullRHI){AddWarning(TEXT("No GPU: rendered pixel verification skipped"));return true;}
    FAssetCompilingManager::Get().FinishAllCompilation();
    if(GShaderCompilingManager)GShaderCompilingManager->FinishAllCompilation();
    IStreamingManager::Get().StreamAllResources(0);
    Player.NextStaticCaptureAt=0;Player.SetDesign(Design);
    FlushRenderingCommands();
    TArray<FLinearColor> Pixels;
    Player.Target->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels);
    int32 Hull=0,Empty=0,MinX=512,MinY=256,MaxX=-1,MaxY=-1;
    TArray<FColor> Output;Output.Reserve(Pixels.Num());
    for(int32 I=0;I<Pixels.Num();++I)
    {
        const auto& Pixel=Pixels[I];const int32 X=I%512,Y=I/512;
        if(Pixel.A<0.5f){++Hull;MinX=FMath::Min(MinX,X);MaxX=FMath::Max(MaxX,X);MinY=FMath::Min(MinY,Y);MaxY=FMath::Max(MaxY,Y);}
        else ++Empty;
        FLinearColor Display=Pixel;Display.A=1.f-Pixel.A;Output.Add(Display.ToFColor(true));
    }
    TestTrue(TEXT("Capture contains visible ship geometry"),Hull>1000);
    TestTrue(TEXT("Capture retains transparent background"),Empty>1000);
    const float Fill=FMath::Max(float(MaxX-MinX+1)/512.f,float(MaxY-MinY+1)/256.f);
    TestTrue(TEXT("Hull fills the panel without clipping"),Fill>0.8f && MinX>0 && MinY>0 && MaxX<511 && MaxY<255);
    AddInfo(FString::Printf(TEXT("Player MFD: hull=%d background=%d bounds=(%d,%d)-(%d,%d) fill=%.3f"),Hull,Empty,MinX,MinY,MaxX,MaxY,Fill));
    TArray64<uint8> PNG;FImageUtils::PNGCompressImageArray(512,256,Output,PNG);
    TestTrue(TEXT("Preview image exported"),FFileHelper::SaveArrayToFile(PNG,*(FPaths::ProjectSavedDir()/TEXT("Automation/PlayerMFDFalcon.png"))));
    const auto* Orion=Table->FindRow<FShipDesign>(TEXT("Orion"),TEXT("Target MFD render"));
    if(TestNotNull(TEXT("Target Orion carrier design"),Orion) && TestTrue(TEXT("Target carrier preview ready"),Target.SetDesign(Orion)))
    {
        const FQuat ActualHeading=FRotator(5.f,110.f,12.f).Quaternion();
        Target.SetView(ActualHeading,FVector(0,-3,1),FVector::UpVector);
        TestTrue(TEXT("Target preview uses live ship orientation"),Target.Visual->GetActorQuat().Equals(ActualHeading,0.001));
        // Live captures are bounded to 30 Hz; move the fixture to its next eligible frame.
        Target.NextLiveCaptureAt=0;
        Target.SetView(FRotator(5.f,160.f,12.f).Quaternion(),FVector(0,-3,1),FVector::UpVector);
        TestFalse(TEXT("Heading change updates the preview"),Target.Visual->GetActorQuat().Equals(ActualHeading,0.001));
        TestTrue(TEXT("Player view remains unchanged"),Player.Visual->GetActorQuat().Equals(FQuat::Identity,0.001));
        FlushRenderingCommands();
        TArray<FLinearColor> TargetPixels;
        Target.Target->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(TargetPixels);
        int32 TargetHull=0,TargetEmpty=0;TArray<FColor> TargetOutput;
        for(const auto& Pixel:TargetPixels)
        {
            if(Pixel.A<0.5f)++TargetHull;else ++TargetEmpty;
            FLinearColor Display=Pixel;Display.A=1.f-Pixel.A;TargetOutput.Add(Display.ToFColor(true));
        }
        TestTrue(TEXT("Target MFD renders carrier geometry"),TargetHull>1000);
        TestTrue(TEXT("Target MFD retains transparent background"),TargetEmpty>1000);
        AddInfo(FString::Printf(TEXT("Target Orion MFD: hull=%d background=%d"),TargetHull,TargetEmpty));
        TArray64<uint8> TargetPNG;FImageUtils::PNGCompressImageArray(512,256,TargetOutput,TargetPNG);
        TestTrue(TEXT("Target preview exported"),FFileHelper::SaveArrayToFile(TargetPNG,*(FPaths::ProjectSavedDir()/TEXT("Automation/TargetMFDOrion.png"))));
    }
    return true;
}
#endif
