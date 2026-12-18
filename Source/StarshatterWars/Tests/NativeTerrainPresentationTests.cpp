#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ScopedTestWorldContext.h"
#include "NativeTerrainActor.h"
#include "WSClimateTable.h"
#include "HyperSurfaceWeather.h"
#include "JanekRunwayClearanceComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Async/TaskGraphInterfaces.h"
#include "ProceduralMeshComponent.h"
#include "Terrain.h"
#include "TerrainRegion.h"
#include "StarSystem.h"
#include "OrbitalBody.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWHyperCatalog,"Starshatter.Terrain.HyperBiomeCatalog",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSSWHyperCatalog::RunTest(const FString&)
{
    using Family=HyperBiomes::EFamily;
    HyperBiomes::FPalette Shore;
    Shore.Add(TEXT("Grassland")); Shore.Add(TEXT("Aquatic"));
    TestTrue(TEXT("Open water does not authorize wetlands"),Shore.bOpenWater && Shore.bMeadow && !Shore.bMarsh);
    HyperBiomes::FPalette Marsh;
    Marsh.Add(TEXT("Wetland"));
    TestTrue(TEXT("Wetland mixes two families without spawning open water or dry meadow"),
        Marsh.Has(Family::Aquatic) && Marsh.Has(Family::Grassland) && Marsh.bMarsh && !Marsh.bOpenWater && !Marsh.bMeadow);
    TestTrue(TEXT("Alpine uses Tundra"),HyperBiomes::Match(TEXT("Alpine")).Has(Family::Tundra));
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
        ++Bodies;
        const auto Table=HyperPlanetClimate::BuildSurfaceTable(Row->GetStringField(TEXT("system")),Row->GetStringField(TEXT("body")));
        if (Gas) { if (Table) return false; continue; }
        if (!Table || Table->Rules.bMeadow!=Palette.bMeadow || Table->Rules.bMarsh!=Palette.bMarsh ||
            Table->Rules.bForest!=Palette.Has(Family::Forest) || Table->Rules.bUpland!=Palette.Has(Family::Tundra) ||
            Table->Rules.bDry!=(Barren || Palette.Has(Family::Desert)) || (Barren && Table->bVegetated)) return false;
        ++Surface;
    }
    AddInfo(FString::Printf(TEXT("Hyper catalog: %d bodies mapped, %d solid surfaces"),Bodies,Surface));
    return Bodies>0 && Surface>0;
}
#endif
