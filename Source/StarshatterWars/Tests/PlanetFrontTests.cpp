#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "OrbitalWeather.h"
#include "HyperSurfaceWeather.h"
#include "GameStructs.h"
#include "Engine/DataTable.h"
#include "HyperClimateData.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PreviewScene.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#include "AssetCompilingManager.h"
#endif
#include "TerrainRegion.h"
#include "Terrain.h"
#include "OrbitalBody.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobalFrontTest, "Starshatter.Terrain.GlobalFront",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGlobalFrontTest::RunTest(const FString&)
{
    constexpr double R = 6371000.;
    const auto At = [](FVector P, double Time)
    {
        return PlanetFront::Evaluate(12451, P, 6371000., Time, .7, 18., .21, .5, 100., false);
    };
    // The preview looks down +X in UE. Planet coordinates (x,y,z)
    // become (y,-x,z), so -X in the body frame points screen-right.
    TestTrue(TEXT("East appears right at screen centre"),
        PlanetFront::EastAt(-FVector::RightVector).Equals(-FVector::ForwardVector,1.e-6));
    for (double Hemisphere : {-1.,1.})
    {
        const auto Band=[&](double Degrees)
        {
            return PlanetFront::BandsAt(FMath::DegreesToRadians(Hemisphere*Degrees),0.,0.,.00007);
        };
        TestTrue(TEXT("Trades and polar easterlies blow west, westerlies east"),
            Band(12.).SurfaceEast<0. && Band(45.).SurfaceEast>0. && Band(75.).SurfaceEast<0.);
        TestTrue(TEXT("Subtropical and polar jets are stronger aloft"),
            Band(30.).UpperEast>40. && Band(55.).UpperEast>40. && Band(42.).UpperEast<25.);
        const auto Index=Hemisphere>0. ? 0 : 1;
        const double Time=Index==0 ? (.50-.026)*145800. : .01*124200.;
        const PlanetFront::FSystems Tracks(12451,Time,.00007);
        const auto& Low=Tracks.Lows[Index];
        PlanetFront::FSample Cell;
        PlanetFront::ApplySystems(Cell,Tracks,(Low.Centre+.05*Low.East).GetSafeNormal(),.7);
        TestTrue(TEXT("On the east side, northern lows flow north and southern lows south"),
            Hemisphere*FVector::DotProduct(Cell.WindMps,Low.North)>0.);
    }
    const FVector SamplePoint = FVector(1.,1.,1.).GetSafeNormal();
    FVector Prograde,Retrograde;
    const auto Left = PlanetFront::Upstream(SamplePoint,R,.7,.1,12.,.00007,Prograde);
    const auto Right = PlanetFront::Upstream(SamplePoint,R,.7,.1,12.,-.00007,Retrograde);
    TestTrue(TEXT("Coriolis bends parcel transport"),!Left.Equals(Right,1.e-5) && !Prograde.Equals(Retrograde,.01));
    TestTrue(TEXT("Advection remains on the sphere"),FMath::Abs(Left.Size()-1.)<1.e-9 && !Right.ContainsNaN());
    const FVector A = FVector::ForwardVector;
    const FVector B = PlanetFront::SurfacePoint(A, R, FVector2D(UE_DOUBLE_TWO_PI * R, 0.));
    TestTrue(TEXT("Wrap at the date line"), FMath::IsNearlyEqual(At(A,0.).Strength,At(B,0.).Strength,1.e-9));
    const FVector PoleA = PlanetFront::SurfacePoint(A,R,FVector2D(0.,R*UE_DOUBLE_TWO_PI*.25));
    const FVector PoleB = PlanetFront::SurfacePoint(-A,R,FVector2D(0.,R*UE_DOUBLE_TWO_PI*.25));
    TestTrue(TEXT("Opposite meridians agree at the pole"),FMath::Abs(At(PoleA,0.).Cloud-At(PoleB,0.).Cloud)<1.e-6);
    double Peak = 0., Minimum = 1.;
    int32 Changed = 0;
    bool bBounded = true;
    for (int32 I=0; I<360; ++I)
    {
        const FVector P = PlanetFront::SurfacePoint(A,R,FVector2D(R*UE_DOUBLE_TWO_PI*I/360.,0.));
        const auto Here = At(P,12345.);
        const auto Later = At(P,12345.+86400.);
        Peak = FMath::Max(Peak,Here.Strength);
        Minimum = FMath::Min(Minimum,Here.Strength);
        Changed += Later.State != Here.State;
        bBounded &= Here.Humidity >= 0. && Here.Humidity <= 1. && Here.Cloud >= 0. && Here.Cloud <= 1. &&
            FMath::Abs(FVector::DotProduct(P,Here.WindMps)) < 1.e-6 &&
            Here.Strength == At(P,12345.).Strength;
    }
    TestTrue(TEXT("Same date reproduces bounded fields and tangential wind"),bBounded);
    TestTrue(TEXT("A storm and quiet sectors coexist"),Peak>.62 && Minimum<.1);
    TestTrue(TEXT("Weather moves without a frame tick"),Changed>20);
    // Follow a northern low through birth, peak and dissipation.
    const auto SpiralPeak = [](double Phase)
    {
        const double Seconds=(Phase-.026)*145800.;
        const PlanetFront::FSystems Systems(12451,Seconds,.00007);
        const auto& Low=Systems.Lows[0];
        double PeakRain=0.;
        for (int32 Index=1;Index<=20;++Index)
        {
            const FVector Point=(Low.Centre+Low.East*(Index*.01)).GetSafeNormal();
            PlanetFront::FSample Cell;
            PlanetFront::ApplySystems(Cell,Systems,Point,.7);
            PeakRain=FMath::Max(PeakRain,Cell.Spiral);
        }
        return PeakRain;
    };
    TestTrue(TEXT("A moist cyclone forms, peaks and dissipates"),
        SpiralPeak(.23)<.01 && SpiralPeak(.5)>.85 && SpiralPeak(.81)<.01);
    Weather WeatherModel;
    WeatherModel.ApplyState(Weather::STORM);
    TestTrue(TEXT("Storm affects simulation visibility"),WeatherModel.Visibility()<1. && WeatherModel.Ceiling()>0.);
    WeatherModel.ApplyState(Weather::CLEAR);
    TestEqual(TEXT("Visibility recovers"),WeatherModel.Visibility(),1.);
    const Weather::FForcing Forcing{12451,6371000.,12345.,.00007,.7,18.,.21,A,false};
    const PlanetFront::FSystems Prepared(Forcing.Seed,Forcing.Time,Forcing.Rate);
    const auto Local = Weather::ForecastAt(Forcing,A);
    const auto Orbital = Weather::ForecastAt(Forcing,A,0.,&Prepared);
    TestTrue(TEXT("Raster and observer share the same forecast"), Local.State==Orbital.State &&
        Local.Cloud==Orbital.Cloud && Local.WindMps.Equals(Orbital.WindMps) && Local.UpperWindMps.Equals(Orbital.UpperWindMps));
    PlanetFront::FSample Storm;
    Storm.State=Weather::STORM;
    Storm.Strength=1.;
    Storm.Cloud=.8;
    Storm.Humidity=.9;
    Storm.WindMps=FVector(2.,0.,3.);
    Storm.UpperWindMps=FVector(8.,0.,41.);
    WeatherModel.ApplyForecast(Storm,true);
    TestTrue(TEXT("Storm visibility and ceiling respond to strength"),WeatherModel.Visibility()==.25 && WeatherModel.Ceiling()==2200.);
    TestTrue(TEXT("Ground to jet transition"),WeatherModel.WindAtHeight(0.)==Storm.WindMps &&
        WeatherModel.WindAtHeight(5750.).Equals((Storm.WindMps+Storm.UpperWindMps)*.5) &&
        WeatherModel.WindAtHeight(11000.)==Storm.UpperWindMps);
    FPlanetClimateSample Surface;
    Surface.Biome=TEXT("Grassland");
    Surface.TemperatureCelsius=20.;
    HyperSurfaceWeather::ApplyForecast(Surface,WeatherModel);
    TestTrue(TEXT("Dust front suppresses rain"),Surface.Precipitation==ESurfacePrecipitation::Sand && Surface.Sunlight<1.);
    WeatherModel.ApplyForecast(Storm,false);
    Surface.TemperatureCelsius=-5.;
    HyperSurfaceWeather::ApplyForecast(Surface,WeatherModel);
    TestTrue(TEXT("Freezing front produces snow"),Surface.Precipitation==ESurfacePrecipitation::Snow);
    WeatherModel.ApplyState(Weather::CLEAR);
    TestTrue(TEXT("Scripted state clears forecast"),WeatherModel.FrontStrength()<0. &&
        WeatherModel.CloudCover()==0. && WeatherModel.WindAtHeight(12000.).IsZero());
    FPlanetClimateSample LayerSample;
    LayerSample.Biome=TEXT("Forest");
    PlanetFront::FSample Forecast;
    Forecast.Humidity=.8;
    Forecast.Strength=.7;
    float Previous=0;
    for (Weather::STATE State : {Weather::STORM, Weather::MODERATE_CLOUDS, Weather::HIGH_CLOUDS})
    {
        Forecast.State=State;
        Weather W;
        W.ApplyForecast(Forecast,false);
        LayerSample.WeatherState=State;
        const auto Low=HyperSurfaceWeather::SurfaceLayer(LayerSample,W,0.);
        const auto High=HyperSurfaceWeather::SurfaceLayer(LayerSample,W,1850.);
        TestTrue(TEXT("Storm, mid and cirrus bases rise in order"),Low.bVisible && Low.BaseMetres>Previous);
        TestTrue(TEXT("Same AGL above elevated terrain"),FMath::IsNearlyEqual(High.BaseMetres-Low.BaseMetres,1850.f,.01f));
        Previous=Low.BaseMetres;
    }
    StarSystem System("Janus",FVector::ZeroVector);
    auto* Planet = new OrbitalBody(&System,"Janek",Orbital::PLANET,6.e24,5.4e6,0);
    System.AddBody(Planet);
    auto* Site = static_cast<TerrainRegion*>(System.LoadTerrainRegion(
        FPaths::ProjectContentDir()/TEXT("GameData/Galaxy/terrain_regions.json"),"Janek Station",Planet));
    if (!TestNotNull(TEXT("Janek surface loads from the live catalog"),Site)) return false;
    Site->SetSurfaceSiteOffset(FVector(93734.4140625,-158240.203125,5397410.));
    Site->RefreshWeather(FVector2D::ZeroVector,542.);
    const double Strength = Site->FrontStrength();
    TestTrue(TEXT("Janek receives a finite front and wind"),Strength>=0. && Strength<=1. && !Site->SurfaceWindMps().ContainsNaN());
    Site->RefreshWeather(FVector2D(1.,1.),543.);
    TestEqual(TEXT("Small movement reuses the forecast"),Site->FrontStrength(),Strength);
    Terrain Ground(Site);
    Site->UpdateWeatherObserver(FVector(200000.,3000.,50000.),Ground);
    TestTrue(TEXT("Crossing sectors refreshes the forecast"),Site->FrontStrength()!=Strength);
    return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrbitalWeatherRenderTest,"Starshatter.Terrain.OrbitalWeatherRender",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOrbitalWeatherRenderTest::RunTest(const FString&)
{
    const OrbitalWeather::FInput Input{12451,6371000.,12345.,.00007,.7,18.,.21,FVector::ForwardVector,false};
    const auto Map=OrbitalWeather::Raster(Input);
    TestEqual(TEXT("Map byte count"),Map.Num(),OrbitalWeather::Width*OrbitalWeather::Height*4);
    if (!FApp::CanEverRender()) return true;
    FPreviewScene Scene(FPreviewScene::ConstructionValues().SetEditor(false).SetCreatePhysicsScene(false));
    auto* Shell=NewObject<UStaticMeshComponent>();
    Shell->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere")));
    Shell->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Scene.AddComponent(Shell,FTransform::Identity);
    auto* Material=Shell->CreateDynamicMaterialInstance(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Game/M_OrbitalWeather.M_OrbitalWeather")));
    if (!TestNotNull(TEXT("Orbital material loads"),Material)) return false;
    auto* Texture=OrbitalWeather::MakeTexture(Map);
    Material->SetTextureParameterValue(TEXT("WeatherMap"),Texture);
    Material->SetVectorParameterValue(TEXT("ToStar"),FLinearColor(-1.f,.35f,.1f,1.));
    TestTrue(TEXT("Weather texture bound"),Material->K2_GetTextureParameterValue(TEXT("WeatherMap"))==Texture);
    auto* Capture=NewObject<USceneCaptureComponent2D>();
    Capture->bCaptureEveryFrame=false;
    Capture->bCaptureOnMovement=false;
    Capture->CaptureSource=SCS_FinalColorLDR;
    Capture->FOVAngle=50.f;
    Capture->PostProcessSettings.bOverride_AutoExposureBias=true;
    Capture->PostProcessSettings.AutoExposureBias=-.45f;
    auto* RT=NewObject<UTextureRenderTarget2D>(Capture);
    RT->InitCustomFormat(512,512,PF_B8G8R8A8,false);
    RT->UpdateResourceImmediate(true);
    Capture->TextureTarget=RT;
    Scene.AddComponent(Capture,FTransform(FVector(-135.,0.,0.)));
    Scene.GetWorld()->SendAllEndOfFrameUpdates();
    Capture->CaptureScene();
    FlushRenderingCommands();
    FAssetCompilingManager::Get().FinishAllCompilation();
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    Capture->CaptureScene();
    FlushRenderingCommands();
    TArray<FColor> Pixels;
    if (!TestTrue(TEXT("Read orbital shell"),RT->GameThread_GetRenderTargetResource()->ReadPixels(Pixels))) return false;
    int32 Dark=0,Bright=0;
    for (int32 Y=146;Y<366;++Y)
        for (int32 X=146;X<366;++X)
        {
            auto& Pixel=Pixels[Y*512+X];
            Dark+=Pixel.R<42;
            Bright+=Pixel.R>72;
        }
    for (auto& Pixel:Pixels) Pixel.A=255;
    TArray64<uint8> PNG;
    FImageUtils::PNGCompressImageArray(512,512,Pixels,PNG);
    FFileHelper::SaveArrayToFile(PNG,*(FPaths::ProjectSavedDir()/TEXT("OrbitalWeather.png")));
    TestTrue(TEXT("Both open sky and cloud bands rendered"),Dark>150 && Bright>150);
    if (FParse::Param(FCommandLine::Get(),TEXT("SSWOrbitalWeatherDemo")))
    {
        const auto Climate=UHyperClimateLibrary::GetPlanetSurvey(TEXT("Janus"),TEXT("Janek"));
        const bool bSolarCycle = FParse::Param(FCommandLine::Get(),TEXT("SSWJanekDayNight"));
        const auto* Table = LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_Planets.DT_Planets"));
        if (!TestNotNull(TEXT("Planet catalog"),Table)) return false;
        TArray<FPlanet*> Rows;
        Table->GetAllRows<FPlanet>(TEXT("Janek time-lapse"),Rows);
        auto* Entry = Rows.FindByPredicate([](const FPlanet* Row){return Row && Row->Name==TEXT("Janek");});
        if (!Entry || (*Entry)->Rot<=0.) { AddError(TEXT("Missing Janek rotation")); return false; }
        const auto& CatalogJanek=**Entry;
        for (const auto* World:Rows)
        {
            if (World->Locations.IsEmpty()) continue;
            const auto MaskPath=FString::Printf(TEXT("/Game/GameData/Galaxy/PlanetMaterials/%s.%s"),*World->Lights,*World->Lights);
            if (!TestTrue(World->Name+TEXT(" has a cooked settlement source"),!World->Lights.IsEmpty() &&
                FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(MaskPath)))) return false;
        }
        const double PreviewTilt=CatalogJanek.Tilt;
        if (!TestEqual(TEXT("Settlement mask in planet row"),CatalogJanek.Lights,FString(TEXT("janek_lights")))) return false;
        Material->SetScalarParameterValue(TEXT("SettlementLights"),1.f);
        if (bSolarCycle && !TestTrue(TEXT("Janek axial tilt loaded in radians"),
            FMath::IsNearlyEqual(PreviewTilt,FMath::DegreesToRadians(15.),1.e-6))) return false;
        // Put Janek Port inside the disc, away from the limb.
        const double Yaw=bSolarCycle ? UE_DOUBLE_TWO_PI*.077 : 0.;
        Shell->SetWorldRotation(FQuat(FVector::UpVector,Yaw));
        Material->SetScalarParameterValue(TEXT("Turns"),float(Yaw/UE_DOUBLE_TWO_PI));
        auto* LightMask=LoadObject<UTexture2D>(nullptr,TEXT("/Game/GameData/Galaxy/PlanetMaterials/janek_lights.janek_lights"));
        if (!TestNotNull(TEXT("Janek settlement texture"),LightMask)) return false;
        Material->SetTextureParameterValue(TEXT("LightsTexture"),LightMask);
        auto* Base=NewObject<UStaticMeshComponent>();
        Base->SetStaticMesh(Shell->GetStaticMesh());
        Base->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Scene.AddComponent(Base,FTransform(FQuat(FVector::UpVector,Yaw),FVector::ZeroVector,FVector(1./1.003)));
        auto* Surface=Base->CreateDynamicMaterialInstance(0,LoadObject<UMaterialInterface>(nullptr,
            bSolarCycle ? TEXT("/Game/Developers/SSW/M_JanekSolarPreview.M_JanekSolarPreview")
                        : TEXT("/Game/GameData/Galaxy/PlanetMaterials/M_Planet.M_Planet")));
        if (!TestNotNull(TEXT("Janek preview material"),Surface)) return false;
        auto* Albedo=LoadObject<UTexture2D>(nullptr,TEXT("/Game/GameData/Galaxy/PlanetMaterials/janek.janek"));
        for (const TCHAR* Name : {TEXT("PlanetTexture"),TEXT("BaseTexture"),TEXT("AlbedoTexture")})
            Surface->SetTextureParameterValue(Name,Albedo);
        Surface->SetVectorParameterValue(TEXT("LightDirection"),FLinearColor(-1.f,.35f,.1f,0.));
        Surface->SetScalarParameterValue(TEXT("LightsIntensity"),0.f);
        Capture->TextureTarget->ResizeTarget(960,960);
        Scene.GetWorld()->SendAllEndOfFrameUpdates();
        Capture->CaptureScene();
        FlushRenderingCommands();
        FAssetCompilingManager::Get().FinishAllCompilation();
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
        for (auto* Image : {Albedo,LightMask})
        {
            if (!Image) return false;
            Image->SetForceMipLevelsToBeResident(600.f);
            Image->WaitForStreaming();
            AddInfo(FString::Printf(TEXT("Preview %s resident mips %d/%d"),*Image->GetName(),
                Image->GetNumResidentMips(),Image->GetNumMips()));
        }
        const bool bLongCapture = bSolarCycle || FParse::Param(FCommandLine::Get(),TEXT("SSWJanekLinkedIn"));
        const int32 FrameCount = bLongCapture ? 864 : 192;
        const FString Folder=FPaths::ProjectSavedDir()/(bSolarCycle ? TEXT("JanekStorms") : bLongCapture ? TEXT("JanekLinkedIn") : TEXT("JanekWeather"));
        IFileManager::Get().MakeDirectory(*Folder,true);
        const OrbitalWeather::FInput Janek{FCrc::StrCrc32(TEXT("Janus/Janek")),CatalogJanek.Radius,0.,
            UE_DOUBLE_TWO_PI/(CatalogJanek.Rot*3600.),Climate.MeanHumidity,Climate.MeanCelsius,0.,FVector(-.35,-1.,.1).GetSafeNormal(),false};
        constexpr double MeanMotion = UE_DOUBLE_TWO_PI/28490226.883462224;
        const double SolarDay = UE_DOUBLE_TWO_PI/(Janek.Rate-MeanMotion);
        const double DurationSeconds = bSolarCycle ? 2.*SolarDay : 172800.;
        const int32 Step=FParse::Param(FCommandLine::Get(),TEXT("SSWWeatherProof")) ? 108 : 1;
        for (int32 Frame=0; Frame<FrameCount; Frame+=Step)
        {
            auto Snapshot=Janek;
            Snapshot.Time=Frame*(DurationSeconds/FrameCount);
            if (bSolarCycle)
            {
                // Body-fixed camera. Janek spins every 20 hours and orbits Janset in 329.748 days.
                const double HourAngle = Snapshot.Time*(Snapshot.Rate-MeanMotion);
                // Start at northern solstice. Project the spin-axis tilt into
                // solar declination, keeping the camera over the same longitude.
                Snapshot.Declination = FMath::Asin(FMath::Sin(PreviewTilt)*FMath::Cos(MeanMotion*Snapshot.Time));
                const double Equatorial = FMath::Cos(Snapshot.Declination);
                const FVector Light(-Equatorial*FMath::Cos(HourAngle),-Equatorial*FMath::Sin(HourAngle),
                    FMath::Sin(Snapshot.Declination));
                Snapshot.Sun = FQuat(FVector::UpVector,-Yaw).RotateVector(FVector(-Light.Y,Light.X,Light.Z));
                Material->SetVectorParameterValue(TEXT("ToStar"),FLinearColor(Light.X,Light.Y,Light.Z,1.f));
                Surface->SetVectorParameterValue(TEXT("ToStar"),FLinearColor(Light.X,Light.Y,Light.Z,1.f));
            }
            auto FrameData=OrbitalWeather::Raster(Snapshot);
            const FUpdateTextureRegion2D Region(0,0,0,0,OrbitalWeather::Width,OrbitalWeather::Height);
            Texture->UpdateTextureRegions(0,1,&Region,OrbitalWeather::Width*4,4,FrameData.GetData());
            FlushRenderingCommands();
            Capture->CaptureScene();
            FlushRenderingCommands();
            Pixels.Reset();
            if (!RT->GameThread_GetRenderTargetResource()->ReadPixels(Pixels)) return false;
            for (auto& Pixel:Pixels) Pixel.A=255;
            PNG.Reset();
            FImageUtils::PNGCompressImageArray(960,960,Pixels,PNG);
            if (!FFileHelper::SaveArrayToFile(PNG,*(Folder/FString::Printf(TEXT("%04d.png"),Frame)))) return false;
        }
    }
    return true;
}
#endif
#if WITH_EDITOR
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/PlayerController.h"
#include "WorldScapeRoot.h"
#include "Misc/CoreDelegates.h"
#include "Containers/Ticker.h"

namespace
{
    static const FDelegateHandle JanekCloudReview = FCoreDelegates::GetOnPostEngineInit().AddLambda([]
    {
        if (GIsEditor || !FParse::Param(FCommandLine::Get(),TEXT("SSWJanekCloudQA"))) return;
        FTSTicker::GetCoreTicker().AddTicker(TEXT("JanekCloudReview"),0.f,
            [Frame=0, Eye=TWeakObjectPtr<ACameraActor>(),Ground=0.](float) mutable
        {
            if (++Frame>540) { FPlatformMisc::RequestExit(false); return false; }
            UWorld* World=GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
            if (!World || !World->HasBegunPlay() || World->GetNetMode()!=NM_Standalone ||
                !World->GetMapName().Contains(TEXT("JanekWorldScapeDemoTest")) || Frame<60) return true;
            auto* PC=World->GetFirstPlayerController();
            if (!PC) return true;
            TActorIterator<APlayerStart> Start(World);
            if (!Start) return true;
            const FVector Site=Start->GetActorLocation();
            AWorldScapeRoot* Planet=nullptr;
            double Nearest=DBL_MAX;
            for (TActorIterator<AWorldScapeRoot> It(World); It; ++It)
            {
                const double Gap=FMath::Abs(It->GetPawnAltitude(Site));
                if (Frame==60) UE_LOG(LogTemp,Display,TEXT("[JanekQA] %s gap=%g radius=%g"),*It->GetName(),Gap,It->PlanetScale);
                if (Gap<Nearest && It->PlanetScale>0.) { Nearest=Gap; Planet=*It; }
            }
            if (!Planet) return true;
            if (!Eye.IsValid())
            {
                const FVector Up=Planet->bFlatWorld ? FVector::UpVector : (Site-Planet->GetActorLocation()).GetSafeNormal();
                const double Units=Planet->PlanetScale/5400000.;
                const double Height=Planet->GetGroundHeight(Site);
                Ground=Height/Units;
                const FVector Base=Nearest<50000. ? Site : Site-Up*(Planet->GetPawnAltitude(Site)+Planet->OceanHeight-Height);
                FVector Forward=FVector::VectorPlaneProject(Start->GetActorForwardVector(),Up).GetSafeNormal();
                const FRotator View=FRotationMatrix::MakeFromXZ(Forward+.25*Up,Up).Rotator();
                Eye=World->SpawnActor<ACameraActor>(Base+Up*2.*Units,View);
                if (!Eye.IsValid()) return false;
                Eye->GetCameraComponent()->SetFieldOfView(85.f);
                UE_LOG(LogTemp,Display,TEXT("[JanekQA] Site %s eye %s ground %.1fm units %.3f"),*Site.ToString(),*Eye->GetActorLocation().ToString(),Ground,Units);
            }
            if (PC->GetViewTarget()!=Eye.Get()) PC->SetViewTarget(Eye.Get());
            const int Pass=(Frame-60)/150, Step=(Frame-60)%150;
            if (Pass>2) { FPlatformMisc::RequestExit(false); return false; }
            if (Step==0)
            {
                const Weather::STATE Target[]={Weather::MODERATE_CLOUDS,Weather::OVERCAST,Weather::HIGH_CLOUDS};
                const auto Survey=UHyperClimateLibrary::GetPlanetSurvey(TEXT("Janus"),TEXT("Janek"));
                const auto* Table=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_Planets.DT_Planets"));
                if (!Table) return false;
                TArray<FPlanet*> Rows; Table->GetAllRows<FPlanet>(TEXT("Janek sky"),Rows);
                auto* Row=Rows.FindByPredicate([](const FPlanet* P){return P && P->Name==TEXT("Janek");});
                if (!Row || (*Row)->Rot<=0.) return false;
                Weather::FForcing Input{FCrc::StrCrc32(TEXT("Janus/Janek")),(*Row)->Radius,0.,
                    UE_DOUBLE_TWO_PI/((*Row)->Rot*3600.),Survey.MeanHumidity,Survey.MeanCelsius,0.,FVector(.4,.1,.9).GetSafeNormal(),false};
                Weather W;
                for (int I=0; I<4096;++I)
                {
                    Input.Time=I*900.;
                    W.ApplyForecast(Weather::ForecastAt(Input,FVector(.94,.1,.32),Ground),false);
                    if (W.State()==Target[Pass]) break;
                }
                FPlanetClimateSample Climate; Climate.Biome=TEXT("Forest");
                HyperSurfaceWeather::ApplyForecast(Climate,W);
                const auto Sky=HyperSurfaceWeather::SurfaceLayer(Climate,W,Ground);
                for (TObjectIterator<UVolumetricCloudComponent> It; It; ++It)
                {
                    if (It->GetWorld()!=World || !It->IsRegistered()) continue;
                    const float Scale=Planet->PlanetScale/5400000.f/100000.f;
                    It->SetLayerBottomAltitude(Sky.BaseMetres*Scale);
                    It->SetLayerHeight(Sky.DepthMetres*Scale);
                    It->SetVisibility(Sky.bVisible);
                    UE_LOG(LogTemp,Display,TEXT("[JanekQA] pass=%d state=%d AGL=%.0f depth=%.0f kmScale=%g time=%.0f"),
                        Pass,int(W.State()),Sky.BaseMetres-Ground,Sky.DepthMetres,Scale,Input.Time);
                }
            }
            if (Step==120) FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                FPaths::ProjectSavedDir()/FString::Printf(TEXT("JanekSky%d.png"),Pass)),false,false);
            return true;
        });
    });
}
#endif
#endif
