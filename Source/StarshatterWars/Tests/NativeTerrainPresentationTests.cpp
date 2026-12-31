#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ScopedTestWorldContext.h"
#include "NativeTerrainActor.h"
#include "WSClimateTable.h"
#include "HyperSurfaceWeather.h"
#include "WeatherController.h"
#include "JanekRunwayClearanceComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Async/TaskGraphInterfaces.h"
#include "ProceduralMeshComponent.h"
#include "Terrain.h"
#include "TerrainRegion.h"
#include "StarSystem.h"
#include "OrbitalBody.h"
#include "BodyRotation.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TerrainPatch.h"
#include "TerrainLayer.h"
#include "Engine/World.h"
#include "Components/DirectionalLightComponent.h"
namespace {
class FPresentationTerrain : public Terrain {
public:
    FPresentationTerrain():Terrain(nullptr){
        layers.append(new TerrainLayer);subdivisions=1;patch_size=16;scale=1;
        TArray<FColor> Colors;Colors.SetNum(17*17);for(int I=0;I<Colors.Num();++I)Colors[I]=FColor(uint8(I%17+I/17),0,0);
        Bitmap Image;Image.SetCPUImage(17,17,Colors.GetData(),Bitmap::BMP_SOLID);
        patches=new TerrainPatch*[1];patches[0]=new TerrainPatch(this,&Image,Rect(0,0,16,16),FVector::ZeroVector,FVector(16,2,16));
    }
};}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerrainPresentationTest,"Starshatter.Audit.F26.NativeTerrainPresentation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FNativeTerrainPresentationTest::RunTest(const FString& Parameters)
{
    const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
    FScopedSSWTestWorldContext TestWorldContext1(World);
    auto* Actor=World->SpawnActor<ANativeTerrainActor>();FPresentationTerrain Model;
    Actor->UpdateTerrain(&Model,FVector::ZeroVector,FVector(100,200,300));
    const auto* Section=Actor->Mesh->GetProcMeshSection(0);
    if(TestNotNull(TEXT("Native terrain creates a renderable mesh section"),Section))
    {
        TestEqual(TEXT("Terrain grid is bounded"),Section->ProcVertexBuffer.Num(),257*257);
        TestEqual(TEXT("Native center vertex uses the simulation ground height"),double(Section->ProcVertexBuffer[128*257+128].Position.Z),Model.Height(0,0));
        TestTrue(TEXT("Native section also supplies collision geometry"),Section->bEnableCollision);
        const FVector A=Section->ProcVertexBuffer[Section->ProcIndexBuffer[0]].Position,B=Section->ProcVertexBuffer[Section->ProcIndexBuffer[1]].Position,C=Section->ProcVertexBuffer[Section->ProcIndexBuffer[2]].Position;
        TestTrue(TEXT("Terrain uses clockwise winding for an upward Unreal front face"),FVector::CrossProduct(B-A,C-A).Z<0);
        TestTrue(TEXT("Terrain vertex normals point up"),Section->ProcVertexBuffer[0].Normal.Z>0);
    }
    TestTrue(TEXT("Terrain uses the mission region presentation offset"),Actor->GetActorLocation().Equals(FVector(100,200,300)));
    Actor->UpdateTerrain(nullptr,FVector::ZeroVector,FVector::ZeroVector);
    TestTrue(TEXT("Leaving terrain hides the native surface"),Actor->IsHidden());
    Actor->SetSurfaceSky(true, false);
    Actor->UpdateTerrain(nullptr,FVector::ZeroVector,FVector::ZeroVector);
    TestFalse(TEXT("WorldScape surface retains the sunlight actor without a fallback mesh"), Actor->IsHidden());
    TestFalse(TEXT("WorldScape does not duplicate fallback terrain"), Actor->Mesh->IsVisible());
    auto* Sun=Actor->FindComponentByClass<UDirectionalLightComponent>();
    if(TestNotNull(TEXT("WorldScape surface has a directional sun"),Sun))
        TestTrue(TEXT("Surface sunlight is enabled"),Sun->IsVisible() && Sun->Intensity>0);
    Actor->SetSurfaceSky(false);
    Actor->UpdateTerrain(nullptr,FVector::ZeroVector,FVector::ZeroVector);
    TestTrue(TEXT("Surface sunlight actor is hidden after returning to space"), Actor->IsHidden());
    World->DestroyWorld(false);return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerrainCatalogJsonTest,"Starshatter.Data.Terrain.JsonGroundStations",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FTerrainCatalogJsonTest::RunTest(const FString&)
{
    const FString Path=FPaths::ProjectContentDir()/TEXT("GameData/Galaxy/terrain_regions.json");FString Json;TSharedPtr<FJsonObject> Root;
    if(!FFileHelper::LoadFileToString(Json,*Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root))return false;
    const auto& Rows=Root->GetArrayField(TEXT("regions"));
    int32 StandardRegions = 0;
    int32 MoonSites = 0;
    for(const auto& V:Rows)
    {
        const auto Row=V->AsObject();const FString Name=Row->GetStringField(TEXT("name"));
        const bool bMoonSite = Row->HasField(TEXT("mining"));
        bMoonSite ? ++MoonSites : ++StandardRegions;
        StarSystem System(TCHAR_TO_UTF8(*Row->GetStringField(TEXT("system"))),FVector::ZeroVector);
        auto* Planet=new OrbitalBody(&System,TCHAR_TO_UTF8(*Row->GetStringField(TEXT("parent"))),
            bMoonSite ? Orbital::MOON : Orbital::PLANET,6e24,5.4e6,1e11);
        System.AddBody(Planet);
        auto* Region=System.LoadTerrainRegion(Path,TCHAR_TO_UTF8(*Name),Planet);
        if(!TestNotNull(*Name,Region))continue;
        TestEqual(TEXT("JSON creates a native surface region"),Region->GetType(),int(Orbital::TERRAIN));
        auto* Surface=static_cast<TerrainRegion*>(Region);
        if (bMoonSite)
        {
            const auto Mining = Row->GetObjectField(TEXT("mining"));
            const auto Transfer = Mining->GetStringField(TEXT("transferStation"));
            auto* Orbit = System.FindRegion(TCHAR_TO_UTF8(*Transfer));
            if (TestNotNull(TEXT("Moon transfer orbit exists"), Orbit))
            {
                TestTrue(TEXT("The mine and transfer station share the same moon"), Orbit->Primary() == Surface->Primary());
                const auto Difference = Orbit->PredictLocation(120.0) - Surface->PredictLocation(120.0);
                TestTrue(TEXT("Transfer station remains directly over the surface site"),
                    Difference.Equals(Surface->SurfaceVectorToOrbital(
                        FVector(0, Mining->GetNumberField(TEXT("altitudeMeters")), 0)), 0.01));
            }
        }
        TestEqual(TEXT("All authored terrain layers survive"),Surface->GetLayers().size(),3);
        if(Name==TEXT("Janek Station"))
        {
            Terrain Ground(Surface);
            const FVector Station=TerrainRegion::JanekStationLocalPosition();
            for(const FVector2D Offset : {FVector2D(0,0),FVector2D(2500,0),FVector2D(-2500,2000),FVector2D(0,-3000),FVector2D(7500,7500),FVector2D(-8000,-8000)})
                TestEqual(TEXT("Runway and apron collision remain below the pavement"),Ground.Height(Station.X+Offset.X,Station.Z+Offset.Y),-2.0);
        }
        TestFalse(TEXT("Ground material is data-driven"),Surface->SurfaceMaterial().IsEmpty());
        TestTrue(TEXT("Surface sunlight is data-driven"),Surface->SurfaceSunIntensity()>0);
        TestFalse(TEXT("Biome profile is retained for the weather adapter"),Surface->BiomeProfile().IsEmpty());
    }
    TestEqual(TEXT("Original surface regions are retained"), StandardRegions, 9);
    TestTrue(TEXT("Most authored moons have paired mining sites"), MoonSites > 77 / 2);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJanekFoliageClearanceTest,"Starshatter.Terrain.JanekFoliageClearance",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FJanekFoliageClearanceTest::RunTest(const FString&)
{
    const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    auto* World=UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
    FScopedSSWTestWorldContext Context(World);ON_SCOPE_EXIT{World->DestroyWorld(false);};
    auto* Owner=World->SpawnActor<AActor>();
    auto* Mesh=NewObject<UInstancedStaticMeshComponent>(Owner);Owner->AddInstanceComponent(Mesh);
    Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube")));Mesh->RegisterComponent();
    Mesh->AddInstance(FTransform(FQuat::Identity,FVector(0,0,500)),true);
    Mesh->AddInstance(FTransform(FQuat::Identity,FVector(13000,0,500),FVector(100)),true);
    Mesh->AddInstance(FTransform(FQuat::Identity,FVector(40000,0,500)),true);
    auto* Guard=NewObject<UJanekRunwayClearanceComponent>(Owner);Owner->AddInstanceComponent(Guard);Guard->RegisterComponent();
    Guard->Protect(FVector::ZeroVector,12000);
    FTransform Pose;Mesh->GetInstanceTransform(0,Pose,true);TestTrue(TEXT("Rock on runway suppressed"),Pose.GetScale3D().IsNearlyZero());
    Mesh->GetInstanceTransform(1,Pose,true);TestTrue(TEXT("Rock with origin outside mask but overlapping bounds suppressed"),Pose.GetScale3D().IsNearlyZero());
    Mesh->GetInstanceTransform(2,Pose,true);TestFalse(TEXT("Distant scenery preserved"),Pose.GetScale3D().IsNearlyZero());
    TestEqual(TEXT("Generator indices remain stable"),Mesh->GetInstanceCount(),3);
    Mesh->AddInstance(FTransform(FQuat::Identity,FVector(100,0,1000)),true);
    FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
    Mesh->GetInstanceTransform(3,Pose,true);TestTrue(TEXT("Late asynchronous foliage cannot return over runway"),Pose.GetScale3D().IsNearlyZero());
    Guard->StopProtection();
    Mesh->AddInstance(FTransform(FQuat::Identity,FVector(0,0,500)),true);
    FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
    Mesh->GetInstanceTransform(4,Pose,true);TestFalse(TEXT("Surface exit releases local protection"),Pose.GetScale3D().IsNearlyZero());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroundClimateCycleTest, "Starshatter.Terrain.GroundClimateCycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGroundClimateCycleTest::RunTest(const FString&)
{
    const auto Sample = [](double LocalHour, Weather::STATE State)
    {
        return HyperPlanetClimate::Sample(TEXT("Janus"), TEXT("Janek"), TEXT("Janek Station"),
            FVector2D::ZeroVector, 10., .02, LocalHour, 0., State);
    };
    const FPlanetClimateSample ClearNoon = Sample(12., Weather::CLEAR);
    const FPlanetClimateSample StormNoon = Sample(12., Weather::STORM);
    const FPlanetClimateSample StormMidnight = Sample(24., Weather::STORM);
    TestEqual(TEXT("Local time wraps to midnight"), StormMidnight.LocalHour, 0.);
    TestTrue(TEXT("Solar direction crosses the horizon"), ClearNoon.DirectionToSun.Z > 0.
        && StormMidnight.DirectionToSun.Z < 0.);
    TestTrue(TEXT("The weather dims the afternoon sun"), StormNoon.Sunlight > 0.
        && StormNoon.Sunlight < ClearNoon.Sunlight);
    TestEqual(TEXT("A storm cannot illuminate the night surface"), StormMidnight.Sunlight, 0.);
    TestEqual(TEXT("The sampler retains the simulation weather"), StormNoon.WeatherState, Weather::STORM);
    TestTrue(TEXT("A wet ground-base storm selects precipitation and fog"),
        StormNoon.Precipitation != ESurfacePrecipitation::None && StormNoon.Fog > ClearNoon.Fog);
    TestEqual(TEXT("A weather transition does not change the underlying biome"), StormMidnight.Biome, ClearNoon.Biome);
    TestTrue(TEXT("Noon and midnight have different ambient temperatures"),
        ClearNoon.TemperatureCelsius > StormMidnight.TemperatureCelsius);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHyperSurfaceCacheTest,"Starshatter.Terrain.HyperWorldScape",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHyperSurfaceCacheTest::RunTest(const FString&)
{
    FWSClimateTable Local;
    Local.ProtectedSites.Add(FVector(10000,0,0));
    TestTrue(TEXT("Base perimeter protected"),Local.IsProtected(FVector(10000,1500,0)));
    TestFalse(TEXT("Terrain beyond perimeter remains available"),Local.IsProtected(FVector(10000,1501,0)));
    FPlanetClimateSample WeatherSample;
    WeatherSample.Biome=TEXT("Forest");
    WeatherSample.WeatherState=Weather::STORM;
    WeatherSample.TemperatureCelsius=2;
    HyperSurfaceWeather::ApplyLocalClimate(WeatherSample,0,1);
    TestTrue(TEXT("Cold terrain changes the storm to snow"),WeatherSample.Precipitation==ESurfacePrecipitation::Snow);
    const auto Clouds=HyperSurfaceWeather::CloudLayer(WeatherSample,1500.);
    TestTrue(TEXT("Clouds follow the mission ceiling"),Clouds.bVisible && Clouds.BaseMetres==1500.f);
    WeatherSample.Biome=TEXT("Barren");
    TestFalse(TEXT("No clouds on barren bodies"),HyperSurfaceWeather::CloudLayer(WeatherSample,1500.).bVisible);
    const auto Wet=HyperPlanetClimate::BuildSurfaceTable(TEXT("Janus"),TEXT("Janek"));
    const auto Dry=HyperPlanetClimate::BuildSurfaceTable(TEXT("Janus"),TEXT("Dante"));
    if (!TestTrue(TEXT("Both planetary profiles loaded"),Wet.IsValid() && Dry.IsValid())) return false;
    TestTrue(TEXT("One immutable table per body"),Wet==HyperPlanetClimate::BuildSurfaceTable(TEXT("Janus System"),TEXT("Janek")));
    TestFalse(TEXT("Unknown body retains donor defaults"),HyperPlanetClimate::BuildSurfaceTable(TEXT("Unknown"),TEXT("None")).IsValid());
    TestTrue(TEXT("Wetter regions on Janek"),Wet->Sample(.5f,.5f,0).Y>Dry->Sample(.5f,.5f,0).Y);
    TestTrue(TEXT("Cooler highlands"),Wet->Sample(.5f,.5f,1).X<Wet->Sample(.5f,.5f,0).X);
    TestTrue(TEXT("Stable cell boundary"),Wet->Sample(.49999f,.25f,.75f).Equals(Wet->Sample(.50001f,.25f,.75f),.001f));
    TestTrue(TEXT("Lookup clamps extremes"),Wet->Sample(2,-1,3)==Wet->Sample(1,0,1));
    const auto Ahead=HyperPlanetClimate::PredictContact(FVector::ZeroVector,FVector(300,0,-25),200,300);
    TestTrue(TEXT("One predicted patch along descending approach"),Ahead.IsSet() && Ahead->X==200 && Ahead->Z<0);
    TestFalse(TEXT("No extra patch in orbit"),HyperPlanetClimate::PredictContact(FVector::ZeroVector,FVector(900,0,0),200,50000).IsSet());
    TestFalse(TEXT("No extra patch while parked"),HyperPlanetClimate::PredictContact(FVector::ZeroVector,FVector::ZeroVector,200,0).IsSet());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWSectorBiomes,"Starshatter.Terrain.SectorBiomes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSSWSectorBiomes::RunTest(const FString&)
{
    FWSClimateTable Table{};
    auto& R=Table.Rules;
    R.bForest=R.bMeadow=R.bMarsh=true;
    R.Seed=17;
    for (double X:{-4096.,0.,4096.})
    {
        const auto A=R.Evaluate(FVector(X-.001,13,77),.7f,.55f,10,0);
        const auto B=R.Evaluate(FVector(X+.001,13,77),.7f,.55f,10,0);
        TestTrue(TEXT("Smooth sector boundary"),FMath::Abs(A.Forest-B.Forest)<.001f && FMath::Abs(A.Canopy-B.Canopy)<.001f);
    }
    int32 Mixed=0, Trees=0, Clear=0, Changed=0;
    auto Other=R;
    ++Other.Seed;
    for (int32 I=-512;I<512;++I)
    {
        const FVector P(I*41.,85.,5400000.);
        const auto A=R.Evaluate(P,.72f,.55f,10,0);
        Mixed+=A.Forest>.1f && A.Meadow>.1f;
        Trees+=A.Canopy>.7f;
        Clear+=A.Clearing>.7f;
        Changed+=A.Forest!=Other.Evaluate(P,.72f,.55f,10,0).Forest;
        if (R.Accept(P,FWSBiomeRules::EKind::Grass,.72f,.55f,10,0)!=R.Accept(P,FWSBiomeRules::EKind::Grass,.72f,.55f,10,0))
            return false;
    }
    TestTrue(TEXT("Mixed sectors and distinct local habitats"),Mixed>10 && Trees>10 && Clear>10 && Changed>10);
    FWSBiomeRules::FPatch Lot{};
    Lot.Meadow=1;
    TestTrue(TEXT("Dry town lot"),Lot.TownSuitability(0,10)>0);
    TestTrue(TEXT("Water or steep slope excluded"),Lot.TownSuitability(0,1)==0 && Lot.TownSuitability(.12f,10)==0);
    const FVector Pole(0,0,5400000.);
    Table.ProtectedSites.Add(Pole);
    Table.Districts=MakeShared<FWSSettlementMask,ESPMode::ThreadSafe>();
    const FVector Site=Pole+FVector(-8192.,0.,0.);
    Table.Districts->Cover(Site,2700.);
    TestFalse(TEXT("Partial districts hidden from workers"),Table.IsProtected(Site));
    Table.Districts->Ready.Store(true);
    TestTrue(TEXT("Polar district edges protected"),Table.IsProtected(Site+FVector(2600.,0.,0.)));
    TestFalse(TEXT("Open terrain remains available"),Table.IsProtected(Site+FVector(4000.,0.,0.)));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWSlopeBound,"Starshatter.Terrain.HabitatSlopeBound",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSSWSlopeBound::RunTest(const FString&)
{
    FRandomStream Stream(8452);
    int32 Screened=0,Compared=0;
    for (int32 Mask=0;Mask<32;++Mask)
    {
        FWSBiomeRules Rules;
        Rules.Seed=Mask+19;
        Rules.bForest=(Mask&1)!=0; Rules.bMeadow=(Mask&2)!=0; Rules.bMarsh=(Mask&4)!=0;
        Rules.bUpland=(Mask&8)!=0; Rules.bDry=(Mask&16)!=0;
        for (int32 I=0;I<192;++I)
        {
            const FVector Point=Stream.VRand()*5400000.;
            const float H=Stream.FRand(), T=Stream.FRand(), Height=Stream.FRandRange(-300.f,3200.f);
            const auto Fields=Rules.Fields(Point,H);
            for (uint8 Id=1;Id<=uint8(FWSBiomeRules::EKind::Lichen);++Id)
            {
                const auto Kind=FWSBiomeRules::EKind(Id);
                const float Draw=Rules.Draw(Point,Kind);
                const bool Sample=Rules.NeedsSlope(Fields,Kind,T,Height,Draw);
                for (float Slope:{0.f,.001f,.01f,.04f,.09f,.25f,.5f,1.f,Stream.FRand()})
                {
                    const bool Reference=Rules.Accept(Point,Kind,T,H,Height,Slope);
                    const bool Filtered=Sample && Draw<Rules.EvaluateFields(Fields,T,Height,Slope).Density(Kind);
                    if (Filtered!=Reference) { AddError(TEXT("Slope bound changed a species decision")); return false; }
                    ++Compared;
                    Screened+=!Sample;
                }
            }
        }
    }
    AddInfo(FString::Printf(TEXT("Habitat slope screening: %d of %d synthetic decisions skip both height queries"),Screened,Compared));
    return Screened>0;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWKeplerSeasons,"Starshatter.Terrain.KeplerSeasons",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSSWKeplerSeasons::RunTest(const FString&)
{
    using HyperPlanetClimate::SolarYear;
    StarSystem System("Year fixture",FVector::ZeroVector);
    OrbitalBody Sun(&System,"Sun",Orbital::STAR,2.e30,7.e8,0.);
    OrbitalBody Inner(&System,"Inner",Orbital::PLANET,6.e24,6.e6,1.e11,&Sun);
    OrbitalBody Outer(&System,"Outer",Orbital::PLANET,6.e24,6.e6,4.e11,&Sun);
    OrbitalBody Moon(&System,"Moon",Orbital::MOON,7.e22,2.e6,4.e8,&Inner);
    struct FLockedMoon : OrbitalBody
    {
        FLockedMoon(StarSystem* Sys, OrbitalBody* Parent)
            : OrbitalBody(Sys,"Locked",Orbital::MOON,1.e20,1.e6,2.e8,Parent)
        { rotation=period; retro=true; }
    } Locked(&System,&Inner);
    TestTrue(TEXT("Retrograde lock follows orbital motion"),FMath::IsNearlyEqual(
        BodyRotation::Phase(Locked,Locked.Period()*.25),double(UE_HALF_PI),1.e-6));
    TestTrue(TEXT("High latitude noon"),FMath::IsNearlyEqual(
        BodyRotation::SolarHour(FVector(1,0,9),FVector(1,0,4)),12.,1.e-6));
    TestTrue(TEXT("Midnight opposite star"),FMath::IsNearlyZero(
        BodyRotation::SolarHour(FVector(-1,0,9),FVector(1,0,4)),1.e-6));
    const double Tilt=.4;
    const double Inc=.3;
    const FVector Solstice=BodyRotation::EquatorialSun(FVector(0.,FMath::Cos(Inc),FMath::Sin(Inc)),Inc,Tilt);
    TestTrue(TEXT("Solstice elevation follows tilt independently of orbital inclination"),
        FMath::IsNearlyEqual(Solstice.Z,FMath::Sin(Tilt),1.e-6));
    const FVector Arctic(FMath::Cos(1.4),0.,FMath::Sin(1.4));
    TestTrue(TEXT("Midnight sun and winter polar night"),
        FVector::DotProduct(Arctic,FVector(-Solstice.Y,0.,Solstice.Z))>0. &&
        FVector::DotProduct(Arctic,FVector(Solstice.Y,0.,-Solstice.Z))<0.);
    const FVector Oblique=BodyRotation::EquatorialSun(FVector(1.,1.,0.),0.,Tilt);
    TestTrue(TEXT("Tilt shifts solar hour"),BodyRotation::SolarHour(FVector::ForwardVector,Oblique)<15.);
    Inner.SetTilt(.4);
    Moon.SetTilt(.2);
    const double Year=Inner.Period();
    if (!TestTrue(TEXT("Valid simulation year"),Year>0.)) return false;
    TestTrue(TEXT("Four times the radius gives eight times the period"),
        FMath::IsNearlyEqual(SolarYear(&Outer,0.).Seconds/Year,8.,1.e-6));
    TestTrue(TEXT("Solstice uses axial tilt"),
        FMath::IsNearlyEqual(SolarYear(&Inner,Year*.25).Declination,.4,1.e-6));
    TestTrue(TEXT("Moon uses parent year and local tilt"),
        FMath::IsNearlyEqual(SolarYear(&Moon,Year*.25).Declination,.2,1.e-6));
    TestEqual(TEXT("Zero tilt has no seasonal declination"),SolarYear(&Outer,Year).Declination,0.);
    Inner.SetOrbitShapeRadians(.5, FMath::DegreesToRadians(double(71.)));
    const auto Early=SolarYear(&Inner,Year*.125);
    TestTrue(TEXT("Inverse square heating at periapsis and apoapsis"),
        FMath::IsNearlyEqual(SolarYear(&Inner,0.).FluxRatio/SolarYear(&Inner,Year*.5).FluxRatio,9.,1.e-5));
    TestTrue(TEXT("Faster near periapsis"), Early.Longitude>UE_HALF_PI);
    TestTrue(TEXT("Year repeats"),FMath::IsNearlyEqual(Early.Longitude,
        SolarYear(&Inner,Year*1.125).Longitude,1.e-6));
    TestTrue(TEXT("Before epoch"),FMath::IsNearlyEqual(Early.Declination,
        -SolarYear(&Inner,-Year*.125).Declination,1.e-6));
    TestEqual(TEXT("No Earth year fallback"),SolarYear(nullptr,Year).Seconds,0.);
    const auto Local=HyperPlanetClimate::Sample(TEXT("Janus"),TEXT("Janek"),TEXT("Janek Station"),
        FVector2D::ZeroVector,10.,.02,12.,Year*.125,Weather::CLEAR,&Inner);
    TestTrue(TEXT("Surface receives orbital declination"),
        FMath::IsNearlyEqual(Local.SolarDeclination,Early.Declination,1.e-6) &&
        Local.DirectionToSun.IsNormalized() && Local.Season!=EHyperSeason::Default);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWHyperAreas,"Starshatter.Terrain.HyperAreas",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSSWHyperAreas::RunTest(const FString&)
{
    TArray<FWeatherArea> Areas;
    FWeatherArea Section;
    Section.Biome=TEXT("Forest");
    Section.Extent.Z=10.;
    Section.Outline={{-10,-10},{10,-10},{10,10},{-10,10}};
    Areas.Add(Section);
    FWeatherArea Room;
    Room.Name=TEXT("Hangar");
    Room.Centre.Z=2.;
    Room.Extent=FVector(4.,6.,2.);
    Room.bShelter=true;
    Areas.Add(Room);
    FWeatherArea Thermal;
    Thermal.Name=TEXT("Cabin");
    Thermal.Centre.Z=2.;
    Thermal.Radius=1.;
    Thermal.Priority=1;
    Thermal.TemperatureC=20.;
    Areas.Add(Thermal);
    const auto At=[&](FVector Position)
    {
        FWeatherExposure Sample;
        int32 B=MIN_int32,T=MIN_int32;
        Sample.Resolve(Areas,Position,B,T);
        return Sample;
    };
    FPlanetClimateSample Outside;
    Outside.Biome=TEXT("Desert");
    Outside.Fog=.8;
    Outside.TemperatureCelsius=3.;
    UWeatherController::ApplyState(EHyperWeatherState::ThunderstormHeavyRain,Outside);
    auto Inside=Outside;
    At({0.,0.,2.}).Apply(Inside);
    TestTrue(TEXT("Overlapping controls keep shelter"),Inside.TemperatureCelsius==20. &&
        Inside.Fog==0. && Inside.Precipitation==ESurfacePrecipitation::None &&
        Inside.Biome==TEXT("Forest") && Inside.WeatherState==Weather::CLEAR);
    TestTrue(TEXT("At doorway"),At({4.,0.,2.}).bSheltered);
    TestFalse(TEXT("Above roof"),At({0.,0.,4.1}).bSheltered);
    auto Exit=Outside;
    At({4.1,0.,2.}).Apply(Exit);
    TestEqual(TEXT("Shelter stops new rain on the player"), Inside.RainExposure(),0.f);
    TestEqual(TEXT("Heavy rain wets an exposed player"), Exit.RainExposure(),1.f);
    TestNotNull(TEXT("Surface streak material"),LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/Hyper/ResourcePack/Environments/Weather/Materials/M_SSW_SurfaceRain.M_SSW_SurfaceRain")));
    TestTrue(TEXT("Exterior resumes on exit"),Exit.Fog==Outside.Fog &&
        Exit.Precipitation==ESurfacePrecipitation::HeavyRain && Exit.TemperatureCelsius==3.);
    TestTrue(TEXT("Outside section defaults to global"),At({12.,0.,2.}).Biome.IsNone());
    using S=EHyperWeatherState;
    TestTrue(TEXT("Donor transition"),UWeatherController::Transition(EHyperBiome::Forest,
        EHyperSeason::Spring,S::Cloudy,.1)==S::Foggy);
    TestTrue(TEXT("Unassigned probability holds state"),UWeatherController::Transition(
        EHyperBiome::Forest,EHyperSeason::Spring,S::Cloudy,.95)==S::Cloudy);
    TestTrue(TEXT("No table retains forecast"),UWeatherController::Transition(
        EHyperBiome::Grassland,EHyperSeason::Summer,S::Cloudy,.1)==S::Cloudy);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWHyperWeatherData,"Starshatter.Terrain.HyperWeatherData",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSSWHyperWeatherData::RunTest(const FString&)
{
    const auto Rows=FHyperWeatherTransition::Catalog();
    TestEqual(TEXT("Importer transition count"),Rows.Num(),40);
    for (auto Biome : {EHyperBiome::Forest,EHyperBiome::Aquatic,EHyperBiome::Desert,EHyperBiome::Tundra})
    {
        TSet<FName> Keys;
        for (const auto& Row : Rows)
        {
            if (Row.Biome!=Biome) continue;
            Keys.Add(Row.Name);
            TestTrue(TEXT("Valid transition"), !Row.Name.IsNone() && Row.Probability>=0. &&
                Row.Probability<=1. && !Row.SeasonParam.IsEmpty());
        }
        TestEqual(TEXT("Unique rows per table"),Keys.Num(),10);
    }
    using State=EHyperWeatherState;
    const auto Spring=UHyperClimateLibrary::GetWeatherTransitions(EHyperBiome::Forest,State::Clear,EHyperSeason::Spring);
    TestTrue(TEXT("Original Forest row preserved"),Spring.Num()>0 && Spring[0].Name==FName(TEXT("1")) &&
        Spring[0].ToState==State::Cloudy && FMath::IsNearlyEqual(Spring[0].Probability,.6) &&
        Spring[0].SeasonParam.Num()==3);
    TestTrue(TEXT("No inferred seasons"),UHyperClimateLibrary::GetWeatherTransitions(
        EHyperBiome::Forest,State::Clear,EHyperSeason::Winter,false).IsEmpty());
    constexpr EHyperSeason Seasons[] = {
        EHyperSeason::Spring,EHyperSeason::Summer,EHyperSeason::Autumn,EHyperSeason::Winter
    };
    for (int32 Q=-1; Q<=4; ++Q)
    {
        const double Longitude=Q*UE_TWO_PI/4.;
        const auto North=UHyperClimateLibrary::SeasonAt(Longitude,45.);
        TestTrue(TEXT("Northern cycle"),North==Seasons[(Q+4)%4]);
        TestTrue(TEXT("Southern cycle"),UHyperClimateLibrary::SeasonAt(Longitude,-45.)==Seasons[(Q+6)%4]);
        TestEqual(TEXT("Seasonal lookup"),UHyperClimateLibrary::GetWeatherTransitions(
            EHyperBiome::Forest,State::Clear,North).Num(),Spring.Num());
    }
    TestTrue(TEXT("No fabricated Grassland table"),UHyperClimateLibrary::GetWeatherTransitions(
        EHyperBiome::Grassland,State::Clear,EHyperSeason::Spring).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWHyperCatalog,"Starshatter.Terrain.HyperBiomeCatalog",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSSWHyperCatalog::RunTest(const FString&)
{
    using Family=HyperBiomes::EFamily;
    HyperBiomes::FPalette Shore;
    Shore.Add(TEXT("Grassland")); Shore.Add(TEXT("Aquatic"));
    TestTrue(TEXT("Open water does not authorize wetlands"),Shore.Allows(Family::Aquatic) && Shore.Allows(Family::Grassland) && !Shore.Allows(Family::Wetland));
    HyperBiomes::FPalette Marsh;
    Marsh.Add(TEXT("Wetland"));
    TestTrue(TEXT("Wetland mixes two families without spawning open water or dry meadow"),
        Marsh.Has(Family::Aquatic) && Marsh.Has(Family::Grassland) && Marsh.Allows(Family::Wetland) && !Marsh.Allows(Family::Aquatic) && !Marsh.Allows(Family::Grassland));
    TestTrue(TEXT("Alpine uses Tundra"),HyperBiomes::Match(TEXT("Alpine")).Has(Family::Tundra));
    TestTrue(TEXT("Independent native extensions"),
        HyperBiomes::Match(TEXT("Alpine")).Id==Family::Alpine &&
        HyperBiomes::Match(TEXT("Wetland")).Id==Family::Wetland &&
        HyperBiomes::Match(TEXT("Barren")).Id==Family::Barren &&
        !HyperBiomes::Match(TEXT("Barren")).HasSurfaceWeather());
    TestFalse(TEXT("Unknown biome flagged"),Marsh.Add(TEXT("Unknown")));
    FString Source;
    TSharedPtr<FJsonObject> Data;
    if (!FFileHelper::LoadFileToString(Source,*(FPaths::ProjectContentDir()/TEXT("GameData/Galaxy/planet_biomes.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source),Data) || !Data) return false;
    int32 Bodies=0,Surface=0;
    for (const auto& Entry:Data->GetArrayField(TEXT("bodies")))
    {
        const auto& Row=Entry->AsObject();
        HyperBiomes::FPalette Palette;
        bool Gas=false,Barren=false;
        for (const auto& Item:Row->GetArrayField(TEXT("biomes")))
        {
            const FName Name(*Item->AsString());
            if (!Palette.Add(Name)) return false;
            Gas|=Name==TEXT("GasGiant");
            Barren|=Name==TEXT("Barren");
        }
        const auto Survey=UHyperClimateLibrary::GetPlanetSurvey(Row->GetStringField(TEXT("system")),Row->GetStringField(TEXT("body")));
        if (Survey.Classification==EPlanetSurveyClass::Unknown || Survey.RelativeFlux<=0. ||
            Survey.MeanCelsius<=-273.15 || !FMath::IsFinite(Survey.MeanCelsius) ||
            (Survey.Classification==EPlanetSurveyClass::J)!=Gas) return false;
        ++Bodies;
        const auto Table=HyperPlanetClimate::BuildSurfaceTable(Row->GetStringField(TEXT("system")),Row->GetStringField(TEXT("body")));
        if (Gas) { if (Table) return false; continue; }
        if (!Table || Table->Rules.bMeadow!=Palette.Allows(Family::Grassland) || Table->Rules.bMarsh!=Palette.Allows(Family::Wetland) ||
            Table->Rules.bForest!=Palette.Has(Family::Forest) || Table->Rules.bUpland!=Palette.Has(Family::Tundra) ||
            Table->Rules.bDry!=(Barren || Palette.Has(Family::Desert)) || (Barren && Table->bVegetated)) return false;
        ++Surface;
    }
    AddInfo(FString::Printf(TEXT("Hyper catalog: %d bodies mapped, %d solid surfaces"),Bodies,Surface));
    for (const auto& Entry:Data->GetArrayField(TEXT("stars")))
    {
        const auto& Row=Entry->AsObject();
        const auto StarSurvey=UHyperClimateLibrary::GetStellarSurvey(Row->GetStringField(TEXT("system")));
        if (StarSurvey.LuminosityClass==ESurveyLuminosity::Unknown ||
            StarSurvey.TemperatureK<=0. || StarSurvey.LuminositySolar<=0. ||
            StarSurvey.Designation!=Row->GetStringField(TEXT("designation"))) return false;
    }
    TestTrue(TEXT("Valtala classification"),
        UHyperClimateLibrary::GetStellarSurvey(TEXT("Jarnell System")).Designation==TEXT("G3 V"));
    const auto Home=UHyperClimateLibrary::GetPlanetSurvey(TEXT("Jarnell System"),TEXT("Jarnell"));
    TestTrue(TEXT("Class M reference world"),Home.Classification==EPlanetSurveyClass::M &&
        Home.MeanCelsius==15. && Home.RelativeFlux==1.);
    return Bodies>0 && Surface>0;
}
#endif
