
#include "ShipMFDPreview.h"
#include "WaypointActor.h"
#include "ProceduralMeshComponent.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ShipBriefingPreview.h"
#include "GameStructs_System.h"
#include "PreviewScene.h"
#include "Engine/World.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "RHI.h"
#include "HAL/PlatformTime.h"

FShipMFDPreview::FShipMFDPreview(bool bInPlayerPanel):bPlayerPanel(bInPlayerPanel){}
FShipMFDPreview::~FShipMFDPreview(){Clear();}
void FShipMFDPreview::Clear()
{
    if(Capture.IsValid())Capture->Destroy();
    if(Visual.IsValid())Visual->Destroy();
    Capture.Reset();Visual.Reset();Brush.SetResourceObject(nullptr);
    Material.Reset();Target.Reset();Scene.Reset();Key.Empty();bHasLiveView=false;
    StaticWarmupCaptures = 0;
    NextStaticCaptureAt = 0.0;
    NextLiveCaptureAt = 0.0;
}
void FShipMFDPreview::RefreshStaticCapture()
{
    // The player's preview has a fixed view and HUD tint. Refresh briefly
    // during streaming, then reuse the render target until the design changes.
    const double Now = FPlatformTime::Seconds();
    const bool bCaptureDue = StaticWarmupCaptures > 0 && Now >= NextStaticCaptureAt;
    if(!GUsingNullRHI && Capture.IsValid() && !bHasLiveView && bCaptureDue)
    {
        Scene->GetWorld()->SendAllEndOfFrameUpdates();
        Capture->GetCaptureComponent2D()->CaptureScene();
        --StaticWarmupCaptures;
        NextStaticCaptureAt = Now + 1.0;
    }
}

bool FShipMFDPreview::SetDesign(const FShipDesign* Design)
{
    if(!Design){Clear();return false;}
    const FString NextKey=Design->ShipName+Design->Mesh.ToSoftObjectPath().ToString();
    if(Key==NextKey && IsReady())
    {
        RefreshStaticCapture();
        return true;
    }
    Clear();
    TArray<FBriefingShipPreviewPart> Parts;
    if(!BriefingShipPreview::ResolveParts(*Design,Parts,{},&ModelToPreview))return false;
    DesignScale=FMath::Abs(Design->Scale)>SMALL_NUMBER?Design->Scale:1.0;
    Scene=MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues().SetEditor(false)
        .SetCreatePhysicsScene(false).SetLightBrightness(4.f).SetSkyBrightness(0.f));
    UWorld* World=Scene->GetWorld();
    Visual=BriefingShipPreview::CreateVisual(World,Parts);
    if(!Visual.IsValid()){Clear();return false;}
    return BeginCapture(NextKey, BriefingShipPreview::CalculateBounds(Parts));
}

bool FShipMFDPreview::SetStation(const AActor& Station)
{
    const FString NextKey = TEXT("Station:") + Station.GetClass()->GetPathName() + TEXT("/") + Station.GetName();
    if (Key == NextKey && IsReady())
    {
        RefreshStaticCapture();
        return true;
    }

    TInlineComponentArray<UStaticMeshComponent*> Components(&Station);
    TArray<FBriefingShipPreviewPart> Parts;
    for (const UStaticMeshComponent* Source : Components)
    {
        if (!Source || !Source->IsVisible() || Source->bHiddenInGame || !Source->GetStaticMesh()) continue;
        auto& Part = Parts.AddDefaulted_GetRef();
        Part.Mesh = Source->GetStaticMesh();
        Part.Transform = Source->GetComponentTransform().GetRelativeTransform(Station.GetActorTransform());
        Part.Materials = Source->GetMaterials();
    }

    const FBox Bounds = BriefingShipPreview::CalculateBounds(Parts);
    const double Radius = Bounds.IsValid ? Bounds.GetExtent().Size() : 0.0;
    if (!FMath::IsFinite(Radius) || Radius <= UE_SMALL_NUMBER) return false;
    const double Scale = 100.0 / Radius;
    for (FBriefingShipPreviewPart& Part : Parts)
    {
        Part.Transform.SetTranslation((Part.Transform.GetTranslation() - Bounds.GetCenter()) * Scale);
        Part.Transform.MultiplyScale3D(FVector(Scale));
    }

    Clear();
    Scene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues().SetEditor(false)
        .SetCreatePhysicsScene(false).SetLightBrightness(4.f).SetSkyBrightness(0.f));
    Visual = BriefingShipPreview::CreateVisual(Scene->GetWorld(), Parts);
    if (!Visual.IsValid()) { Clear(); return false; }
    return BeginCapture(NextKey, BriefingShipPreview::CalculateBounds(Parts));
}

bool FShipMFDPreview::SetAsteroid(const UStaticMeshComponent* Source)
{
    UStaticMesh* Mesh = Source ? Source->GetStaticMesh() : nullptr;
    if (!Mesh) { Clear(); return false; }

    const FString NextKey = TEXT("Asteroid:") + Mesh->GetPathName();
    if (Key == NextKey && IsReady()) return true;

    Clear();
    const FBoxSphereBounds Bounds = Mesh->GetBounds();
    if (Bounds.SphereRadius <= UE_DOUBLE_SMALL_NUMBER) return false;

    TArray<FBriefingShipPreviewPart> Parts;
    auto& Part = Parts.AddDefaulted_GetRef();
    Part.Mesh = Mesh;
    for (int32 Slot = 0; Slot < Source->GetNumMaterials(); ++Slot)
        Part.Materials.Add(Source->GetMaterial(Slot));
    const double Scale = 75.0 / Bounds.SphereRadius;
    Part.Transform = FTransform(FQuat::Identity, -Bounds.Origin * Scale, FVector(Scale));

    Scene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues().SetEditor(false)
        .SetCreatePhysicsScene(false).SetLightBrightness(4.f).SetSkyBrightness(0.f));
    Visual = BriefingShipPreview::CreateVisual(Scene->GetWorld(), Parts);
    if (!Visual.IsValid()) { Clear(); return false; }
    return BeginCapture(NextKey, BriefingShipPreview::CalculateBounds(Parts));
}

bool FShipMFDPreview::SetWaypoint(const FRotator& MarkerRotation)
{
    const FString WaypointKey(TEXT("SSW_WaypointMarker"));
    if (Key == WaypointKey && IsReady())
    {
        const double Now=FPlatformTime::Seconds();
        if (Now>=NextStaticCaptureAt)
        {
            if (auto* Marker=Cast<AWaypointActor>(Visual.Get()); Marker && Marker->WaypointMarker)
            {
                Marker->WaypointMarker->SetRelativeRotation(MarkerRotation);
                Marker->RefreshAppearance(true);
            }
            StaticWarmupCaptures=1;
            RefreshStaticCapture();
            NextStaticCaptureAt=Now+1.0/30.0;
        }
        return true;
    }

    Clear();
    Scene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues().SetEditor(false)
        .SetCreatePhysicsScene(false).SetLightBrightness(4.f).SetSkyBrightness(0.f));
    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_Transient;
    auto* Marker = Scene->GetWorld()->SpawnActor<AWaypointActor>(Params);
    if (!Marker) { Clear(); return false; }

    Marker->SetActorTickEnabled(false);
    Marker->WaypointMarker->SetRelativeRotation(MarkerRotation);
    Marker->bNextWaypoint = true;
    Marker->RefreshAppearance(true);
    Visual = Marker;
    const FVector Extent(Marker->MarkerWidth * 0.5, Marker->MarkerWidth * 0.5, Marker->MarkerHeight * 0.5);
    if (!BeginCapture(WaypointKey, FBox(-Extent, Extent), true))
        return false;
    NextStaticCaptureAt = 0.0;
    return true;
}

bool FShipMFDPreview::BeginCapture(const FString& NextKey, const FBox& Bounds, bool bObliqueView)
{
    UWorld* World = Scene->GetWorld();
    Target.Reset(NewObject<UTextureRenderTarget2D>(GetTransientPackage(),NAME_None,RF_Transient));
    Target->RenderTargetFormat=RTF_RGBA16f;
    Target->ClearColor=bPlayerPanel ? FLinearColor(0,0,0,1) : FLinearColor::Black;
    Target->InitAutoFormat(bPlayerPanel ? 512 : 256,256);
    Target->UpdateResourceImmediate(true);
    FActorSpawnParameters Params;Params.ObjectFlags|=RF_Transient;
    Capture=World->SpawnActor<ASceneCapture2D>(Params);
    if(!Capture.IsValid()){Clear();return false;}
    const bool bOverhead = bPlayerPanel && !bObliqueView;
    const FVector CameraLocation = bOverhead ? FVector(0.f, 0.f, 400.f) : FVector(-290.f, -290.f, 170.f);
    Capture->SetActorLocationAndRotation(CameraLocation, bOverhead ? FRotator(-90, 90, 0) : (-CameraLocation).Rotation());
    USceneCaptureComponent2D* Component=Capture->GetCaptureComponent2D();
    Component->TextureTarget=Target.Get();Component->FOVAngle=40.f;
    Component->CaptureSource=SCS_SceneColorHDR;
    if (Visual->IsA<AWaypointActor>())
    {
        // The isolated preview contains only the emissive procedural cross.
        // Keep its live rotation, pulse and alpha, without world lighting passes.
        Component->ShowFlags.SetDynamicShadows(false);
        Component->ShowFlags.SetLumenGlobalIllumination(false);
        Component->ShowFlags.SetLumenReflections(false);
        Component->ShowFlags.SetAtmosphere(false);
        Component->ShowFlags.SetVolumetricFog(false);
        Component->ShowFlags.SetNaniteMeshes(false);
    }
    if (bPlayerPanel)
    {
        // Fit the projected hull bounds to the entire 2:1 player image area.
        // Orthographic framing avoids perspective-dependent cropping.
        const FQuat View=Capture->GetActorQuat();
        FVector2D Min(DBL_MAX,DBL_MAX),Max(-DBL_MAX,-DBL_MAX);
        for(int32 Corner=0;Corner<8;++Corner)
        {
            const FVector V=Bounds.GetCenter()+Bounds.GetExtent()*FVector((Corner&1)?1:-1,(Corner&2)?1:-1,(Corner&4)?1:-1);
            const FVector2D Projected(FVector::DotProduct(V,View.GetAxisY()),FVector::DotProduct(V,View.GetAxisZ()));
            Min.X=FMath::Min(Min.X,Projected.X);Min.Y=FMath::Min(Min.Y,Projected.Y);
            Max.X=FMath::Max(Max.X,Projected.X);Max.Y=FMath::Max(Max.Y,Projected.Y);
        }
        const FVector2D Extent=Max-Min;
        Component->ProjectionType=ECameraProjectionMode::Orthographic;
        Component->OrthoWidth=FMath::Max(Extent.X,Extent.Y*2.0)*1.08;
    }
    Component->bCaptureEveryFrame=false;Component->bCaptureOnMovement=false;
    World->UpdateWorldComponents(false,false);
    World->SendAllEndOfFrameUpdates();
    if(!GUsingNullRHI)Component->CaptureScene();
    UMaterialInterface* Base=LoadObject<UMaterialInterface>(nullptr,bPlayerPanel ? TEXT("/Game/UI/Materials/M_UIPlayerShipMFD.M_UIPlayerShipMFD") : TEXT("/Game/UI/Materials/M_UIShipMFD.M_UIShipMFD"));
    if(!Base){Clear();return false;}
    Material.Reset(UMaterialInstanceDynamic::Create(Base,GetTransientPackage()));
    Material->SetTextureParameterValue(TEXT("ShipTexture"),Target.Get());
    Brush.SetResourceObject(Material.Get());Brush.ImageSize=FVector2D(bPlayerPanel ? 512 : 256,256);
    Brush.DrawAs=ESlateBrushDrawType::Image;Key=NextKey;
    StaticWarmupCaptures = 5;
    NextStaticCaptureAt = FPlatformTime::Seconds() + 1.0;
    return true;
}

void FShipMFDPreview::SetView(const FQuat& TargetRotation,const FVector& ToObserver,const FVector& ObserverUp)
{
    if(!IsReady() || !Capture.IsValid() || TargetRotation.ContainsNaN() || ToObserver.ContainsNaN() || ToObserver.IsNearlyZero())return;
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_TargetMFD);
    const double Now = FPlatformTime::Seconds();
    const FQuat Rotation = TargetRotation.GetNormalized();
    if (bHasLiveView && Now < NextLiveCaptureAt) return;
    const FVector Direction = ToObserver.GetSafeNormal();
    const bool bViewChanged = !bHasLiveView || !Rotation.Equals(LastTargetRotation, 0.00001)
        || !Direction.Equals(LastObserverDirection, 0.00001)
        || !ObserverUp.Equals(LastObserverUp, 0.00001);
    if (!bViewChanged && (StaticWarmupCaptures == 0 || Now < NextStaticCaptureAt)) return;
    Visual->SetActorRotation(Rotation);
    bHasLiveView = true;
    LastTargetRotation = Rotation;
    LastObserverDirection = Direction;
    LastObserverUp = ObserverUp;
    NextLiveCaptureAt = Now + 1.0 / 30.0;
    if (StaticWarmupCaptures > 0) --StaticWarmupCaptures;
    NextStaticCaptureAt = Now + 1.0;
    FVector Up=ObserverUp.GetSafeNormal();
    if(Up.IsNearlyZero() || FMath::Abs(FVector::DotProduct(Up,Direction))>0.99)
        Up=FMath::Abs(Direction.Z)<0.99 ? FVector::UpVector : FVector::RightVector;
    const FQuat CameraRotation=FRotationMatrix::MakeFromXZ(-Direction,Up).ToQuat();
    // The preview contains only copied mesh components, never the live ship.
    const FBox Bounds=Visual->GetComponentsBoundingBox(true);
    if(!Bounds.IsValid)return;
    const FVector Center=Bounds.GetCenter();
    double Width=0,Height=0;
    for(int32 Corner=0;Corner<8;++Corner)
    {
        const FVector V=Bounds.GetExtent()*FVector((Corner&1)?1:-1,(Corner&2)?1:-1,(Corner&4)?1:-1);
        Width=FMath::Max(Width,FMath::Abs(FVector::DotProduct(V,CameraRotation.GetAxisY()))*2.0);
        Height=FMath::Max(Height,FMath::Abs(FVector::DotProduct(V,CameraRotation.GetAxisZ()))*2.0);
    }
    Capture->SetActorLocationAndRotation(Center+Direction*400.f,CameraRotation);
    auto* Component=Capture->GetCaptureComponent2D();
    Component->ProjectionType=ECameraProjectionMode::Orthographic;
    Component->OrthoWidth=FMath::Max(Width,Height*2.0)*1.08;
    Scene->GetWorld()->UpdateWorldComponents(false,false);
    Scene->GetWorld()->SendAllEndOfFrameUpdates();
    if(!GUsingNullRHI)Component->CaptureScene();
}

bool FShipMFDPreview::ProjectSystemLocation(const FVector& LegacyMount,FVector2D& UV) const
{
    if(!bPlayerPanel || !Capture.IsValid() || LegacyMount.ContainsNaN()) return false;
    const auto* Camera=Capture->GetCaptureComponent2D();
    if(Camera->ProjectionType!=ECameraProjectionMode::Orthographic || Camera->OrthoWidth<=SMALL_NUMBER)return false;
    const FVector ModelPoint(LegacyMount.Z/DesignScale,LegacyMount.X/DesignScale,LegacyMount.Y/DesignScale);
    const FVector Delta=ModelToPreview.TransformPosition(ModelPoint)-Capture->GetActorLocation();
    const FQuat View=Capture->GetActorQuat();
    UV=FVector2D(.5+FVector::DotProduct(Delta,View.GetAxisY())/Camera->OrthoWidth,
        .5-FVector::DotProduct(Delta,View.GetAxisZ())/(Camera->OrthoWidth*.5));
    return UV.X>=0 && UV.X<=1 && UV.Y>=0 && UV.Y<=1;
}
