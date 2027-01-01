/*
    Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2024-2026. All Rights Reserved.

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo / Destroyer Studios LLC

    SUBSYSTEM:    UI
    FILE:         SystemMapPanel.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    System-level map panel for Mission Navigation.

    - Resolves the selected system from UStarshatterEnvironmentSubsystem
    - Uses runtime StarSystem / OrbitalBody / OrbitalRegion as the map hierarchy source
    - Draws the primary star using GalaxyMap textures
    - Tints the surrounding ring using StarSystem affiliation
    - Draws planetary orbit rings
    - Draws planets above those rings using map/icon texture names from OrbitalBody
    - Scales planets from OrbitalBody radius
    - Draws moons using map/icon texture names from OrbitalBody
    - Mirrors GalaxyMapPanel input behavior:
        * right mouse drag = pan
        * mouse wheel = zoom
    - Clicking the map does not recenter
    - Double-clicking the primary star can activate a host navigation callback
    - System overview is shown on entry
    - Right-panel selection can recenter on a named body
*/

#include "SystemMapPanel.h"
#include "HyperClimateData.h"
#include "AtmosphereDisplay.h"

#include "MissionUIStyle.h"
#include "OfflineCutsceneExport.h"
#include "FormattingUtils.h"
#include "CombatGroupRegistry.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "StarSystem.h"
#include "Orbital.h"
#include "MissionNavDlg.h"
#include "OrbitalBody.h"
#include "OrbitalRegion.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"

#include "PlanetActor.h"
#include "PreviewScene.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RHI.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

class FMissionMapBodyPreview
{
public:
    const FSlateBrush* FindBrush(const OrbitalBody* Body) const
    {
        const FBodyView* View = Views.Find(Body);
        return View && View->Target.IsValid() ? &View->Brush : nullptr;
    }

    bool Update(const TArray<OrbitalBody*>& Bodies, const OrbitalBody* Focus, double Time)
    {
        if (GUsingNullRHI || Bodies.IsEmpty()) return false;
        if (!Scene && !Initialize()) return false;

        for (auto It = Views.CreateIterator(); It; ++It)
        {
            if (!Bodies.Contains(It.Key()))
            {
                if (It.Value().Planet.IsValid()) It.Value().Planet->Destroy();
                It.RemoveCurrent();
            }
        }

        if (Time < NextCaptureTime) return false;
        for (OrbitalBody* Body : Bodies)
        {
            const int32 Resolution = Body == Focus ? 2048 : 512;
            FBodyView* View = Views.Find(Body);
            if (View && View->Target.IsValid() && View->Target->SizeX != Resolution)
            {
                View->Target->ResizeTarget(Resolution, Resolution);
                Render(*View, Time);
                NextCaptureTime = Time + 0.06;
                return true;
            }
            if (!View)
            {
                View = &Views.Add(Body);
                if (InitializeBody(*View, *Body, Resolution))
                {
                    Render(*View, Time);
                    NextCaptureTime = Time + 0.06;
                    return true;
                }
            }
        }

        FBodyView* Oldest = nullptr;
        for (auto& Entry : Views)
        {
            FBodyView& View = Entry.Value;
            if (View.Target.IsValid() && (!Oldest || View.LastCapture < Oldest->LastCapture))
                Oldest = &View;
        }
        if (Oldest && Time - Oldest->LastCapture >= 0.4)
        {
            Render(*Oldest, Time);
            NextCaptureTime = Time + 0.12;
            return true;
        }
        return false;
    }

    void Clear()
    {
        Views.Empty();
        Capture.Reset();
        Scene.Reset();
        BaseMaterial.Reset();
        NextCaptureTime = 0;
    }

private:
    struct FBodyView
    {
        TWeakObjectPtr<APlanetActor> Planet;
        TStrongObjectPtr<UTextureRenderTarget2D> Target;
        TStrongObjectPtr<UMaterialInstanceDynamic> Material;
        FSlateBrush Brush;
        double LastCapture = 0;
        double Tilt = 0;
        double SpinDirection = 1;
    };

    bool Initialize()
    {
        BaseMaterial.Reset(LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/UI/Materials/M_UIPlayerShipMFD.M_UIPlayerShipMFD")));
        if (!BaseMaterial.IsValid()) return false;
        Scene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues()
            .SetEditor(false).SetCreatePhysicsScene(false).SetSkyBrightness(0.f));
        Capture = Scene->GetWorld()->SpawnActor<ASceneCapture2D>();
        if (!Capture.IsValid())
        {
            Clear();
            return false;
        }

        Capture->SetActorLocation(FVector(-350, 0, 0));
        auto* Component = Capture->GetCaptureComponent2D();
        Component->ProjectionType = ECameraProjectionMode::Orthographic;
        Component->OrthoWidth = 108.f;
        Component->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
        Component->CaptureSource = SCS_SceneColorHDR;
        Component->bCaptureEveryFrame = false;
        Component->bCaptureOnMovement = false;
        Component->ShowFlags.SetPostProcessing(false);
        return true;
    }

    static FString TextureStem(const char* TextureName)
    {
        FString Name = UTF8_TO_TCHAR(TextureName);
        Name.ReplaceInline(TEXT("\\"), TEXT("/"));
        return FPaths::GetBaseFilename(Name);
    }

    static UTexture2D* LoadTexture(const FString& Folder, const FString& Name)
    {
        if (Name.IsEmpty()) return nullptr;
        const FString Package = Folder / Name;
        if (!FPackageName::DoesPackageExist(Package)) return nullptr;
        return LoadObject<UTexture2D>(nullptr, *(Package + TEXT(".") + Name));
    }

    static UTexture2D* LoadSurface(const char* TextureName, bool bPrefer4K = false)
    {
        const FString Name = TextureStem(TextureName);
        FString Canonical = Name;
        if (!Canonical.RemoveFromEnd(TEXT("_hi"))) Canonical.RemoveFromEnd(TEXT("_lo"));
        if (bPrefer4K)
        {
            if (auto* Texture = LoadTexture(TEXT("/Game/UI/MissionNav/Surfaces"), Canonical))
                return Texture;
        }
        for (const TCHAR* Folder : {TEXT("/Game/GameData/Galaxy/PlanetMaterials"),
            TEXT("/Game/GameData/Galaxy/MoonMaterials")})
        {
            if (auto* Texture = LoadTexture(Folder, Name)) return Texture;
            if (auto* Texture = LoadTexture(Folder, Canonical)) return Texture;
        }
        return nullptr;
    }

    bool InitializeBody(FBodyView& View, const OrbitalBody& Body, int32 Resolution)
    {
        const bool bMoon = Body.GetType() == Orbital::MOON;
        const bool bGas = !bMoon && TextureStem(Body.GetTexture()).StartsWith(TEXT("GasGiant"));
        const TCHAR* PrefabName = bMoon ? TEXT("BP_MapMoon")
            : bGas ? TEXT("BP_MapGasGiant") : TEXT("BP_MapPlanet");
        const FString Package = FString(TEXT("/Game/UI/MissionNav/")) + PrefabName;
        UClass* Prefab = FPackageName::DoesPackageExist(Package)
            ? LoadClass<APlanetActor>(nullptr, *FString::Printf(TEXT("%s.%s_C"), *Package, PrefabName))
            : nullptr;
        auto* Planet = Scene->GetWorld()->SpawnActor<APlanetActor>(
            Prefab ? Prefab : APlanetActor::StaticClass());
        if (!Planet) return false;

        UTexture2D* Surface = nullptr;
        if (FCStringAnsi::Stricmp(Body.GetName(), "Janek") == 0)
            Surface = LoadTexture(TEXT("/Game/Models/Universe/Planets/Janek"), TEXT("T_JanekWorldScapeOrbit"));
        if (!Surface) Surface = LoadSurface(Body.GetHighResTexture(), true);
        if (!Surface) Surface = LoadSurface(Body.GetTexture(), true);
        Planet->SetPlanetRadius(50.f);
        if (Surface) Surface->SetForceMipLevelsToBeResident(2.f);
        if (Surface)
        {
            auto* MapMaterial = LoadObject<UMaterialInterface>(nullptr,
                TEXT("/Game/UI/MissionNav/M_MapBody.M_MapBody"));
            if (MapMaterial)
            {
                auto* Material = UMaterialInstanceDynamic::Create(MapMaterial, Planet);
                Material->SetTextureParameterValue(TEXT("Surface"), Surface);
                Planet->GetPlanetMeshComponent()->SetMaterial(0, Material);
            }
            else
            {
                Planet->SetPlanetTextures(Surface, LoadSurface(Body.GetGlossTexture()),
                    LoadSurface(Body.GetGlowTexture()));
                Planet->SetLightDirection(FVector(-1, -0.45, 0.45).GetSafeNormal());
            }
        }
        else
        {
            const TCHAR* MaterialPath = bGas
                ? TEXT("/Game/Space_Creator/Planet_Creator_2_V2/Materials/Material_Instances/MI_Gas_Planet_1.MI_Gas_Planet_1")
                : TEXT("/Game/Space_Creator/PlanetCreator_1_V2/Materials/Planet_Barren/Materials_Baked/MI_Planet_Barren_Baked_Complexity_2.MI_Planet_Barren_Baked_Complexity_2");
            if (auto* Material = LoadObject<UMaterialInterface>(nullptr, MaterialPath))
                Planet->GetPlanetMeshComponent()->SetMaterial(0, Material);
        }
        UE_LOG(LogTemp, Display, TEXT("[MissionNavBody] %hs surface=%s"), Body.GetName(),
            *GetPathNameSafe(Surface));
        Planet->SetActorEnableCollision(false);
        Planet->SetActorTickEnabled(false);
        View.Planet = Planet;
        View.Tilt = FMath::RadiansToDegrees(Body.GetTilt());
        View.SpinDirection = Body.IsRetrograde() ? -1.0 : 1.0;
        View.Target.Reset(NewObject<UTextureRenderTarget2D>(GetTransientPackage()));
        View.Target->RenderTargetFormat = RTF_RGBA16f;
        View.Target->bAutoGenerateMips = true;
        View.Target->MipsSamplerFilter = TF_Bilinear;
        View.Target->Filter = TF_Trilinear;
        View.Target->ClearColor = FLinearColor(0, 0, 0, 1);
        View.Target->InitAutoFormat(Resolution, Resolution);
        View.Target->UpdateResourceImmediate(true);
        View.Material.Reset(UMaterialInstanceDynamic::Create(BaseMaterial.Get(), GetTransientPackage()));
        View.Material->SetTextureParameterValue(TEXT("ShipTexture"), View.Target.Get());
        View.Brush.SetResourceObject(View.Material.Get());
        View.Brush.DrawAs = ESlateBrushDrawType::Image;
        return true;
    }

    void Render(FBodyView& View, double Time)
    {
        auto* Planet = View.Planet.Get();
        if (!Planet) return;
        Planet->SetActorRotation(FRotator(View.Tilt, 0, 0));
        Planet->GetPlanetMeshComponent()->SetRelativeRotation(
            FRotator(0, FMath::Fmod(Time * 4.0 * View.SpinDirection, 360.0), 0));
        auto* Component = Capture->GetCaptureComponent2D();
        Component->TextureTarget = View.Target.Get();
        Component->ShowOnlyActors.Reset();
        Component->ShowOnlyActors.Add(Planet);
        Scene->GetWorld()->SendAllEndOfFrameUpdates();
        Component->CaptureScene();
        View.LastCapture = Time;
    }

    TUniquePtr<FPreviewScene> Scene;
    TWeakObjectPtr<ASceneCapture2D> Capture;
    TStrongObjectPtr<UMaterialInterface> BaseMaterial;
    TMap<const OrbitalBody*, FBodyView> Views;
    double NextCaptureTime = 0;
};

static void DrawOrbitEllipseLines(
    FSlateWindowElementList& OutDrawElements,
    int32 LayerId,
    const FGeometry& Geometry,
    const FVector2D& Center,
    float OrbitRadius,
    float VerticalScale,
    float TiltRadians,
    const FLinearColor& Color,
    float Thickness = 1.0f,
    int32 Segments = 96)
{
    TArray<FVector2D> OrbitPoints;
    OrbitPoints.Reserve(Segments + 1);

    for (int32 SegmentIndex = 0; SegmentIndex <= Segments; ++SegmentIndex)
    {
        const float Angle = (2.0f * PI * SegmentIndex) / Segments;

        const float BaseX = FMath::Cos(Angle) * OrbitRadius;
        const float BaseY = FMath::Sin(Angle) * OrbitRadius * VerticalScale;

        const float RotX = BaseX * FMath::Cos(TiltRadians) - BaseY * FMath::Sin(TiltRadians);
        const float RotY = BaseX * FMath::Sin(TiltRadians) + BaseY * FMath::Cos(TiltRadians);

        OrbitPoints.Add(FVector2D(
            Center.X + RotX,
            Center.Y + RotY));
    }

    FSlateDrawElement::MakeLines(
        OutDrawElements,
        LayerId,
        Geometry.ToPaintGeometry(),
        OrbitPoints,
        ESlateDrawEffect::None,
        Color,
        true,
        Thickness);
}

static void DrawPlanetRingEllipseLines(
    FSlateWindowElementList& OutDrawElements,
    int32 LayerId,
    const FGeometry& Geometry,
    const FVector2D& Center,
    float RingRadiusX,
    float RingRadiusY,
    const FLinearColor& Color,
    float Thickness = 1.0f,
    float GapPixels = 1.25f,
    int32 Segments = 72)
{
    auto BuildEllipsePoints =
        [&](float RadiusX, float RadiusY, TArray<FVector2D>& OutPoints)
        {
            OutPoints.Reset();
            OutPoints.Reserve(Segments + 1);

            for (int32 SegmentIndex = 0; SegmentIndex <= Segments; ++SegmentIndex)
            {
                const float Angle = (2.0f * PI * SegmentIndex) / Segments;
                const float OffsetX = FMath::Cos(Angle) * RadiusX;
                const float OffsetY = FMath::Sin(Angle) * RadiusY;

                OutPoints.Add(FVector2D(
                    Center.X + OffsetX,
                    Center.Y + OffsetY));
            }
        };

    TArray<FVector2D> OuterRingPoints;
    TArray<FVector2D> InnerRingPoints;

    BuildEllipsePoints(RingRadiusX, RingRadiusY, OuterRingPoints);
    BuildEllipsePoints(
        FMath::Max(1.0f, RingRadiusX - GapPixels),
        FMath::Max(1.0f, RingRadiusY - GapPixels),
        InnerRingPoints);

    FSlateDrawElement::MakeLines(
        OutDrawElements,
        LayerId,
        Geometry.ToPaintGeometry(),
        OuterRingPoints,
        ESlateDrawEffect::None,
        Color,
        true,
        Thickness);

    FSlateDrawElement::MakeLines(
        OutDrawElements,
        LayerId + 1,
        Geometry.ToPaintGeometry(),
        InnerRingPoints,
        ESlateDrawEffect::None,
        Color,
        true,
        Thickness);
}

// ------------------------------------------------------------
// local runtime helpers
// ------------------------------------------------------------

namespace
{
    static StarSystem* ResolveRuntimeSystemByName(
        UGameInstance* GameInstance,
        const FString& ViewedSystemName)
    {
        if (!GameInstance || ViewedSystemName.IsEmpty())
        {
            return nullptr;
        }

        UStarshatterEnvironmentSubsystem* EnvironmentSubsystem =
            GameInstance->GetSubsystem<UStarshatterEnvironmentSubsystem>();

        if (!EnvironmentSubsystem)
        {
            return nullptr;
        }

        for (StarSystem* System : EnvironmentSubsystem->GetRuntimeStarSystems())
        {
            if (!System)
            {
                continue;
            }

            if (ViewedSystemName.Equals(ANSI_TO_TCHAR(System->GetName()), ESearchCase::IgnoreCase))
            {
                return System;
            }
        }

        return nullptr;
    }

    static OrbitalBody* GetPrimaryStarBody(StarSystem* InSystem)
    {
        if (!InSystem)
        {
            return nullptr;
        }

        ListIter<OrbitalBody> StarIter = InSystem->GetBodies();
        while (++StarIter)
        {
            OrbitalBody* StarBody = StarIter.value();
            if (StarBody && StarBody->GetType() == Orbital::STAR)
            {
                return StarBody;
            }
        }

        return nullptr;
    }

    static FString GetBodyTextureName(const OrbitalBody* Body)
    {
        if (!Body)
        {
            return FString();
        }

        const char* MapName = Body->GetMapName();
        if (MapName && MapName[0] != '\0')
        {
            return ANSI_TO_TCHAR(MapName);
        }

        const char* TexName = Body->GetTextureName();
        if (TexName && TexName[0] != '\0')
        {
            return ANSI_TO_TCHAR(TexName);
        }

        return FString();
    }

    static bool BodyHasRing(const OrbitalBody* Body)
    {
        return Body && Body->GetRingMax() > 0.0;
    }

    static ESPECTRAL_CLASS ToUISpectralClass(const OrbitalBody* Body)
    {
        if (!Body)
        {
            return ESPECTRAL_CLASS::G;
        }

        switch (Body->GetSubtype())
        {
        case Star::O:           return ESPECTRAL_CLASS::O;
        case Star::B:           return ESPECTRAL_CLASS::B;
        case Star::A:           return ESPECTRAL_CLASS::A;
        case Star::F:           return ESPECTRAL_CLASS::F;
        case Star::G:           return ESPECTRAL_CLASS::G;
        case Star::K:           return ESPECTRAL_CLASS::K;
        case Star::M:           return ESPECTRAL_CLASS::M;
        case Star::WHITE_DWARF: return ESPECTRAL_CLASS::WHITE_DWARF;
        case Star::RED_GIANT:   return ESPECTRAL_CLASS::RED_GIANT;
        case Star::BLACK_HOLE:  return ESPECTRAL_CLASS::BLACK_HOLE;
        default:                return ESPECTRAL_CLASS::G;
        }
    }
}

void USystemMapPanel::NativeConstruct()
{
    Super::NativeConstruct();

    SetVisibility(ESlateVisibility::Visible);
    SetIsFocusable(true);

    BuildLayout();

    if (RootCanvas)
    {
        RootCanvas->SetVisibility(ESlateVisibility::Visible);
        RootCanvas->SetClipping(EWidgetClipping::ClipToBounds);
    }

    ZoomScale = 1.0f;
    PanOffset = FVector2D::ZeroVector;
    bDraggingMap = false;
    DragStartScreenPosition = FVector2D::ZeroVector;
    DragStartPanOffset = FVector2D::ZeroVector;

    StarTextureCache.Empty();

    auto LoadMapTexture = [](const TCHAR* AssetPath) -> UTexture2D*
        {
            if (!AssetPath || !*AssetPath)
            {
                return nullptr;
            }

            UTexture2D* LoadedTexture = LoadObject<UTexture2D>(nullptr, AssetPath);
            if (!LoadedTexture)
            {
                UE_LOG(LogTemp, Warning, TEXT("[SystemMapPanel] Failed to load texture: %s"), AssetPath);
            }

            return LoadedTexture;
        };

    IFFRingTexture = LoadMapTexture(TEXT("/Game/UI/GalaxyMap/IFFRing.IFFRing"));

    StarTextureCache.Add(ESPECTRAL_CLASS::A, LoadMapTexture(TEXT("/Game/UI/GalaxyMap/StarA_map.StarA_map")));
    StarTextureCache.Add(ESPECTRAL_CLASS::B, LoadMapTexture(TEXT("/Game/UI/GalaxyMap/StarB_map.StarB_map")));
    StarTextureCache.Add(ESPECTRAL_CLASS::F, LoadMapTexture(TEXT("/Game/UI/GalaxyMap/StarF_map.StarF_map")));
    StarTextureCache.Add(ESPECTRAL_CLASS::G, LoadMapTexture(TEXT("/Game/UI/GalaxyMap/StarG_map.StarG_map")));
    StarTextureCache.Add(ESPECTRAL_CLASS::K, LoadMapTexture(TEXT("/Game/UI/GalaxyMap/StarK_map.StarK_map")));
    StarTextureCache.Add(ESPECTRAL_CLASS::M, LoadMapTexture(TEXT("/Game/UI/GalaxyMap/StarM_map.StarM_map")));
    StarTextureCache.Add(ESPECTRAL_CLASS::O, LoadMapTexture(TEXT("/Game/UI/GalaxyMap/StarO_map.StarO_map")));
    StarTextureCache.Add(ESPECTRAL_CLASS::WHITE_DWARF, LoadMapTexture(TEXT("/Game/UI/GalaxyMap/White.White")));
    StarTextureCache.Add(ESPECTRAL_CLASS::RED_GIANT, LoadMapTexture(TEXT("/Game/UI/GalaxyMap/StarG_map.StarG_map")));
    StarTextureCache.Add(ESPECTRAL_CLASS::BLACK_HOLE, LoadMapTexture(TEXT("/Game/UI/GalaxyMap/White.White")));

    RefreshView();
}

void USystemMapPanel::EnableMissionBodyMeshes()
{
    // Film overlays can use the map's icons without running its live render targets.
    if (!OfflineCutsceneExport::IsRequested())
        MissionBodyPreview = MakeShared<FMissionMapBodyPreview>();
}

void USystemMapPanel::SetMissionBodyPreviewActive(bool bActive)
{
    if (bMissionBodyPreviewActive == bActive)
        return;

    bMissionBodyPreviewActive = bActive;
    if (!bActive && MissionBodyPreview)
        MissionBodyPreview->Clear();
}

void USystemMapPanel::NativeDestruct()
{
    if (MissionBodyPreview) MissionBodyPreview->Clear();
    Super::NativeDestruct();
}

void USystemMapPanel::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
    Super::NativeTick(MyGeometry, InDeltaTime);

    if (MissionBodyPreview && bMissionBodyPreviewActive && IsVisible())
    {
        TArray<OrbitalBody*> Bodies;
        GetPlanetMapBodies(Bodies);
        const int32 PlanetCount = Bodies.Num();
        for (int32 Index = 0; Index < PlanetCount; ++Index)
        {
            if (Bodies[Index]->GetType() != Orbital::PLANET) continue;
            ListIter<OrbitalBody> Satellites = Bodies[Index]->Satellites();
            while (++Satellites)
                if (OrbitalBody* Moon = Satellites.value()) Bodies.Add(Moon);
        }
        if (MissionBodyPreview->Update(Bodies, FocusedMoon ? FocusedMoon : FocusedPlanet, FPlatformTime::Seconds()))
            Invalidate(EInvalidateWidget::Paint);
    }

    if (bCameraAnimating)
    {
        PanOffset = FMath::Vector2DInterpTo(
            PanOffset,
            TargetPan,
            InDeltaTime,
            CameraInterpSpeed);

        if (bSmoothZoomStep)
        {
            ZoomStepElapsed += InDeltaTime;
            const float T = FMath::Clamp(ZoomStepElapsed / ZoomStepDuration, 0.0f, 1.0f);
            const float SmoothT = T * T * (3.0f - 2.0f * T);
            ZoomScale = FMath::Lerp(ZoomStepStart, TargetZoom, SmoothT);
        }
        else
        {
            ZoomScale = FMath::FInterpTo(
                ZoomScale, TargetZoom, InDeltaTime, CameraInterpSpeed);
        }

        const bool bPanDone = PanOffset.Equals(TargetPan, 0.5f);
        const bool bZoomDone = bSmoothZoomStep ? ZoomStepElapsed >= ZoomStepDuration : FMath::IsNearlyEqual(ZoomScale, TargetZoom, 0.01f);

        if (bPanDone && bZoomDone)
        {
            PanOffset = TargetPan;
            ZoomScale = TargetZoom;
            bCameraAnimating = false;
        }

        Invalidate(EInvalidateWidget::Paint);
    }
}
void USystemMapPanel::SetViewedSystemName(const FString& InSystemName)
{
    const FString NewSystemName = InSystemName.TrimStartAndEnd();

    const bool bSystemChanged =
        !ViewedSystemName.Equals(NewSystemName, ESearchCase::IgnoreCase);

    ViewedSystemName = NewSystemName;

    if (bSystemChanged)
    {
        ResetSystemView();
    }

    RefreshView();
    Invalidate(EInvalidateWidget::Paint);
}

void USystemMapPanel::ShowSystemOverview()
{
    ResetSystemView();
}

void USystemMapPanel::BuildMissionProjection(const FVector2D& Size,
    TArray<FProjectedMapBody>& Bodies, TArray<TArray<FVector2D>>* Orbits) const
{
    if (!CachedPrimaryStarBody || Size.X <= 0 || Size.Y <= 0) return;

    const FVector2D ScreenCenter = Size * 0.5 + PanOffset;
    const double ShortSide = FMath::Min(Size.X, Size.Y);
    const double FocalLength = ShortSide * 1.10 * ZoomScale;
    const double Azimuth = FMath::DegreesToRadians(MissionMapAzimuth);
    const double Elevation = FMath::DegreesToRadians(MissionMapElevation);
    const FVector Forward(FMath::Cos(Elevation) * FMath::Cos(Azimuth),
        FMath::Cos(Elevation) * FMath::Sin(Azimuth), -FMath::Sin(Elevation));
    const FVector Right(-FMath::Sin(Azimuth), FMath::Cos(Azimuth), 0);
    const FVector Up = FVector::CrossProduct(Forward, Right);
    const FVector Camera = -Forward * 2.85;

    auto Project = [&](const FVector& Position, double& Depth)
    {
        const FVector Relative = Position - Camera;
        Depth = FVector::DotProduct(Relative, Forward);
        return ScreenCenter + FVector2D(FVector::DotProduct(Relative, Right),
            -FVector::DotProduct(Relative, Up)) * (FocalLength / Depth);
    };
    auto AddBody = [&](OrbitalBody* Body, const FVector& Position, double Diameter)
    {
        double Depth = 0;
        const FVector2D Center = Project(Position, Depth);
        Bodies.Add({Body, Center, static_cast<float>(FocalLength * Diameter / Depth), Depth});
    };
    auto OrbitPosition = [](const FVector& Parent, double Radius, const OrbitalBody* Body,double Phase)
    {
        return Parent + Body->SampleOrbit(Phase)*(Radius/FMath::Max(1.0,Body->Orbit()));
    };
    auto AddOrbit = [&](const FVector& Parent, double Radius,const OrbitalBody* Body, int32 Segments)
    {
        if (!Orbits) return;
        auto& Points = Orbits->AddDefaulted_GetRef();
        Points.Reserve(Segments + 1);
        for (int32 Index = 0; Index <= Segments; ++Index)
        {
            double Depth = 0;
            Points.Add(Project(OrbitPosition(Parent, Radius,Body, 2.0 * PI * Index / Segments), Depth));
        }
    };

    if (FocusedMoon)
    {
        AddBody(FocusedMoon, FVector::ZeroVector, 0.96);
        return;
    }

    double MaxPlanetOrbit = 0;
    for (const OrbitalBody* Planet : CachedPlanetBodies)
        if (Planet) MaxPlanetOrbit = FMath::Max(MaxPlanetOrbit, Planet->Apoapsis()+Planet->ClearanceRadius());

    if (!FocusedPlanet) AddBody(CachedPrimaryStarBody, FVector::ZeroVector, 0.20);
    for (int32 PlanetIndex = 0; PlanetIndex < CachedPlanetBodies.Num(); ++PlanetIndex)
    {
        OrbitalBody* Planet = CachedPlanetBodies[PlanetIndex];
        if (!Planet || (FocusedPlanet && Planet != FocusedPlanet)) continue;
        const double Radius = .95 * Planet->Orbit() / FMath::Max(1.0,MaxPlanetOrbit);
        const FVector PlanetPosition = FocusedPlanet ? FVector::ZeroVector
            : OrbitPosition(FVector::ZeroVector, Radius,Planet,Planet->Phase());
        const double PlanetDiameter = FocusedPlanet ? 0.63
            : FMath::Clamp(static_cast<double>(ComputePlanetDrawSize(Planet)) / 310.0, 0.065, 0.19);
        if (!FocusedPlanet) AddOrbit(FVector::ZeroVector, Radius,Planet, 96);
        AddBody(Planet, PlanetPosition, PlanetDiameter);

        double MaxMoonOrbit = 0;
        ListIter<OrbitalBody> Satellites = Planet->Satellites();
        while (++Satellites)
            if (const OrbitalBody* Moon = Satellites.value())
                MaxMoonOrbit = FMath::Max(MaxMoonOrbit, Moon->Apoapsis()+Moon->Radius());

        int32 MoonIndex = 0;
        ListIter<OrbitalBody> Moons = Planet->Satellites();
        while (++Moons)
        {
            OrbitalBody* Moon = Moons.value();
            if (!Moon) continue;
            const double Fraction=Moon->Orbit()/FMath::Max(1.0,MaxMoonOrbit);
            const double MoonRadius=FocusedPlanet?.94*Fraction:PlanetDiameter*1.27*Fraction;
            AddOrbit(PlanetPosition, MoonRadius,Moon, 48);
            AddBody(Moon, OrbitPosition(PlanetPosition, MoonRadius,Moon,Moon->Phase()), FocusedPlanet ? 0.12 : 0.027);
        }
    }
}

void USystemMapPanel::FocusMissionBody(OrbitalBody* Body)
{
    if (!Body || Body == CachedPrimaryStarBody)
    {
        ShowSystemOverview();
        return;
    }

    FocusedPlanet = Body->GetType() == Orbital::PLANET ? Body : nullptr;
    FocusedMoon = Body->GetType() == Orbital::MOON ? Body : nullptr;
    if (FocusedMoon)
    {
        for (OrbitalBody* Planet : CachedPlanetBodies)
        {
            if (!Planet) continue;
            ListIter<OrbitalBody> Moons = Planet->Satellites();
            while (++Moons)
                if (Moons.value() == FocusedMoon) FocusedPlanet = Planet;
            if (FocusedPlanet) break;
        }
        SavedPlanetZoom = 1.0f;
        SavedPlanetPan = FVector2D::ZeroVector;
    }
    SelectedBodyName = UTF8_TO_TCHAR(Body->GetName());
    ZoomScale = TargetZoom = 1.0f;
    PanOffset = TargetPan = FVector2D::ZeroVector;
    bCameraAnimating = bSmoothZoomStep = false;
    Invalidate(EInvalidateWidget::Paint);
}

bool USystemMapPanel::CenterOnBodyByName(const FString& InBodyName)
{
    if (!bValidSystem || !CachedPrimaryStarBody)
    {
        return false;
    }

    const FString TargetName = InBodyName.TrimStartAndEnd();

    if (TargetName.IsEmpty())
    {
        return false;
    }

    // star = reset view (legacy behavior)
    if (TargetName.Equals(ANSI_TO_TCHAR(CachedPrimaryStarBody->GetName()), ESearchCase::IgnoreCase))
    {
        ResetSystemView();
        return true;
    }

    if (MissionBodyPreview)
    {
        for (OrbitalBody* Planet : CachedPlanetBodies)
        {
            if (!Planet) continue;
            if (TargetName.Equals(UTF8_TO_TCHAR(Planet->GetName()), ESearchCase::IgnoreCase))
            {
                FocusMissionBody(Planet);
                return true;
            }
            ListIter<OrbitalBody> Moons = Planet->Satellites();
            while (++Moons)
            {
                OrbitalBody* Moon = Moons.value();
                if (Moon && TargetName.Equals(UTF8_TO_TCHAR(Moon->GetName()), ESearchCase::IgnoreCase))
                {
                    FocusMissionBody(Moon);
                    return true;
                }
            }
        }
        return false;
    }

    FVector2D UnzoomedOffset = FVector2D::ZeroVector;
    if (!FindBodyOffsetByName(TargetName, UnzoomedOffset))
    {
        return false;
    }

    const FVector2D PanelSize = GetCachedGeometry().GetLocalSize();

    // determine body type for zoom policy
    OrbitalBody* TargetBody = nullptr;

    for (OrbitalBody* Planet : CachedPlanetBodies)
    {
        if (!Planet) continue;

        if (TargetName.Equals(ANSI_TO_TCHAR(Planet->GetName()), ESearchCase::IgnoreCase))
        {
            TargetBody = Planet;
            break;
        }

        ListIter<OrbitalBody> MoonIter = Planet->Satellites();
        while (++MoonIter)
        {
            OrbitalBody* Moon = MoonIter.value();
            if (Moon && TargetName.Equals(ANSI_TO_TCHAR(Moon->GetName()), ESearchCase::IgnoreCase))
            {
                TargetBody = Moon;
                break;
            }
        }
    }

    const float DesiredZoom = GetFocusZoomForBody(TargetBody);
    const FVector2D DesiredPan = -(UnzoomedOffset * DesiredZoom);

    TargetZoom = DesiredZoom;
    TargetPan = ClampPanOffset(DesiredPan, PanelSize);
    bSmoothZoomStep = false;
    bCameraAnimating = true;

    return true;
}

void USystemMapPanel::BuildLayout()
{
    if (!WidgetTree)
    {
        return;
    }

    if (!RootCanvas)
    {
        RootCanvas =
            WidgetTree->ConstructWidget<UCanvasPanel>(
                UCanvasPanel::StaticClass(),
                TEXT("SystemMapRootCanvas"));

        RootCanvas->SetVisibility(ESlateVisibility::Visible);
        WidgetTree->RootWidget = RootCanvas;
    }

    if (!HeaderText)
    {
        HeaderText =
            WidgetTree->ConstructWidget<UTextBlock>(
                UTextBlock::StaticClass(),
                TEXT("SystemMapHeaderText"));

        HeaderText->SetFont(MissionUIStyle::GetHeaderFont(16));
        HeaderText->SetColorAndOpacity(MissionUIStyle::HeaderText);
        HeaderText->SetJustification(ETextJustify::Left);
        HeaderText->SetVisibility(ESlateVisibility::HitTestInvisible);

        if (UCanvasPanelSlot* HeaderCanvasSlot = RootCanvas->AddChildToCanvas(HeaderText))
        {
            HeaderCanvasSlot->SetAnchors(FAnchors(0.f, 0.f, 0.f, 0.f));
            HeaderCanvasSlot->SetPosition(FVector2D(8.f, 8.f));
            HeaderCanvasSlot->SetSize(FVector2D(420.f, 24.f));
        }
    }

    if (!InfoText)
    {
        InfoText =
            WidgetTree->ConstructWidget<UTextBlock>(
                UTextBlock::StaticClass(),
                TEXT("SystemMapInfoText"));

        InfoText->SetFont(MissionUIStyle::GetInfoValueFont());
        InfoText->SetColorAndOpacity(MissionUIStyle::InfoValueText);
        InfoText->SetJustification(ETextJustify::Right);
        InfoText->SetVisibility(ESlateVisibility::HitTestInvisible);

        if (UCanvasPanelSlot* InfoCanvasSlot = RootCanvas->AddChildToCanvas(InfoText))
        {
            InfoCanvasSlot->SetAnchors(FAnchors(1.f, 0.f, 1.f, 0.f));
            InfoCanvasSlot->SetAlignment(FVector2D(1.f, 0.f));
            InfoCanvasSlot->SetPosition(FVector2D(-8.f, 8.f));
            InfoCanvasSlot->SetSize(FVector2D(320.f, 24.f));
        }
    }
}

bool USystemMapPanel::ResolveViewedSystem(StarSystem*& OutSystem) const
{
    OutSystem = nullptr;

    if (ViewedSystemName.IsEmpty())
    {
        return false;
    }

    OutSystem = ResolveRuntimeSystemByName(GetGameInstance(), ViewedSystemName);
    return (OutSystem != nullptr);
}

UTexture2D* USystemMapPanel::GetStarTextureForClass(ESPECTRAL_CLASS InClass) const
{
    if (const TObjectPtr<UTexture2D>* FoundTexture = StarTextureCache.Find(InClass))
    {
        return FoundTexture->Get();
    }

    if (const TObjectPtr<UTexture2D>* FallbackTexture = StarTextureCache.Find(ESPECTRAL_CLASS::G))
    {
        return FallbackTexture->Get();
    }

    return nullptr;
}

UTexture2D* USystemMapPanel::LoadPlanetMapTextureByName(const FString& TextureName) const
{
    if (TextureName.IsEmpty())
    {
        return nullptr;
    }

    const FString AssetPath = FString::Printf(
        TEXT("/Game/UI/PlanetMap/%s.%s"),
        *TextureName,
        *TextureName);

    UTexture2D* LoadedTexture = LoadObject<UTexture2D>(nullptr, *AssetPath);
    if (!LoadedTexture)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemMapPanel] Failed to load planet-map texture: %s"),
            *AssetPath);
    }

    return LoadedTexture;
}

UTexture2D* USystemMapPanel::GetPlanetTexture(const OrbitalBody* InPlanet) const
{
    return LoadPlanetMapTextureByName(GetBodyTextureName(InPlanet));
}

UTexture2D* USystemMapPanel::GetMoonTexture(const OrbitalBody* InMoon) const
{
    return LoadPlanetMapTextureByName(GetBodyTextureName(InMoon));
}

float USystemMapPanel::ComputeStarDrawSize(const OrbitalBody* InStar) const
{
    if (!InStar)
    {
        return 28.0f;
    }

    const float RawRadius = static_cast<float>(InStar->Radius());

    if (RawRadius <= 0.0f)
    {
        return 28.0f;
    }

    const float VisualSize = FMath::LogX(10.0f, RawRadius + 1.0f) * 5.0f;
    return FMath::Clamp(VisualSize, 24.0f, 64.0f);
}

float USystemMapPanel::ComputeRingDrawSize(const OrbitalBody* InStar) const
{
    return ComputeStarDrawSize(InStar) + 12.0f;
}

float USystemMapPanel::ComputeMaxDrawOrbitRadius(const FVector2D& PanelSize, float StarSize) const
{
    const float HorizontalLimit = (PanelSize.X * 0.5f) - 60.0f;
    const float VerticalLimit = (PanelSize.Y * 0.5f) - 120.0f;
    const float SafeLimit = FMath::Min(HorizontalLimit, VerticalLimit);

    return FMath::Clamp(SafeLimit - (StarSize * 0.10f), 280.0f, 500.0f);
}

float USystemMapPanel::ComputePlanetOrbitRadius(
    const OrbitalBody* InPlanet,
    float MaxOrbitInSystem,
    float MaxDrawRadius) const
{
    if (!InPlanet)
    {
        return 0.0f;
    }

    const float OrbitValue = static_cast<float>(InPlanet->Orbit());

    if (OrbitValue <= 0.0f || MaxOrbitInSystem <= 0.0f)
    {
        return 0.0f;
    }

    const float NormalizedOrbit =
        FMath::Clamp(OrbitValue / MaxOrbitInSystem, 0.0f, 1.0f);

    const float MinOrbitRadius = 165.0f;
    const float SpreadOrbit = FMath::Pow(NormalizedOrbit, 1.55f);

    return FMath::Lerp(MinOrbitRadius, MaxDrawRadius, SpreadOrbit);
}

float USystemMapPanel::ComputePlanetDrawSize(const OrbitalBody* InPlanet) const
{
    if (!InPlanet)
    {
        return 10.0f;
    }

    const float RawRadius = static_cast<float>(InPlanet->Radius());

    if (RawRadius <= 0.0f)
    {
        return 10.0f;
    }

    const FString IconName = GetBodyTextureName(InPlanet).ToLower();

    const bool bGasGiant =
        IconName.Contains(TEXT("gasgiant")) ||
        RawRadius >= 12.0e6f;

    if (bGasGiant)
    {
        return FMath::Clamp(14.0f + (RawRadius / 1.2e6f), 24.0f, 60.0f);
    }

    return FMath::Clamp(6.0f + (RawRadius / 1.2e6f), 8.0f, 24.0f);
}

float USystemMapPanel::ComputePlanetAngleRadians(const OrbitalBody* InPlanet, int32 PlanetIndex) const
{
    if (!InPlanet)
    {
        return FMath::DegreesToRadians(PlanetIndex * 57.0f);
    }

    const FVector PlanetLocation = InPlanet->Location();
    const Orbital* Primary = InPlanet->Primary();

    if (Primary)
    {
        const FVector Delta = PlanetLocation - Primary->Location();
        if (!Delta.IsNearlyZero())
        {
            return FMath::Atan2(Delta.Y, Delta.X);
        }
    }

    return FMath::DegreesToRadians(PlanetIndex * 57.0f);
}

float USystemMapPanel::ComputeMoonOrbitRadius(
    const OrbitalBody* InMoon,
    float MaxMoonOrbitForPlanet,
    float ParentPlanetDrawSize) const
{
    if (!InMoon)
    {
        return ParentPlanetDrawSize * 0.78f;
    }

    const float OrbitValue = static_cast<float>(InMoon->Orbit());

    if (FocusedPlanet)
    {
        // Fit the focused moon system into the panel. This helper is shared
        // by orbit painting, selection and the 3D actor placement lookup.
        const FVector2D PanelSize = GetCachedGeometry().GetLocalSize();
        float LargestMoonRadius = 0.0f;
        ListIter<OrbitalBody> MoonIter = FocusedPlanet->Satellites();
        while (++MoonIter)
        {
            if (OrbitalBody* Moon = MoonIter.value())
            {
                LargestMoonRadius = FMath::Max(
                    LargestMoonRadius, ComputeMoonDrawSize(Moon) * 0.5f);
            }
        }

        const float EdgeMargin = 24.0f + LargestMoonRadius;
        const float OuterRadius = FMath::Max(
            0.0f, static_cast<float>(FMath::Min(PanelSize.X, PanelSize.Y) * 0.5) - EdgeMargin);
        const float InnerRadius = FMath::Min(
            OuterRadius, FMath::Max((ParentPlanetDrawSize / FMath::Max(ZoomScale, 0.01f)) * 0.5f + 24.0f,
                OuterRadius * 0.25f));
        const float OrbitFraction = MaxMoonOrbitForPlanet > 0.0f
            ? FMath::Clamp(OrbitValue / MaxMoonOrbitForPlanet, 0.0f, 1.0f)
            : 1.0f;

        return FMath::Lerp(InnerRadius, OuterRadius, OrbitFraction) * ZoomScale;
    }

    if (OrbitValue <= 0.0f || MaxMoonOrbitForPlanet <= 0.0f)
    {
        return ParentPlanetDrawSize * 0.78f;
    }

    const float NormalizedOrbit =
        FMath::Clamp(OrbitValue / MaxMoonOrbitForPlanet, 0.0f, 1.0f);

    const float MinMoonOrbitRadius = ParentPlanetDrawSize * 0.78f;
    const float MaxMoonOrbitRadius = ParentPlanetDrawSize * 1.20f;

    return FMath::Lerp(MinMoonOrbitRadius, MaxMoonOrbitRadius, NormalizedOrbit);
}

float USystemMapPanel::ComputeMoonDrawSize(const OrbitalBody* InMoon) const
{
    if (!InMoon)
    {
        return FocusedPlanet ? 12.0f : 1.0f;
    }

    const float RawRadius = static_cast<float>(InMoon->Radius());

    if (RawRadius <= 0.0f)
    {
        return FocusedPlanet ? 12.0f : 1.0f;
    }

    const float VisualSize = FMath::LogX(10.0f, RawRadius + 1.0f) * 1.0f;
    // Focused moons need readable silhouettes; keep system-overview sizing.
    if (FocusedPlanet)
    {
        return FMath::Clamp(VisualSize * 2.5f, 12.0f, 20.0f);
    }
    return FMath::Clamp(VisualSize, 1.0f, 3.0f);
}

float USystemMapPanel::ComputeMoonAngleRadians(const OrbitalBody* InMoon, int32 MoonIndex) const
{
    if (!InMoon)
    {
        return FMath::DegreesToRadians(MoonIndex * 83.0f);
    }

    const FVector MoonLocation = InMoon->Location();
    const Orbital* Primary = InMoon->Primary();

    if (Primary)
    {
        const FVector Delta = MoonLocation - Primary->Location();
        if (!Delta.IsNearlyZero())
        {
            return FMath::Atan2(Delta.Y, Delta.X);
        }
    }

    return FMath::DegreesToRadians(MoonIndex * 83.0f);
}

float USystemMapPanel::ComputeOrbitTiltRadians(const OrbitalBody* InPlanet) const
{
    if (!InPlanet)
    {
        return 0.0f;
    }

    return static_cast<float>(InPlanet->Tilt());
}

float USystemMapPanel::ComputeOrbitVerticalScale(const OrbitalBody* InPlanet) const
{
    if (!InPlanet)
    {
        return 1.0f;
    }

    const float Tilt = FMath::Abs(static_cast<float>(InPlanet->Tilt()));
    const float Scale = FMath::Cos(Tilt);

    return FMath::Clamp(Scale, 0.35f, 1.0f);
}

FVector2D USystemMapPanel::ComputeOrbitPosition(
    const FVector2D& SystemCenter,
    float OrbitRadius,
    float OrbitAngleRadians,
    float OrbitTiltRadians,
    float VerticalScale) const
{
    const float BaseX = FMath::Cos(OrbitAngleRadians) * OrbitRadius;
    const float BaseY = FMath::Sin(OrbitAngleRadians) * OrbitRadius * VerticalScale;

    const float RotX = BaseX * FMath::Cos(OrbitTiltRadians) - BaseY * FMath::Sin(OrbitTiltRadians);
    const float RotY = BaseX * FMath::Sin(OrbitTiltRadians) + BaseY * FMath::Cos(OrbitTiltRadians);

    return FVector2D(
        SystemCenter.X + RotX,
        SystemCenter.Y + RotY);
}

float USystemMapPanel::GetZoomedValue(float InValue) const
{
    return InValue * ZoomScale;
}

FVector2D USystemMapPanel::ClampPanOffset(const FVector2D& InOffset, const FVector2D& PanelSize) const
{
    const float TopPadding = 40.0f;
    const float BottomPadding = 120.0f;

    const FVector2D ExtendedPanelSize(
        PanelSize.X,
        PanelSize.Y + TopPadding + BottomPadding);

    const FVector2D BaseCenter(
        PanelSize.X * 0.5f,
        ((ExtendedPanelSize.Y * 0.5f) - TopPadding) - 10.0f);

    const float StarSize = GetZoomedValue(ComputeStarDrawSize(CachedPrimaryStarBody));
    const float Margin = FMath::Max(StarSize * 0.5f, 20.0f);

    const float MinPanXFromVisibility = Margin - BaseCenter.X;
    const float MaxPanXFromVisibility = (PanelSize.X - Margin) - BaseCenter.X;

    const float MinPanYFromVisibility = Margin - BaseCenter.Y;
    const float MaxPanYFromVisibility = (PanelSize.Y - Margin) - BaseCenter.Y;

    const float DragAllowanceX = FMath::Max(120.0f, PanelSize.X * (ZoomScale - 1.0f) * 0.60f);
    const float DragAllowanceY = FMath::Max(120.0f, PanelSize.Y * (ZoomScale - 1.0f) * 0.90f);

    const float MinPanX = FMath::Min(MinPanXFromVisibility, -DragAllowanceX);
    const float MaxPanX = FMath::Max(MaxPanXFromVisibility, DragAllowanceX);

    const float MinPanY = FMath::Min(MinPanYFromVisibility, -DragAllowanceY);
    const float MaxPanY = FMath::Max(MaxPanYFromVisibility, DragAllowanceY);

    return FVector2D(
        FMath::Clamp(InOffset.X, MinPanX, MaxPanX),
        FMath::Clamp(InOffset.Y, MinPanY, MaxPanY));
}

FLinearColor USystemMapPanel::ComputeStarTint(const OrbitalBody* InStar) const
{
    if (!InStar)
    {
        return FLinearColor(1.00f, 0.90f, 0.35f, 1.0f);
    }

    if (InStar->GetColor() != FColor(0, 0, 0, 0))
    {
        return FLinearColor(InStar->GetColor());
    }

    switch (ToUISpectralClass(InStar))
    {
    case ESPECTRAL_CLASS::O:           return FLinearColor(0.72f, 0.82f, 1.00f, 1.0f);
    case ESPECTRAL_CLASS::B:           return FLinearColor(0.78f, 0.86f, 1.00f, 1.0f);
    case ESPECTRAL_CLASS::A:           return FLinearColor(0.88f, 0.93f, 1.00f, 1.0f);
    case ESPECTRAL_CLASS::F:           return FLinearColor(1.00f, 0.98f, 0.85f, 1.0f);
    case ESPECTRAL_CLASS::G:           return FLinearColor(1.00f, 0.91f, 0.30f, 1.0f);
    case ESPECTRAL_CLASS::K:           return FLinearColor(1.00f, 0.72f, 0.24f, 1.0f);
    case ESPECTRAL_CLASS::M:           return FLinearColor(1.00f, 0.42f, 0.22f, 1.0f);
    case ESPECTRAL_CLASS::WHITE_DWARF: return FLinearColor(0.92f, 0.96f, 1.00f, 1.0f);
    case ESPECTRAL_CLASS::RED_GIANT:   return FLinearColor(1.00f, 0.40f, 0.20f, 1.0f);
    case ESPECTRAL_CLASS::BLACK_HOLE:  return FLinearColor(0.55f, 0.55f, 0.65f, 1.0f);
    default:                           return FLinearColor(1.00f, 0.90f, 0.35f, 1.0f);
    }
}

FLinearColor USystemMapPanel::ComputeSystemIFFRingTint(StarSystem* InSystem) const
{
    if (!InSystem)
    {
        return FLinearColor(0.60f, 0.75f, 1.00f, 0.80f);
    }

    switch (InSystem->GetAffiliation())
    {
    case 1:  return FLinearColor(0.25f, 0.65f, 1.00f, 0.90f);
    case 2:  return FLinearColor(1.00f, 0.25f, 0.25f, 0.90f);
    case 3:  return FLinearColor(1.00f, 0.85f, 0.25f, 0.90f);
    default: return FLinearColor(0.60f, 0.75f, 1.00f, 0.80f);
    }
}

void USystemMapPanel::RefreshView()
{
    CachedRuntimeSystem = nullptr;
    CachedPrimaryStarBody = nullptr;
    CachedPlanetBodies.Empty();

    bValidSystem = ResolveViewedSystem(CachedRuntimeSystem);

    if (HeaderText)
    {
        HeaderText->SetText(FText::FromString(
            ViewedSystemName.IsEmpty()
            ? TEXT("SYSTEM")
            : FString::Printf(TEXT("SYSTEM: %s"), *ViewedSystemName.ToUpper())));
    }

    if (!bValidSystem || !CachedRuntimeSystem)
    {
        if (InfoText)
        {
            InfoText->SetText(FText::FromString(TEXT("NO SYSTEM")));
        }

        return;
    }

    CachedPrimaryStarBody = GetPrimaryStarBody(CachedRuntimeSystem);
    if (!CachedPrimaryStarBody)
    {
        if (InfoText)
        {
            InfoText->SetText(FText::FromString(TEXT("NO STAR DATA")));
        }

        return;
    }

    ListIter<OrbitalBody> PlanetIter = CachedPrimaryStarBody->Satellites();
    while (++PlanetIter)
    {
        OrbitalBody* Planet = PlanetIter.value();
        if (Planet)
        {
            CachedPlanetBodies.Add(Planet);
        }
    }

    if (InfoText)
    {
        InfoText->SetText(FText::FromString(FString::Printf(
            TEXT("STAR: %s"),
            ANSI_TO_TCHAR(CachedPrimaryStarBody->GetName()))));
    }
}

bool USystemMapPanel::FindBodyOffsetByName(const FString& InBodyName, FVector2D& OutUnzoomedOffset) const
{
    OutUnzoomedOffset = FVector2D::ZeroVector;

    if (!bValidSystem || !CachedPrimaryStarBody)
    {
        return false;
    }

    const FVector2D PanelSize = GetCachedGeometry().GetLocalSize();

    const float TopPadding = 40.0f;
    const float BottomPadding = 120.0f;

    const FVector2D ExtendedPanelSize(
        PanelSize.X,
        PanelSize.Y + TopPadding + BottomPadding);

    float MaxOrbitInSystem = 0.0f;
    for (OrbitalBody* PlanetBody : CachedPlanetBodies)
    {
        if (PlanetBody)
        {
            MaxOrbitInSystem = FMath::Max(
                MaxOrbitInSystem,
                static_cast<float>(PlanetBody->Orbit()));
        }
    }

    const float UnzoomedStarSize = ComputeStarDrawSize(CachedPrimaryStarBody);
    const float UnzoomedMaxDrawOrbitRadius =
        ComputeMaxDrawOrbitRadius(ExtendedPanelSize, UnzoomedStarSize);

    for (int32 PlanetIndex = 0; PlanetIndex < CachedPlanetBodies.Num(); ++PlanetIndex)
    {
        OrbitalBody* PlanetBody = CachedPlanetBodies[PlanetIndex];
        if (!PlanetBody)
        {
            continue;
        }

        const float OrbitRadius = ComputePlanetOrbitRadius(
            PlanetBody,
            MaxOrbitInSystem,
            UnzoomedMaxDrawOrbitRadius);

        const float OrbitTiltRadians = ComputeOrbitTiltRadians(PlanetBody);
        const float OrbitVerticalScale = ComputeOrbitVerticalScale(PlanetBody);
        const float PlanetAngleRadians = ComputePlanetAngleRadians(PlanetBody, PlanetIndex);

        const FVector2D PlanetOffset = ComputeOrbitPosition(
            FVector2D::ZeroVector,
            OrbitRadius,
            PlanetAngleRadians,
            OrbitTiltRadians,
            OrbitVerticalScale);

        const FString PlanetName = ANSI_TO_TCHAR(PlanetBody->GetName());

        if (PlanetName.Equals(InBodyName, ESearchCase::IgnoreCase))
        {
            OutUnzoomedOffset = PlanetOffset;
            return true;
        }

        float MaxMoonOrbitForPlanet = 0.0f;
        ListIter<OrbitalBody> MoonOrbitIter = PlanetBody->Satellites();
        while (++MoonOrbitIter)
        {
            OrbitalBody* MoonBody = MoonOrbitIter.value();
            if (MoonBody)
            {
                MaxMoonOrbitForPlanet = FMath::Max(
                    MaxMoonOrbitForPlanet,
                    static_cast<float>(MoonBody->Orbit()));
            }
        }

        const float ParentPlanetDrawSize = ComputePlanetDrawSize(PlanetBody);

        int32 MoonIndex = 0;
        ListIter<OrbitalBody> MoonIter = PlanetBody->Satellites();
        while (++MoonIter)
        {
            OrbitalBody* MoonBody = MoonIter.value();
            if (!MoonBody)
            {
                continue;
            }

            const float MoonOrbitRadius = ComputeMoonOrbitRadius(
                MoonBody,
                MaxMoonOrbitForPlanet,
                ParentPlanetDrawSize);

            const float MoonAngleRadians = ComputeMoonAngleRadians(MoonBody, MoonIndex++);

            const FVector2D MoonOffset = PlanetOffset + FVector2D(
                FMath::Cos(MoonAngleRadians) * MoonOrbitRadius,
                FMath::Sin(MoonAngleRadians) * MoonOrbitRadius);

            const FString MoonName = ANSI_TO_TCHAR(MoonBody->GetName());

            if (MoonName.Equals(InBodyName, ESearchCase::IgnoreCase))
            {
                OutUnzoomedOffset = MoonOffset;
                return true;
            }
        }
    }

    return false;
}

bool USystemMapPanel::HandleClickSelection(
    const FVector2D& LocalPos,
    const FGeometry& InGeometry)
{
    if (MissionBodyPreview)
    {
        TArray<FProjectedMapBody> Bodies;
        BuildMissionProjection(InGeometry.GetLocalSize(), Bodies);
        Bodies.Sort([](const FProjectedMapBody& A, const FProjectedMapBody& B)
        {
            return A.Depth < B.Depth;
        });
        for (const FProjectedMapBody& Item : Bodies)
        {
            if (FVector2D::Distance(LocalPos, Item.Center) > FMath::Max(9.f, Item.Diameter * 0.5f))
                continue;
            if (Item.Body == FocusedMoon) ReturnToPlanetView();
            else if (Item.Body == FocusedPlanet) ShowSystemOverview();
            else FocusMissionBody(Item.Body);
            return true;
        }
        return false;
    }
    if (FocusedMoon)
    {
        const FVector2D Center = InGeometry.GetLocalSize() * 0.5f + PanOffset;
        if (FVector2D::Distance(LocalPos, Center) <= 48.0f * ZoomScale)
        {
            ReturnToPlanetView();
            return true;
        }
        return false;
    }
    if (FocusedPlanet)
    {
        ListIter<OrbitalBody> MoonIter = FocusedPlanet->Satellites();
        while (++MoonIter)
        {
            OrbitalBody* Moon = MoonIter.value();
            if (!Moon) continue;
            FVector2D MoonCenter;
            float MoonDiameter = 0.0f;
            if (FindBodyScreenPositionByName(ANSI_TO_TCHAR(Moon->GetName()),
                    InGeometry, MoonCenter, MoonDiameter) &&
                FVector2D::Distance(LocalPos, MoonCenter) <= FMath::Max(12.0f, MoonDiameter * 0.5f))
            {
                SavedPlanetZoom = ZoomScale;
                SavedPlanetPan = PanOffset;
                FocusedMoon = Moon;
                SelectedBodyName = ANSI_TO_TCHAR(Moon->GetName());
                ZoomScale = TargetZoom = 1.0f;
                PanOffset = TargetPan = FVector2D::ZeroVector;
                bCameraAnimating = bSmoothZoomStep = false;
                Invalidate(EInvalidateWidget::Paint);
                return true;
            }
        }
        FVector2D Center;
        float Diameter = 0.0f;
        if (FindBodyScreenPositionByName(
                ANSI_TO_TCHAR(FocusedPlanet->GetName()), InGeometry, Center, Diameter) &&
            FVector2D::Distance(LocalPos, Center) <= FMath::Max(12.0f, Diameter * 0.5f))
        {
            ShowSystemOverview();
            return true;
        }
        return false;
    }
    OrbitalBody* Hit = nullptr;
    double BestDistance = TNumericLimits<double>::Max();
    for (OrbitalBody* Planet : CachedPlanetBodies)
    {
        if (!Planet) continue;
        FVector2D Center;
        float Diameter = 0.0f;
        if (!FindBodyScreenPositionByName(
            ANSI_TO_TCHAR(Planet->GetName()), InGeometry, Center, Diameter)) continue;
        const double Distance = FVector2D::Distance(LocalPos, Center);
        if (Distance <= FMath::Max(12.0f, Diameter * 0.5f) && Distance < BestDistance)
        {
            Hit = Planet;
            BestDistance = Distance;
        }
    }
    if (!Hit) return false;
    FocusedPlanet = Hit;
    ZoomScale = 1.0f;
    SelectedBodyName = ANSI_TO_TCHAR(Hit->GetName());
    bCameraAnimating = false;
    bSmoothZoomStep = false;
    PanOffset = FVector2D::ZeroVector;
    TargetPan = PanOffset;
    TargetZoom = ZoomScale;
    Invalidate(EInvalidateWidget::Paint);
    return true;
}

void USystemMapPanel::ReturnToPlanetView()
{
    FocusedMoon = nullptr;
    ZoomScale = TargetZoom = SavedPlanetZoom;
    PanOffset = TargetPan = SavedPlanetPan;
    bCameraAnimating = bSmoothZoomStep = false;
    SelectedBodyName = FocusedPlanet ? ANSI_TO_TCHAR(FocusedPlanet->GetName()) : TEXT("");
    Invalidate(EInvalidateWidget::Paint);
}

void USystemMapPanel::StartZoomStep(float Delta)
{
    const float BaseZoom = bCameraAnimating ? TargetZoom : ZoomScale;
    const float ViewMinZoom = FocusedPlanet ? 0.5f : MinZoomScale;
    const float ViewMaxZoom = FocusedPlanet ? 3.0f : MaxZoomScale;
    TargetZoom = FMath::Clamp(BaseZoom + Delta, ViewMinZoom, ViewMaxZoom);
    ZoomStepStart = ZoomScale;
    ZoomStepElapsed = 0.0f;
    TargetPan = ClampPanOffset(PanOffset, GetCachedGeometry().GetLocalSize());
    bSmoothZoomStep = true;
    bCameraAnimating = true;
    Invalidate(EInvalidateWidget::Paint);
}

void USystemMapPanel::ZoomIn()
{
    StartZoomStep(0.1f);
}

void USystemMapPanel::ZoomOut()
{
    StartZoomStep(-0.1f);
}

void USystemMapPanel::ResetSystemView()
{
    FocusedMoon = nullptr;
    FocusedPlanet = nullptr;
    SelectedBodyName.Empty();
    bCameraAnimating = false;
    bSmoothZoomStep = false;
    TargetZoom = 1.0f;
    TargetPan = FVector2D::ZeroVector;
    ZoomScale = 1.0f;
    PanOffset = FVector2D::ZeroVector;
    bDraggingMap = false;

    Invalidate(EInvalidateWidget::Paint);
}

void USystemMapPanel::FocusOnPlanet(
    const FVector2D& RelativeOffset,
    const FVector2D& PanelSize)
{
    const FVector2D DesiredPan = -(RelativeOffset * ZoomScale);

    PanOffset = ClampPanOffset(DesiredPan, PanelSize);

    Invalidate(EInvalidateWidget::Paint);
}

FReply USystemMapPanel::NativeOnMouseButtonDown(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    const FKey Button = InMouseEvent.GetEffectingButton();
    if (MissionBodyPreview && (Button == EKeys::LeftMouseButton || Button == EKeys::MiddleMouseButton))
    {
        bCameraAnimating = false;
        MissionOrbitButton = Button;
        MissionOrbitStart = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
        bOrbitingMissionMap = false;
        return FReply::Handled().CaptureMouse(TakeWidget());
    }

    if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
    {
        // stop animation immediately (critical)
        bCameraAnimating = false;

        bDraggingMap = true;
        DragStartScreenPosition = InMouseEvent.GetScreenSpacePosition();
        DragStartPanOffset = PanOffset;

        return MissionBodyPreview ? FReply::Handled().CaptureMouse(TakeWidget()) : FReply::Handled();
    }

    if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
    {
        HandleClickSelection(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()), InGeometry);
        return FReply::Handled();
    }

    return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply USystemMapPanel::NativeOnMouseButtonDoubleClick(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
    {
        return Super::NativeOnMouseButtonDoubleClick(
            InGeometry,
            InMouseEvent);
    }

    if (MissionBodyPreview) return FReply::Handled();

    if (FocusedMoon) { ReturnToPlanetView(); return FReply::Handled(); }

    if (FocusedPlanet)
    {
        ShowSystemOverview();
        return FReply::Handled();
    }

    if (!bValidSystem || !CachedRuntimeSystem || !CachedPrimaryStarBody)
    {
        return Super::NativeOnMouseButtonDoubleClick(
            InGeometry,
            InMouseEvent);
    }

    const FVector2D PanelSize =
        InGeometry.GetLocalSize();

    const float TopPadding = 40.0f;
    const float BottomPadding = 120.0f;

    const FVector2D ExtendedPanelSize(
        PanelSize.X,
        PanelSize.Y + TopPadding + BottomPadding);

    // Must match the primary-star center used by NativePaint().
    const FVector2D SystemCenter(
        (PanelSize.X * 0.5f) + PanOffset.X,
        (((ExtendedPanelSize.Y * 0.5f) - TopPadding) - 10.0f) + PanOffset.Y);

    const float StarSize =
        GetZoomedValue(
            ComputeStarDrawSize(
                CachedPrimaryStarBody));

    // Slightly generous hit radius so the visible star and its immediate
    // ring area are easy to double-click.
    const float HitRadius =
        FMath::Max(
            StarSize * 0.60f,
            20.0f);

    const FVector2D LocalPoint =
        InGeometry.AbsoluteToLocal(
            InMouseEvent.GetScreenSpacePosition());

    if (FVector2D::Distance(
            LocalPoint,
            SystemCenter) <= HitRadius)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[SystemMapPanel] Primary star activated: %s"),
            *ViewedSystemName);

        if (OnPrimaryStarActivated.IsBound())
        {
            OnPrimaryStarActivated.Execute(
                ViewedSystemName);

            return FReply::Handled();
        }
    }

    return Super::NativeOnMouseButtonDoubleClick(
        InGeometry,
        InMouseEvent);
}

FReply USystemMapPanel::NativeOnMouseButtonUp(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    if (MissionOrbitButton.IsValid() && InMouseEvent.GetEffectingButton() == MissionOrbitButton)
    {
        if (!bOrbitingMissionMap && MissionOrbitButton == EKeys::LeftMouseButton)
            HandleClickSelection(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()), InGeometry);
        MissionOrbitButton = FKey();
        bOrbitingMissionMap = false;
        return FReply::Handled().ReleaseMouseCapture();
    }

    if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
    {
        bDraggingMap = false;
        return MissionBodyPreview ? FReply::Handled().ReleaseMouseCapture() : FReply::Handled();
    }

    return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

void USystemMapPanel::NativeOnMouseCaptureLost(const FCaptureLostEvent& Event)
{
    bDraggingMap = false;
    bOrbitingMissionMap = false;
    MissionOrbitButton = FKey();
    Super::NativeOnMouseCaptureLost(Event);
}

FReply USystemMapPanel::NativeOnMouseMove(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    if (MissionOrbitButton.IsValid())
    {
        const FVector2D Position = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
        if (!bOrbitingMissionMap && FVector2D::DistSquared(Position, MissionOrbitStart) < 16.0)
            return FReply::Handled();
        const FVector2D Previous = bOrbitingMissionMap
            ? InGeometry.AbsoluteToLocal(InMouseEvent.GetLastScreenSpacePosition()) : MissionOrbitStart;
        bOrbitingMissionMap = true;
        const FVector2D Delta = Position - Previous;
        MissionMapAzimuth = FMath::UnwindDegrees(MissionMapAzimuth + Delta.X * 0.32);
        MissionMapElevation = FMath::Clamp(MissionMapElevation - Delta.Y * 0.27, 8.0, 86.0);
        Invalidate(EInvalidateWidget::Paint);
        return FReply::Handled();
    }

    if (bDraggingMap)
    {
        const FVector2D MouseDelta = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition())
            - InGeometry.AbsoluteToLocal(DragStartScreenPosition);

        PanOffset = ClampPanOffset(
            DragStartPanOffset + MouseDelta,
            InGeometry.GetLocalSize());

        Invalidate(EInvalidateWidget::Paint);
        return FReply::Handled();
    }

    return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

FReply USystemMapPanel::NativeOnMouseWheel(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    const float Delta = InMouseEvent.GetWheelDelta();
    auto* Chart = Cast<UMissionNavDlg>(NavigationOwner);
    const bool bLiveChart = Chart && Chart->IsLiveChart();
    const FVector2D Point = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
    const auto ZoomAtCursor = [&](float Direction)
    {
        const float BaseZoom = bCameraAnimating ? TargetZoom : ZoomScale;
        const FVector2D BasePan = bCameraAnimating ? TargetPan : PanOffset;
        StartZoomStep(Direction * BaseZoom * 0.25f);
        const FVector2D CursorOffset = Point - InGeometry.GetLocalSize() * 0.5;
        TargetPan = ClampPanOffset(
            CursorOffset + (BasePan - CursorOffset) * (TargetZoom / BaseZoom), InGeometry.GetLocalSize());
    };

    if (Delta > 0.0f)
    {
        if (bLiveChart && MissionBodyPreview && !FocusedMoon &&
            (bCameraAnimating?TargetZoom:ZoomScale)>=1.2f)
        {
            TArray<FProjectedMapBody> Bodies;
            BuildMissionProjection(InGeometry.GetLocalSize(),Bodies);
            Bodies.Sort([](const FProjectedMapBody& A,const FProjectedMapBody& B){return A.Depth<B.Depth;});
            for (const auto& Body : Bodies)
                if (Body.Body!=FocusedPlanet && Body.Body!=CachedPrimaryStarBody &&
                    FVector2D::Distance(Point,Body.Center)<=FMath::Max(9.f,Body.Diameter*.5f))
                {
                    FocusMissionBody(Body.Body);
                    return FReply::Handled();
                }
        }
        if (bLiveChart && FocusedPlanet && (bCameraAnimating ? TargetZoom : ZoomScale) >= 3.0f - 0.01f)
        {
            OrbitalBody* FocusedBody = FocusedMoon ? FocusedMoon : FocusedPlanet;
            if (Chart->EnterOrbitalChart(*FocusedBody)) return FReply::Handled();
        }
        if (bLiveChart) ZoomAtCursor(1.0f);
        else ZoomIn();
        return FReply::Handled();
    }

    if (Delta < 0.0f)
    {
        if (bLiveChart && OnPrimaryStarActivated.IsBound() &&
            (bCameraAnimating ? TargetZoom : ZoomScale) <= MinZoomScale + 0.01f)
        {
            if (FocusedMoon) ReturnToPlanetView();
            else if (FocusedPlanet) ShowSystemOverview();
            else OnPrimaryStarActivated.Execute(ViewedSystemName);
            return FReply::Handled();
        }
        if (bLiveChart) ZoomAtCursor(-1.0f);
        else ZoomOut();
        return FReply::Handled();
    }

    return Super::NativeOnMouseWheel(InGeometry, InMouseEvent);
}

int32 USystemMapPanel::NativePaint(
    const FPaintArgs& Args,
    const FGeometry& AllottedGeometry,
    const FSlateRect& MyCullingRect,
    FSlateWindowElementList& OutDrawElements,
    int32 LayerId,
    const FWidgetStyle& InWidgetStyle,
    bool bParentEnabled) const
{
    LayerId = Super::NativePaint(
        Args,
        AllottedGeometry,
        MyCullingRect,
        OutDrawElements,
        LayerId,
        InWidgetStyle,
        bParentEnabled);

    if (!bValidSystem || !CachedRuntimeSystem || !CachedPrimaryStarBody)
    {
        return LayerId;
    }

    bool bMarakanCalendar=false;
    FString EmpireName = TEXT("Unknown empire");
    FLinearColor EmpireColor = FLinearColor::Gray;
    if (UGameInstance* GI = GetGameInstance())
    {
        if (UStarshatterEnvironmentSubsystem* Env =
            GI->GetSubsystem<UStarshatterEnvironmentSubsystem>())
        {
            if (const FS_Galaxy* Data = Env->FindGalaxyByName(ViewedSystemName))
            {
                bMarakanCalendar=Data->Empire==EEMPIRE_NAME::Marakan;
                EmpireName = UFormattingUtils::GetEmpireDisplayName(Data->Empire);
                // Match the empire palette used by SystemMarker.
                switch (Data->Empire)
                {
                case EEMPIRE_NAME::Terellian: EmpireColor = FLinearColor::Green; break;
                case EEMPIRE_NAME::Marakan: EmpireColor = FLinearColor::Red; break;
                default: EmpireColor = FLinearColor::Gray; break;
                }
            }
        }
    }
    auto DrawBodyInfo = [&](int32 PaintLayer) -> int32
    {
        const FVector2D PanelSize = AllottedGeometry.GetLocalSize();
        TArray<FString> BodyNames;
        const FString BoxTitle = FocusedMoon ? FString(ANSI_TO_TCHAR(FocusedMoon->GetName())) : FocusedPlanet
            ? FString(ANSI_TO_TCHAR(FocusedPlanet->GetName())) : ViewedSystemName;
        const FString ListTitle = FocusedPlanet ? TEXT("MOONS") : TEXT("PLANETS");
        if (FocusedPlanet && !FocusedMoon)
        {
            ListIter<OrbitalBody> MoonIter = FocusedPlanet->Satellites();
            while (++MoonIter)
            {
                if (OrbitalBody* Moon = MoonIter.value())
                    BodyNames.Add(ANSI_TO_TCHAR(Moon->GetName()));
            }
        }
        else if (!FocusedMoon)
        {
            for (OrbitalBody* Planet : CachedPlanetBodies)
            {
                if (Planet) BodyNames.Add(ANSI_TO_TCHAR(Planet->GetName()));
            }
        }
        TArray<FString> RegionNames;
        const Orbital* DisplayBody = FocusedMoon ? FocusedMoon : FocusedPlanet;
        ListIter<OrbitalRegion> RegionIter = CachedRuntimeSystem->GetAllRegions();
        while (++RegionIter)
        {
            OrbitalRegion* Region = RegionIter.value();
            if (!Region) continue;
            const Orbital* Parent = Region->Primary();
            // System view lists star-owned/unparented regions; body views
            // list only regions whose actual parent is that planet or moon.
            const bool bMatches = DisplayBody
                ? Parent == DisplayBody
                : (!Parent || Parent->GetType() == Orbital::STAR);
            if (bMatches)
                RegionNames.AddUnique(ANSI_TO_TCHAR(Region->GetName()));
        }
        TArray<FString> RegionLines;
        TSet<int32> RegionHeadingRows;
        TMap<int32, FLinearColor> RegionObjectColors;
        TMap<int32, FString> RegionObjectIcons;
        const auto* Env = UStarshatterEnvironmentSubsystem::Get();
        const FString BodyName = DisplayBody ? UTF8_TO_TCHAR(DisplayBody->GetName()) : TEXT("");
        const FPlanet* PlanetData = Env && FocusedPlanet && !FocusedMoon ? Env->PlanetMapByName.Find(BodyName) : nullptr;
        const FMoon* MoonData = Env && FocusedMoon ? Env->MoonMapByName.Find(BodyName) : nullptr;
        if (PlanetData || MoonData)
        {
            const auto& Locations = PlanetData ? PlanetData->Locations : MoonData->Locations;
            for (const FNamedBodyLocation& Site : Locations)
            {
                if (Site.Type == ELocationType::Airbase)
                    RegionObjectIcons.Add(RegionLines.Num(), TEXT("AirbaseHud"));
                RegionLines.Add(Site.Name);
            }
        }
        for (const FString& RegionName : RegionNames)
        {
            RegionHeadingRows.Add(RegionLines.Num());
            const OrbitalRegion* Region = CachedRuntimeSystem->FindRegion(TCHAR_TO_UTF8(*RegionName));
            RegionLines.Add(Region && Region->GetAsteroids() > 0
                ? RegionName + TEXT("  ·  ASTEROIDS") : RegionName);
            int32 ObjectCount = 0;
            for (const FS_CombatGroup* Group : CombatGroupRegistry::FindByRegion(RegionName))
            {
                if (!Group || (Group->Type != ECOMBATGROUP_TYPE::STATION &&
                    Group->Type != ECOMBATGROUP_TYPE::STARBASE &&
                    Group->Type != ECOMBATGROUP_TYPE::FLEET &&
                    Group->Type != ECOMBATGROUP_TYPE::CARRIER_GROUP &&
                    Group->Type != ECOMBATGROUP_TYPE::DESTROYER_SQUADRON &&
                    Group->Type != ECOMBATGROUP_TYPE::BATTLE_GROUP)) continue;
                const FString GroupSystem = Group->System.TrimStartAndEnd();
                if (!GroupSystem.IsEmpty() &&
                    !GroupSystem.Equals(ViewedSystemName, ESearchCase::IgnoreCase)) continue;
                const FString DisplayName = Group->DisplayName.TrimStartAndEnd();
                const FLinearColor GroupColor = Group->Iff == 1
                    ? FLinearColor(0.25f, 0.65f, 1.0f, 1.0f)
                    : Group->Iff <= 0
                        ? FLinearColor(0.65f, 0.65f, 0.65f, 1.0f)
                        : FLinearColor(1.0f, 0.25f, 0.25f, 1.0f);
                if (Group->Type == ECOMBATGROUP_TYPE::STATION)
                    RegionObjectIcons.Add(RegionLines.Num(), TEXT("StationHud"));
                RegionObjectColors.Add(RegionLines.Num(), GroupColor);
                RegionLines.Add(TEXT("- ") + (DisplayName.IsEmpty() ? Group->Name : DisplayName));
                ++ObjectCount;
            }
            if (ObjectCount == 0) RegionLines.Add(TEXT("No major objects"));
        }
        const float Width = FMath::Max(1.0f, FMath::Min(260.0f,
            static_cast<float>(PanelSize.X) * 0.5f - 24.0f));
        const float BodyHeight = (FocusedMoon ? 98.0f
            : 124.0f + FMath::Max(1, BodyNames.Num()) * 20.0f) + (DisplayBody ? 122.f : 0.f);
        const float RegionHeight = RegionLines.IsEmpty() ? 0.0f
            : 54.0f + RegionLines.Num() * 24.0f;
        const float Height = FMath::Max(BodyHeight, RegionHeight);
        const FVector2D BoxOrigin(
            FMath::Max(12.0, PanelSize.X - Width - 16.0),
            FMath::Max(12.0, PanelSize.Y - Height - 16.0));
        FSlateDrawElement::MakeBox(
            OutDrawElements, ++PaintLayer,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(Width, Height)), FSlateLayoutTransform(FVector2f(BoxOrigin))),
            FCoreStyle::Get().GetBrush("WhiteBrush"),
            ESlateDrawEffect::None, FLinearColor(0.025f, 0.04f, 0.065f, 0.94f));

        auto DrawInfoLine = [&](const FString& Text, float Y, int32 FontSize,
            const FLinearColor& Color)
        {
            FSlateDrawElement::MakeText(
                OutDrawElements, ++PaintLayer,
                AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(Width - 28.0f, 22.0f)), FSlateLayoutTransform(FVector2f(BoxOrigin + FVector2D(14.0f, Y)))),
                Text, MissionUIStyle::GetRowFont(FontSize),
                ESlateDrawEffect::None, Color);
        };
        DrawInfoLine(BoxTitle, 12.0f, 16,
            EmpireColor);
        DrawInfoLine(EmpireName, 38.0f, 11, EmpireColor);
        float ListTop=70.f;
        if (DisplayBody)
        {
            const FPlanetSurvey Survey=UHyperClimateLibrary::GetPlanetSurvey(
                UTF8_TO_TCHAR(CachedRuntimeSystem->GetName()),BodyName);
            if (Survey.Classification!=EPlanetSurveyClass::Unknown)
            {
                const FString Code=StaticEnum<EPlanetSurveyClass>()->GetNameStringByValue(
                    static_cast<int64>(Survey.Classification));
                DrawInfoLine(FString::Printf(TEXT("CLASS %s   /   %.0f C"),*Code,Survey.MeanCelsius),
                    60.f,11,FLinearColor(.72f,.87f,1.f));
                const FLinearColor Ink(.72f,.87f,1.f);
                DrawInfoLine(AtmosphereDisplay::Pressure(Survey),80.f,10,Ink);
                DrawInfoLine(AtmosphereDisplay::Climate(Survey),100.f,10,Ink);
                DrawInfoLine(AtmosphereDisplay::Day(Survey),120.f,10,Ink);
                const auto* Parent=FocusedMoon ? DisplayBody->Primary() : DisplayBody;
                if (Parent)
                    DrawInfoLine(AtmosphereDisplay::Date(GetGameInstance(),BodyName,Parent->Period(),
                        Parent->Eccentricity(),Survey.SolarHourSeconds,bMarakanCalendar),140.f,10,Ink);
                ListTop+=100.f;
                if(Survey.bRequiresSealedHabitat)
                {
                    DrawInfoLine(TEXT("Sealed habitat required"),160.f,10,FLinearColor(1.f,.8f,.45f));
                    ListTop+=20.f;
                }
            }
        }
        else
        {
            const auto StarSurvey=UHyperClimateLibrary::GetStellarSurvey(UTF8_TO_TCHAR(CachedRuntimeSystem->GetName()));
            if (StarSurvey.LuminosityClass!=ESurveyLuminosity::Unknown)
            {
                DrawInfoLine(FString::Printf(TEXT("%s   /   %.0f K"),*StarSurvey.Designation,StarSurvey.TemperatureK),
                    60.f,11,FLinearColor(.72f,.87f,1.f));
                ListTop+=20.f;
            }
        }
        if (!FocusedMoon)
        {
        DrawInfoLine(ListTitle, ListTop, 11, FLinearColor(0.65f, 0.78f, 0.92f));
        if (BodyNames.IsEmpty())
            DrawInfoLine(TEXT("None"), ListTop + 24.f, 11, FLinearColor::White);
        for (int32 Index = 0; Index < BodyNames.Num(); ++Index)
            DrawInfoLine(TEXT("- ") + BodyNames[Index], ListTop + 24.f + Index * 20.0f, 11,
                FLinearColor::White);
    }
        if (!RegionLines.IsEmpty())
        {
            const FVector2D RegionOrigin(48.0f, BoxOrigin.Y);
            FSlateDrawElement::MakeBox(
                OutDrawElements, ++PaintLayer,
                AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(Width, Height)), FSlateLayoutTransform(FVector2f(RegionOrigin))),
                FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None,
                FLinearColor(0.025f, 0.04f, 0.065f, 0.94f));
            auto DrawRegionLine = [&](const FString& Text, float Y, int32 FontSize,
                const FLinearColor& Color)
            {
                FSlateDrawElement::MakeText(
                    OutDrawElements, ++PaintLayer,
                    AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(Width - 48.0f, 22.0f)), FSlateLayoutTransform(FVector2f(RegionOrigin + FVector2D(34.0f, Y)))),
                    Text, MissionUIStyle::GetRowFont(FontSize),
                    ESlateDrawEffect::None, Color);
            };
            DrawRegionLine(DisplayBody ? TEXT("LOCAL STRUCTURES AND SECTORS") : TEXT("SECTORS"), 12.0f, 11, EmpireColor);
            for (int32 Index = 0; Index < RegionLines.Num(); ++Index)
            {
                const float RowY = 38.0f + Index * 24.0f;
                if (const FString* Icon = RegionObjectIcons.Find(Index))
                {
                    const FString Path = FString::Printf(TEXT("/Game/UI/HUD/%s.%s"), **Icon, **Icon);
                    if (auto* Texture = LoadObject<UTexture2D>(nullptr, *Path))
                    {
                        FSlateBrush Brush;
                        Brush.SetResourceObject(Texture);
                        Brush.DrawAs = ESlateBrushDrawType::Image;
                        FSlateDrawElement::MakeBox(OutDrawElements, ++PaintLayer,
                            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(16.0f)), FSlateLayoutTransform(FVector2f(RegionOrigin + FVector2D(12.0f, RowY)))),
                            &Brush, ESlateDrawEffect::None);
                    }
                }
                DrawRegionLine(RegionLines[Index], RowY, 11,
                    RegionHeadingRows.Contains(Index) ? EmpireColor : RegionObjectColors.FindRef(Index, FLinearColor::White));
            }
        }
        return PaintLayer;
    };
    auto DrawBody = [&](const OrbitalBody* Body, const FVector2D& Center, float Diameter,
        int32& Layer, bool bMoon)
    {
        if (PlanetsRenderedIn3D.Contains(ANSI_TO_TCHAR(Body->GetName()))) return;
        const FSlateBrush* Brush = MissionBodyPreview ? MissionBodyPreview->FindBrush(Body) : nullptr;
        FSlateBrush Fallback;
        if (!Brush)
        {
            if (MissionBodyPreview && bMoon) return;
            UTexture2D* Texture = bMoon ? GetMoonTexture(Body) : GetPlanetTexture(Body);
            if (!Texture) return;
            Fallback.DrawAs = ESlateBrushDrawType::Image;
            Fallback.SetResourceObject(Texture);
            Brush = &Fallback;
        }

        // The capture has a small transparent border to keep the limb clear of its edges.
        const float Size = Brush == &Fallback ? Diameter : Diameter * 1.08f;
        FSlateDrawElement::MakeBox(OutDrawElements, ++Layer,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(Size)), FSlateLayoutTransform(FVector2f(Center - FVector2D(Size * 0.5f)))),
            Brush, ESlateDrawEffect::None, FLinearColor::White);
    };
    if (MissionBodyPreview)
    {
        const FVector2D Size = AllottedGeometry.GetLocalSize();
        FSlateDrawElement::MakeBox(OutDrawElements, ++LayerId,
            AllottedGeometry.ToPaintGeometry(), FCoreStyle::Get().GetBrush("WhiteBrush"),
            ESlateDrawEffect::None, FLinearColor(0.008f, 0.018f, 0.032f));

        TArray<FProjectedMapBody> Bodies;
        TArray<TArray<FVector2D>> Orbits;
        BuildMissionProjection(Size, Bodies, &Orbits);
        ++LayerId;
        for (const TArray<FVector2D>& Orbit : Orbits)
            FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(),
                Orbit, ESlateDrawEffect::None, FLinearColor(0.20f, 0.52f, 0.67f, 0.58f), true, 1.0f);

        Bodies.Sort([](const FProjectedMapBody& A, const FProjectedMapBody& B)
        {
            return A.Depth > B.Depth;
        });
        for (const FProjectedMapBody& Item : Bodies)
        {
            const FVector2D Extent(Item.Diameter * 0.5);
            if (Item.Center.X + Extent.X < 0 || Item.Center.X - Extent.X > Size.X ||
                Item.Center.Y + Extent.Y < 0 || Item.Center.Y - Extent.Y > Size.Y)
                continue;

            if (Item.Body == CachedPrimaryStarBody)
            {
                if (UTexture2D* Texture = GetStarTextureForClass(ToUISpectralClass(Item.Body)))
                {
                    FSlateBrush Brush;
                    Brush.DrawAs = ESlateBrushDrawType::Image;
                    Brush.SetResourceObject(Texture);
                    FSlateDrawElement::MakeBox(OutDrawElements, ++LayerId,
                        AllottedGeometry.ToPaintGeometry(FVector2f(Extent * 2), FSlateLayoutTransform(FVector2f(Item.Center - Extent))),
                        &Brush, ESlateDrawEffect::None, ComputeStarTint(Item.Body));
                }
            }
            else
            {
                DrawBody(Item.Body, Item.Center, Item.Diameter, LayerId,
                    Item.Body->GetType() == Orbital::MOON);
            }

            if (Item.Body->GetType() != Orbital::MOON || FocusedPlanet || FocusedMoon)
                FSlateDrawElement::MakeText(OutDrawElements, ++LayerId,
                    AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(150, 20)), FSlateLayoutTransform(FVector2f(Item.Center + FVector2D(-Extent.X, Extent.Y + 7)))), FString(UTF8_TO_TCHAR(Item.Body->GetName())),
                    FCoreStyle::GetDefaultFontStyle("Regular", 11), ESlateDrawEffect::None,
                    FLinearColor(0.65f, 0.88f, 0.96f));
        }

        FSlateDrawElement::MakeText(OutDrawElements, ++LayerId,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(430, 20)), FSlateLayoutTransform(FVector2f(FVector2D(16, 13)))),
            FString(TEXT("DRAG TO ORBIT   /   RMB PAN   /   WHEEL ZOOM   /   CLICK TO FOCUS")),
            FCoreStyle::GetDefaultFontStyle("Regular", 10), ESlateDrawEffect::None,
            FLinearColor(0.41f, 0.68f, 0.78f));
        return DrawBodyInfo(LayerId);
    }

    if (FocusedMoon)
    {
        const FVector2D Center = AllottedGeometry.GetLocalSize() * 0.5f + PanOffset;
        const float Diameter = 96.0f * ZoomScale;
        const FString Name = ANSI_TO_TCHAR(FocusedMoon->GetName());
        DrawBody(FocusedMoon, Center, Diameter, LayerId, true);
        FSlateDrawElement::MakeText(OutDrawElements, ++LayerId,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(240.0f, 24.0f)), FSlateLayoutTransform(FVector2f(Center + FVector2D(-Diameter * 0.5f, Diameter * 0.5f + 10.0f)))),
            Name, FCoreStyle::GetDefaultFontStyle("Regular", 12),
            ESlateDrawEffect::None, EmpireColor);
        return DrawBodyInfo(LayerId);
    }
    const FVector2D PanelSize = AllottedGeometry.GetLocalSize();

    const float TopPadding = 40.0f;
    const float BottomPadding = 120.0f;

    const FVector2D ExtendedPanelSize(
        PanelSize.X,
        PanelSize.Y + TopPadding + BottomPadding);

    const FVector2D SystemCenter(
        (PanelSize.X * 0.5f) + PanOffset.X,
        (((ExtendedPanelSize.Y * 0.5f) - TopPadding) - 10.0f) + PanOffset.Y);

    const float StarSize = GetZoomedValue(ComputeStarDrawSize(CachedPrimaryStarBody));
    const float RingSize = GetZoomedValue(ComputeRingDrawSize(CachedPrimaryStarBody));

    UTexture2D* StarTexture = GetStarTextureForClass(ToUISpectralClass(CachedPrimaryStarBody));

    const FLinearColor StarTint = ComputeStarTint(CachedPrimaryStarBody);
    const FLinearColor IFFRingTint = ComputeSystemIFFRingTint(CachedRuntimeSystem);

    int32 PaintLayer = LayerId;

    float MaxOrbitInSystem = 0.0f;
    for (OrbitalBody* PlanetBody : CachedPlanetBodies)
    {
        if (PlanetBody)
        {
            MaxOrbitInSystem = FMath::Max(MaxOrbitInSystem, static_cast<float>(PlanetBody->Orbit()));
        }
    }

    const float MaxDrawOrbitRadius =
        GetZoomedValue(ComputeMaxDrawOrbitRadius(ExtendedPanelSize, StarSize));

    for (OrbitalBody* PlanetBody : CachedPlanetBodies)
    {
        if (!PlanetBody || (FocusedPlanet && PlanetBody != FocusedPlanet))
        {
            continue;
        }

        const float OrbitRadius = ComputePlanetOrbitRadius(
            PlanetBody,
            MaxOrbitInSystem,
            MaxDrawOrbitRadius);

        const float OrbitVerticalScale = ComputeOrbitVerticalScale(PlanetBody);
        const float OrbitTiltRadians = ComputeOrbitTiltRadians(PlanetBody);

        if (!FocusedPlanet)
        DrawOrbitEllipseLines(
            OutDrawElements,
            ++PaintLayer,
            AllottedGeometry,
            SystemCenter,
            OrbitRadius,
            OrbitVerticalScale,
            OrbitTiltRadians,
            FLinearColor(0.35f, 0.45f, 0.65f, 0.40f),
            1.0f,
            96);
    }

    if (!FocusedPlanet && IFFRingTexture)
    {
        FSlateBrush IFFRingBrush;
        IFFRingBrush.DrawAs = ESlateBrushDrawType::Image;
        IFFRingBrush.SetResourceObject(IFFRingTexture);
        IFFRingBrush.ImageSize = FVector2D(RingSize, RingSize);

        FSlateDrawElement::MakeBox(
            OutDrawElements,
            ++PaintLayer,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(RingSize, RingSize)), FSlateLayoutTransform(FVector2f(FVector2D(SystemCenter.X - RingSize * 0.5f, SystemCenter.Y - RingSize * 0.5f)))),
            &IFFRingBrush,
            ESlateDrawEffect::None,
            IFFRingTint);
    }

    if (!FocusedPlanet && bDrawPrimaryStar2D && StarTexture)
    {
        FSlateBrush StarBrush;
        StarBrush.DrawAs = ESlateBrushDrawType::Image;
        StarBrush.SetResourceObject(StarTexture);
        StarBrush.ImageSize = FVector2D(StarSize, StarSize);

        FSlateDrawElement::MakeBox(
            OutDrawElements,
            ++PaintLayer,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(StarSize, StarSize)), FSlateLayoutTransform(FVector2f(FVector2D(SystemCenter.X - StarSize * 0.5f, SystemCenter.Y - StarSize * 0.5f)))),
            &StarBrush,
            ESlateDrawEffect::None,
            StarTint);
    }

    for (int32 PlanetIndex = 0; PlanetIndex < CachedPlanetBodies.Num(); ++PlanetIndex)
    {
        OrbitalBody* PlanetBody = CachedPlanetBodies[PlanetIndex];
        if (!PlanetBody || (FocusedPlanet && PlanetBody != FocusedPlanet))
        {
            continue;
        }

        const float OrbitRadius = ComputePlanetOrbitRadius(
            PlanetBody,
            MaxOrbitInSystem,
            MaxDrawOrbitRadius);

        const float OrbitTiltRadians = ComputeOrbitTiltRadians(PlanetBody);
        const float OrbitVerticalScale = ComputeOrbitVerticalScale(PlanetBody);
        const float PlanetAngleRadians = ComputePlanetAngleRadians(PlanetBody, PlanetIndex);
        const float PlanetDrawSize = FocusedPlanet
            ? FMath::Max(64.0f, GetZoomedValue(FMath::Max(64.0f, ComputePlanetDrawSize(PlanetBody))))
            : GetZoomedValue(ComputePlanetDrawSize(PlanetBody));

        const FVector2D PlanetCenter = FocusedPlanet ? PanelSize * 0.5f + PanOffset : ComputeOrbitPosition(
            SystemCenter,
            OrbitRadius,
            PlanetAngleRadians,
            OrbitTiltRadians,
            OrbitVerticalScale);

        {
            FSlateDrawElement::MakeText(
                OutDrawElements,
                ++PaintLayer,
                AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(240.0f, 24.0f)), FSlateLayoutTransform(FVector2f(FVector2D(PlanetCenter.X - PlanetDrawSize * 0.5f,
                        PlanetCenter.Y + PlanetDrawSize * 0.5f + 10.0f)))),
                ANSI_TO_TCHAR(PlanetBody->GetName()),
                FCoreStyle::GetDefaultFontStyle("Regular", 12),
                ESlateDrawEffect::None,
                EmpireColor);
        }
        if (BodyHasRing(PlanetBody))
        {
            const float PlanetRingRadiusX = PlanetDrawSize * 0.58f;
            const float PlanetRingRadiusY = PlanetDrawSize * 0.58f;

            DrawPlanetRingEllipseLines(
                OutDrawElements,
                ++PaintLayer,
                AllottedGeometry,
                PlanetCenter,
                PlanetRingRadiusX,
                PlanetRingRadiusY,
                FLinearColor(0.56f, 0.56f, 0.56f, 0.90f),
                0.9f,
                1.0f,
                72);

            PaintLayer += 1;
        }

        DrawBody(PlanetBody, PlanetCenter, PlanetDrawSize, PaintLayer, false);

        bool bHighlightMoonOrbitsForThisPlanet = false;
        const FString CleanPlanetName = ANSI_TO_TCHAR(PlanetBody->GetName());

        if (!SelectedBodyName.IsEmpty())
        {
            if (CleanPlanetName.Equals(SelectedBodyName, ESearchCase::IgnoreCase))
            {
                bHighlightMoonOrbitsForThisPlanet = true;
            }
            else
            {
                ListIter<OrbitalBody> MoonCheckIter = PlanetBody->Satellites();
                while (++MoonCheckIter)
                {
                    OrbitalBody* MoonBody = MoonCheckIter.value();
                    if (!MoonBody)
                    {
                        continue;
                    }

                    const FString MoonName = ANSI_TO_TCHAR(MoonBody->GetName());
                    if (MoonName.Equals(SelectedBodyName, ESearchCase::IgnoreCase))
                    {
                        bHighlightMoonOrbitsForThisPlanet = true;
                        break;
                    }
                }
            }
        }

        const FLinearColor MoonOrbitColor = bHighlightMoonOrbitsForThisPlanet
            ? FLinearColor(0.75f, 0.85f, 1.0f, 0.40f)
            : FLinearColor(0.55f, 0.55f, 0.60f, 0.12f);

        const float MoonOrbitThickness = bHighlightMoonOrbitsForThisPlanet ? 1.1f : 0.5f;

        float MaxMoonOrbitForPlanet = 0.0f;
        ListIter<OrbitalBody> MoonOrbitIter = PlanetBody->Satellites();
        while (++MoonOrbitIter)
        {
            OrbitalBody* MoonBody = MoonOrbitIter.value();
            if (MoonBody)
            {
                MaxMoonOrbitForPlanet = FMath::Max(
                    MaxMoonOrbitForPlanet,
                    static_cast<float>(MoonBody->Orbit()));
            }
        }

        int32 MoonIndex = 0;
        ListIter<OrbitalBody> MoonIter = PlanetBody->Satellites();
        while (++MoonIter)
        {
            OrbitalBody* MoonBody = MoonIter.value();
            if (!MoonBody)
            {
                continue;
            }

            const float MoonOrbitRadius = ComputeMoonOrbitRadius(
                MoonBody,
                MaxMoonOrbitForPlanet,
                PlanetDrawSize);

            const float MoonAngleRadians = ComputeMoonAngleRadians(
                MoonBody,
                MoonIndex++);

            const float MoonDrawSize = GetZoomedValue(ComputeMoonDrawSize(MoonBody));

            TArray<FVector2D> MoonOrbitPoints;
            MoonOrbitPoints.Reserve(49);

            for (int32 SegmentIndex = 0; SegmentIndex <= 48; ++SegmentIndex)
            {
                const float Angle = (2.0f * PI * SegmentIndex) / 48.0f;
                const float OffsetX = FMath::Cos(Angle) * MoonOrbitRadius;
                const float OffsetY = FMath::Sin(Angle) * MoonOrbitRadius;

                MoonOrbitPoints.Add(FVector2D(
                    PlanetCenter.X + OffsetX,
                    PlanetCenter.Y + OffsetY));
            }

            FSlateDrawElement::MakeLines(
                OutDrawElements,
                ++PaintLayer,
                AllottedGeometry.ToPaintGeometry(),
                MoonOrbitPoints,
                ESlateDrawEffect::None,
                MoonOrbitColor,
                true,
                MoonOrbitThickness);

            const FVector2D MoonCenter(
                PlanetCenter.X + FMath::Cos(MoonAngleRadians) * MoonOrbitRadius,
                PlanetCenter.Y + FMath::Sin(MoonAngleRadians) * MoonOrbitRadius);

            if (FocusedPlanet)
            {
                FSlateDrawElement::MakeText(
                    OutDrawElements, ++PaintLayer,
                    AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(180.0f, 20.0f)), FSlateLayoutTransform(FVector2f(MoonCenter + FVector2D(MoonDrawSize * 0.5f + 5.0f, -6.0f)))),
                    ANSI_TO_TCHAR(MoonBody->GetName()),
                    FCoreStyle::GetDefaultFontStyle("Regular", 11),
                    ESlateDrawEffect::None, EmpireColor);
            }
            DrawBody(MoonBody, MoonCenter, MoonDrawSize, PaintLayer, true);
        }
    }

    if (!FocusedPlanet && !SelectedBodyName.IsEmpty())
    {
        FVector2D SelectedCenter = FVector2D::ZeroVector;
        float SelectedDrawSize = 0.0f;

        if (FindBodyScreenPositionByName(
            SelectedBodyName,
            AllottedGeometry,
            SelectedCenter,
            SelectedDrawSize))
        {
            const float MarkerSize = SelectedDrawSize + 10.0f;

            FSlateDrawElement::MakeLines(
                OutDrawElements,
                ++PaintLayer,
                AllottedGeometry.ToPaintGeometry(),
                {
                    FVector2D(SelectedCenter.X - MarkerSize, SelectedCenter.Y),
                    FVector2D(SelectedCenter.X - (SelectedDrawSize * 0.5f) - 2.0f, SelectedCenter.Y)
                },
                ESlateDrawEffect::None,
                FLinearColor(0.25f, 1.0f, 1.0f, 1.0f),
                true,
                1.5f);

            FSlateDrawElement::MakeLines(
                OutDrawElements,
                ++PaintLayer,
                AllottedGeometry.ToPaintGeometry(),
                {
                    FVector2D(SelectedCenter.X + MarkerSize, SelectedCenter.Y),
                    FVector2D(SelectedCenter.X + (SelectedDrawSize * 0.5f) + 2.0f, SelectedCenter.Y)
                },
                ESlateDrawEffect::None,
                FLinearColor(0.25f, 1.0f, 1.0f, 1.0f),
                true,
                1.5f);

            FSlateDrawElement::MakeLines(
                OutDrawElements,
                ++PaintLayer,
                AllottedGeometry.ToPaintGeometry(),
                {
                    FVector2D(SelectedCenter.X, SelectedCenter.Y - MarkerSize),
                    FVector2D(SelectedCenter.X, SelectedCenter.Y - (SelectedDrawSize * 0.5f) - 2.0f)
                },
                ESlateDrawEffect::None,
                FLinearColor(0.25f, 1.0f, 1.0f, 1.0f),
                true,
                1.5f);

            FSlateDrawElement::MakeLines(
                OutDrawElements,
                ++PaintLayer,
                AllottedGeometry.ToPaintGeometry(),
                {
                    FVector2D(SelectedCenter.X, SelectedCenter.Y + MarkerSize),
                    FVector2D(SelectedCenter.X, SelectedCenter.Y + (SelectedDrawSize * 0.5f) + 2.0f)
                },
                ESlateDrawEffect::None,
                FLinearColor(0.25f, 1.0f, 1.0f, 1.0f),
                true,
                1.5f);

            const FString LabelText =
                FString::Printf(TEXT("SELECTED: %s"), *SelectedBodyName.ToUpper());

            FSlateDrawElement::MakeText(
                OutDrawElements,
                ++PaintLayer,
                AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(420.0f, 20.0f)), FSlateLayoutTransform(FVector2f(FVector2D(16.0f, PanelSize.Y - 28.0f)))),
                LabelText,
                FCoreStyle::GetDefaultFontStyle("Regular", 12),
                ESlateDrawEffect::None,
                FLinearColor(0.9f, 0.95f, 1.0f, 1.0f));
        }
    }

    if (!FocusedPlanet)
    FSlateDrawElement::MakeText(
        OutDrawElements,
        ++PaintLayer,
        AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(200.0f, 20.0f)), FSlateLayoutTransform(FVector2f(FVector2D(SystemCenter.X - 100.0f, SystemCenter.Y + StarSize * 0.5f + 22.0f)))),
        ANSI_TO_TCHAR(CachedPrimaryStarBody->GetName()),
        FCoreStyle::GetDefaultFontStyle("Regular", 11),
        ESlateDrawEffect::None,
        EmpireColor);

    return DrawBodyInfo(PaintLayer);
}

void USystemMapPanel::SetSelectedBodyName(const FString& InName)
{
    SelectedBodyName = InName.TrimStartAndEnd();

    // optional auto-focus hook (legacy style)
    if (!SelectedBodyName.IsEmpty())
    {
        CenterOnBodyByName(SelectedBodyName);
    }

    Invalidate(EInvalidateWidget::Paint);
}

bool USystemMapPanel::FindBodyScreenPositionByName(
    const FString& InBodyName,
    const FGeometry& AllottedGeometry,
    FVector2D& OutScreenPosition,
    float& OutDrawSize) const
{
    OutScreenPosition = FVector2D::ZeroVector;
    OutDrawSize = 0.0f;

    if (!bValidSystem || !CachedRuntimeSystem || !CachedPrimaryStarBody || InBodyName.IsEmpty())
    {
        return false;
    }

    if (MissionBodyPreview)
    {
        TArray<FProjectedMapBody> Bodies;
        BuildMissionProjection(AllottedGeometry.GetLocalSize(), Bodies);
        for (const FProjectedMapBody& Item : Bodies)
        {
            if (!InBodyName.Equals(UTF8_TO_TCHAR(Item.Body->GetName()), ESearchCase::IgnoreCase)) continue;
            OutScreenPosition = Item.Center;
            OutDrawSize = Item.Diameter;
            return true;
        }
        return false;
    }

    if (FocusedMoon)
    {
        if (!InBodyName.Equals(ANSI_TO_TCHAR(FocusedMoon->GetName()), ESearchCase::IgnoreCase))
            return false;
        OutScreenPosition = AllottedGeometry.GetLocalSize() * 0.5f + PanOffset;
        OutDrawSize = 96.0f * ZoomScale;
        return true;
    }
    const FVector2D PanelSize = AllottedGeometry.GetLocalSize();

    const float TopPadding = 40.0f;
    const float BottomPadding = 120.0f;

    const FVector2D ExtendedPanelSize(
        PanelSize.X,
        PanelSize.Y + TopPadding + BottomPadding);

    const FVector2D SystemCenter(
        (PanelSize.X * 0.5f) + PanOffset.X,
        (((ExtendedPanelSize.Y * 0.5f) - TopPadding) - 10.0f) + PanOffset.Y);

    float MaxOrbitInSystem = 0.0f;
    for (OrbitalBody* PlanetBody : CachedPlanetBodies)
    {
        if (PlanetBody)
        {
            MaxOrbitInSystem = FMath::Max(MaxOrbitInSystem, static_cast<float>(PlanetBody->Orbit()));
        }
    }

    const float StarSize = GetZoomedValue(ComputeStarDrawSize(CachedPrimaryStarBody));
    const float MaxDrawOrbitRadius =
        GetZoomedValue(ComputeMaxDrawOrbitRadius(ExtendedPanelSize, StarSize));

    for (int32 PlanetIndex = 0; PlanetIndex < CachedPlanetBodies.Num(); ++PlanetIndex)
    {
        OrbitalBody* PlanetBody = CachedPlanetBodies[PlanetIndex];
        if (!PlanetBody || (FocusedPlanet && PlanetBody != FocusedPlanet))
        {
            continue;
        }

        const float OrbitRadius = ComputePlanetOrbitRadius(
            PlanetBody,
            MaxOrbitInSystem,
            MaxDrawOrbitRadius);

        const float OrbitTiltRadians = ComputeOrbitTiltRadians(PlanetBody);
        const float OrbitVerticalScale = ComputeOrbitVerticalScale(PlanetBody);
        const float PlanetAngleRadians = ComputePlanetAngleRadians(PlanetBody, PlanetIndex);
        const float PlanetDrawSize = FocusedPlanet
            ? FMath::Max(64.0f, GetZoomedValue(FMath::Max(64.0f, ComputePlanetDrawSize(PlanetBody))))
            : GetZoomedValue(ComputePlanetDrawSize(PlanetBody));

        const FVector2D PlanetCenter = FocusedPlanet ? PanelSize * 0.5f + PanOffset : ComputeOrbitPosition(
            SystemCenter,
            OrbitRadius,
            PlanetAngleRadians,
            OrbitTiltRadians,
            OrbitVerticalScale);

        const FString PlanetName = ANSI_TO_TCHAR(PlanetBody->GetName());

        if (PlanetName.Equals(InBodyName, ESearchCase::IgnoreCase))
        {
            OutScreenPosition = PlanetCenter;
            OutDrawSize = PlanetDrawSize;
            return true;
        }

        float MaxMoonOrbitForPlanet = 0.0f;
        ListIter<OrbitalBody> MoonOrbitIter = PlanetBody->Satellites();
        while (++MoonOrbitIter)
        {
            OrbitalBody* MoonBody = MoonOrbitIter.value();
            if (MoonBody)
            {
                MaxMoonOrbitForPlanet = FMath::Max(
                    MaxMoonOrbitForPlanet,
                    static_cast<float>(MoonBody->Orbit()));
            }
        }

        int32 MoonIndex = 0;
        ListIter<OrbitalBody> MoonIter = PlanetBody->Satellites();
        while (++MoonIter)
        {
            OrbitalBody* MoonBody = MoonIter.value();
            if (!MoonBody)
            {
                continue;
            }

            const float MoonOrbitRadius = ComputeMoonOrbitRadius(
                MoonBody,
                MaxMoonOrbitForPlanet,
                PlanetDrawSize);

            const float MoonAngleRadians = ComputeMoonAngleRadians(MoonBody, MoonIndex++);
            const float MoonDrawSize = GetZoomedValue(ComputeMoonDrawSize(MoonBody));

            const FVector2D MoonCenter(
                PlanetCenter.X + FMath::Cos(MoonAngleRadians) * MoonOrbitRadius,
                PlanetCenter.Y + FMath::Sin(MoonAngleRadians) * MoonOrbitRadius);

            const FString MoonName = ANSI_TO_TCHAR(MoonBody->GetName());

            if (MoonName.Equals(InBodyName, ESearchCase::IgnoreCase))
            {
                OutScreenPosition = MoonCenter;
                OutDrawSize = MoonDrawSize;
                return true;
            }
        }
    }

    return false;
}

float USystemMapPanel::GetFocusZoomForBody(const OrbitalBody* Body) const
{
    if (!Body)
    {
        return 1.0f;
    }

    switch (Body->GetType())
    {
    case Orbital::STAR:
        return 1.0f;

    case Orbital::PLANET:
        return FMath::Max(ZoomScale, FocusMinPlanetZoom);

    case Orbital::MOON:
        return FMath::Max(ZoomScale, FocusMinMoonZoom);

    default:
        return ZoomScale;
    }
}
