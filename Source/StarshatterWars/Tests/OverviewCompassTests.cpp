#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "ShipOverviewCompass.h"

#include "AssetCompilingManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PreviewScene.h"
#include "RHI.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOverviewCompassTest, "Starshatter.Overview.CompassCapture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOverviewCompassTest::RunTest(const FString& Parameters)
{
    FPreviewScene Scene(FPreviewScene::ConstructionValues().SetEditor(false).SetCreatePhysicsScene(false));
    UWorld* World = Scene.GetWorld();
    auto* Ship = World->SpawnActor<AActor>();
    auto* Center = NewObject<USceneComponent>(Ship);
    Ship->SetRootComponent(Center);
    Ship->AddInstanceComponent(Center);
    Center->RegisterComponent();
    Ship->SetActorLocation(FVector(25, 48, 16));
    Ship->SetActorScale3D(FVector(2.5));

    FShipOverviewCompass Compass;
    TestNull(TEXT("Overview compass does not spawn while inactive"), Compass.GetActor());
    Compass.Show(*Ship, 0., 0.);
    AActor* Mounted = Compass.GetActor();
    if (!TestNotNull(TEXT("Compass actor mounted"), Mounted))
        return false;
    TestTrue(TEXT("Compass uses the ship root as its parent"), Mounted->GetAttachParentActor() == Ship);
    TestEqual(TEXT("Compass pivot follows the ship center"), Mounted->GetActorLocation(), Ship->GetActorLocation());
    TestEqual(TEXT("Compass retains its own scale"), Mounted->GetActorScale3D(), FVector::OneVector);
    TestFalse(TEXT("Compass has no actor collision"), Mounted->GetActorEnableCollision());
    TInlineComponentArray<UStaticMeshComponent*> Meshes(Mounted);
    TestEqual(TEXT("Heading ring, pointer and pitch ring mounted"), Meshes.Num(), 3);
    for (auto* Mesh : Meshes)
    {
        TestTrue(TEXT("Compass mesh collision disabled"), Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
        UStaticMesh* Asset = Mesh->GetStaticMesh();
        if (TestNotNull(TEXT("Native imported compass mesh"), Asset))
            TestEqual(TEXT("Compass preserves its original span"), Asset->GetBounds().BoxExtent.GetMax() * 2., 128.);
    }
    Compass.Hide();
    TestTrue(TEXT("Compass hides when leaving Overview"), Mounted->IsHidden());
    Compass.Show(*Ship, PI / 6., PI / 20.);
    TestFalse(TEXT("Returning to Overview shows the mounted compass"), Mounted->IsHidden());
    TestTrue(TEXT("Entering Overview again reuses the mounted actor"), Compass.GetActor() == Mounted);

    if (!GUsingNullRHI)
    {
        const FVector Location = Ship->GetActorLocation() + FVector(-190, -160, 210);
        auto* Camera = World->SpawnActor<ASceneCapture2D>(Location, (Ship->GetActorLocation() - Location).Rotation());
        auto* Capture = Camera->GetCaptureComponent2D();
        auto* Target = NewObject<UTextureRenderTarget2D>(Camera);
        Target->ClearColor = FLinearColor::Black;
        Target->InitCustomFormat(256, 256, PF_B8G8R8A8, false);
        Target->UpdateResourceImmediate(true);
        Capture->TextureTarget = Target;
        Capture->ProjectionType = ECameraProjectionMode::Orthographic;
        Capture->OrthoWidth = 200.f;
        Capture->CaptureSource = SCS_FinalColorLDR;
        Capture->bCaptureEveryFrame = false;
        Capture->bCaptureOnMovement = false;
        Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
        Capture->ShowOnlyActorComponents(Mounted);
        FAssetCompilingManager::Get().FinishAllCompilation();
        for (UStaticMeshComponent* Mesh : Meshes)
        {
            for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
            {
                if (UMaterialInterface* Material = Mesh->GetMaterial(Slot))
                    Material->EnsureIsComplete();
            }
        }
        if (GShaderCompilingManager)
            GShaderCompilingManager->FinishAllCompilation();
        Capture->CaptureScene();
        FlushRenderingCommands();

        TArray<FColor> Pixels;
        if (TestTrue(TEXT("Read ship compass render"), Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels)) &&
            TestEqual(TEXT("Preview dimensions"), Pixels.Num(), 256 * 256))
        {
            int32 Artwork = 0;
            for (const FColor& Pixel : Pixels)
                Artwork += FMath::Max3(Pixel.R, Pixel.G, Pixel.B) > 100;
            TestTrue(FString::Printf(TEXT("Mounted compass renders bright strokes on transparent faces (%d pixels)"), Artwork),
                Artwork > 100 && Artwork < Pixels.Num() / 9);
            TArray64<uint8> Png;
            FImageUtils::PNGCompressImageArray(256, 256, MakeArrayView(Pixels), Png);
            FFileHelper::SaveArrayToFile(Png, *(FPaths::ProjectSavedDir() / TEXT("ShipOverviewCompass.png")));
        }
    }
    return true;
}
#endif
