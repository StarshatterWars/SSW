#include "OrionCharacterViewer.h"

#include "../StarshatterWarsCharacter.h"
#include "Components/MeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "MissionUIStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

namespace
{
class SOrionCharacterViewer final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SOrionCharacterViewer) {}
        SLATE_ARGUMENT(TWeakObjectPtr<UGameInstance>, Game)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Game = Args._Game;
        const auto Button = [this](const FText& Label, float Turn, float Zoom)
        {
            return SNew(SButton).Text(Label).OnClicked_Lambda([this, Turn, Zoom]()
            {
                Yaw += Turn;
                Distance = FMath::Clamp(Distance + Zoom, 145.f, 560.f);
                if (!Stage.IsValid())
                    CreateStage();
                Render();
                return FReply::Handled();
            });
        };
        ChildSlot
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().FillHeight(1).HAlign(HAlign_Center).VAlign(VAlign_Center)
            [
                SNew(SBox).WidthOverride(384.f).HeightOverride(512.f)
                [SAssignNew(Picture, SImage).Image(&Brush)]
            ]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 8)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(3)[Button(INVTEXT("Rotate left"), -30.f, 0.f)]
                + SHorizontalBox::Slot().AutoWidth().Padding(3)[Button(INVTEXT("Rotate right"), 30.f, 0.f)]
                + SHorizontalBox::Slot().AutoWidth().Padding(3)[Button(INVTEXT("Zoom in"), 0.f, -45.f)]
                + SHorizontalBox::Slot().AutoWidth().Padding(3)[Button(INVTEXT("Zoom out"), 0.f, 45.f)]
            ]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
            [
                SNew(STextBlock).Text(INVTEXT("Character preview is available while aboard Orion."))
                .Visibility_Lambda([this]() { return Stage.IsValid() ? EVisibility::Collapsed : EVisibility::Visible; })
            ]
        ];
    }

    ~SOrionCharacterViewer() override
    {
        if (auto* Actor = Stage.Get())
            Actor->Destroy();
    }

    void Tick(const FGeometry&, double Now, float) override
    {
        if (bInitialized || Now < NextAttempt)
            return;
        NextAttempt = Now + 0.5;
        bInitialized = CreateStage();
        if (bInitialized)
            Render();
    }

    FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent& Event) override
    {
        return Stage.IsValid() && Event.GetEffectingButton() == EKeys::LeftMouseButton
            ? FReply::Handled().CaptureMouse(AsShared()) : FReply::Unhandled();
    }

    FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event) override
    {
        return HasMouseCapture() && Event.GetEffectingButton() == EKeys::LeftMouseButton
            ? FReply::Handled().ReleaseMouseCapture() : FReply::Unhandled();
    }

    FReply OnMouseMove(const FGeometry&, const FPointerEvent& Event) override
    {
        if (!HasMouseCapture())
            return FReply::Unhandled();
        Yaw -= Event.GetCursorDelta().X * 0.45f;
        Render();
        return FReply::Handled();
    }

    FReply OnMouseWheel(const FGeometry&, const FPointerEvent& Event) override
    {
        if (!Stage.IsValid())
            return FReply::Unhandled();
        Distance = FMath::Clamp(Distance - Event.GetWheelDelta() * 35.f, 145.f, 560.f);
        Render();
        return FReply::Handled();
    }

private:
    bool CreateStage()
    {
        auto* Instance = Game.Get();
        auto* PC = Instance ? Instance->GetFirstLocalPlayerController() : nullptr;
        auto* Pilot = PC ? Cast<AStarshatterWarsCharacter>(PC->GetPawn()) : nullptr;
        auto* World = Pilot ? Pilot->GetWorld() : nullptr;
        if (!World || !Pilot->HasOrionPilotBody())
            return false;

        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags |= RF_Transient;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Camera = World->SpawnActor<ASceneCapture2D>(Spawn);
        if (!Camera)
            return false;

        const FVector StageOrigin(0, 0, 4000000.);
        TArray<AActor*> Sources;
        Pilot->GetAttachedActors(Sources, true, true);
        Sources.Add(Pilot);
        FBox Bounds(ForceInit);
        USceneCaptureComponent2D* Capture = Camera->GetCaptureComponent2D();
        Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
        Capture->bCaptureEveryFrame = false;
        Capture->bCaptureOnMovement = false;
        Capture->CaptureSource = SCS_FinalColorLDR;
        Capture->FOVAngle = 43.f;
        Capture->PostProcessSettings.bOverride_AutoExposureMethod = true;
        Capture->PostProcessSettings.AutoExposureMethod = AEM_Manual;
        Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
        Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
        Capture->PostProcessSettings.bOverride_AutoExposureBias = true;
        Capture->PostProcessSettings.AutoExposureBias = -1.f;

        const FTransform PilotFrame(Pilot->GetActorRotation(), Pilot->GetActorLocation());
        for (const AActor* Source : Sources)
        {
            for (auto* Mesh : TInlineComponentArray<UMeshComponent*>(Source))
            {
                if (!Mesh->IsRegistered() || !Mesh->IsVisible() || Mesh->bHiddenInGame)
                    continue;
                UMeshComponent* Copy = nullptr;
                if (auto* Skin = Cast<USkeletalMeshComponent>(Mesh); Skin && Skin->GetSkeletalMeshAsset())
                {
                    auto* Replica = NewObject<USkeletalMeshComponent>(Camera);
                    Replica->SetSkeletalMeshAsset(Skin->GetSkeletalMeshAsset());
                    auto* Leader = Skin->LeaderPoseComponent.Get();
                    Replica->SetLeaderPoseComponent(Leader ? Leader : Skin);
                    Copy = Replica;
                }
                else if (auto* Static = Cast<UStaticMeshComponent>(Mesh); Static && Static->GetStaticMesh())
                {
                    auto* Replica = NewObject<UStaticMeshComponent>(Camera);
                    Replica->SetStaticMesh(Static->GetStaticMesh());
                    Copy = Replica;
                }
                if (!Copy)
                    continue;
                FTransform PreviewTransform = Mesh->GetComponentTransform().GetRelativeTransform(PilotFrame);
                PreviewTransform.AddToTranslation(StageOrigin);
                Copy->SetWorldTransform(PreviewTransform);
                Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Copy->SetVisibleInSceneCaptureOnly(true);
                Copy->SetCanEverAffectNavigation(false);
                for (int32 Index = 0; Index < Mesh->GetNumMaterials(); ++Index)
                    Copy->SetMaterial(Index, Mesh->GetMaterial(Index));
                Copy->RegisterComponent();
                Capture->ShowOnlyComponent(Copy);
                Bounds += Copy->Bounds.GetBox();
            }
        }
        if (!Bounds.IsValid)
        {
            Camera->Destroy();
            return false;
        }

        Center = Bounds.GetCenter();
        const FVector LightOffsets[] = { FVector(225, 120, 195), FVector(140, -210, 75), FVector(-170, 60, 110) };
        const float LightIntensities[] = { 900.f, 350.f, 550.f };
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(LightOffsets); ++Index)
        {
            auto* Light = NewObject<UPointLightComponent>(Camera);
            Light->SetMobility(EComponentMobility::Movable);
            Light->SetIntensityUnits(ELightUnits::Candelas);
            Light->SetIntensity(LightIntensities[Index]);
            Light->SetAttenuationRadius(750.f);
            Light->SetCastShadows(false);
            Light->SetWorldLocation(Center + LightOffsets[Index]);
            Light->RegisterComponent();
        }
        auto* Target = NewObject<UTextureRenderTarget2D>(Camera);
        Target->RenderTargetFormat = RTF_RGBA8_SRGB;
        Target->ClearColor = FLinearColor(.025f, .039f, .059f);
        Target->InitAutoFormat(384, 512);
        Capture->TextureTarget = Target;
        Brush.SetResourceObject(Target);
        Brush.SetImageSize(FVector2D(384, 512));
        Stage = Camera;
        return true;
    }

    void Render()
    {
        if (auto* Camera = Stage.Get())
        {
            const FVector Location = Center + FRotator(0, Yaw, 0).Vector() * Distance + FVector(0, 0, 12);
            Camera->SetActorLocationAndRotation(Location, (Center - Location).Rotation());
            Camera->GetCaptureComponent2D()->CaptureScene();
            Picture->Invalidate(EInvalidateWidgetReason::Paint);
        }
    }

    TWeakObjectPtr<UGameInstance> Game;
    TWeakObjectPtr<ASceneCapture2D> Stage;
    TSharedPtr<SImage> Picture;
    FSlateBrush Brush;
    FVector Center = FVector::ZeroVector;
    float Yaw = 0;
    float Distance = 365;
    double NextAttempt = 0;
    bool bInitialized = false;
};
}

TSharedRef<SWidget> MakeOrionCharacterViewer(UGameInstance* Game)
{
    return SNew(SOrionCharacterViewer).Game(TWeakObjectPtr<UGameInstance>(Game));
}
