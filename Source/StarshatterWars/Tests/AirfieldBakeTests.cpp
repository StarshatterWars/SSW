#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Terrain.h"
#include "TerrainRegion.h"
#include "StarSystem.h"
#include "OrbitalBody.h"
#include "HyperBiomes.h"
#include "HyperPlanetClimate.h"
#include "JanekSurfaceGrade.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"

namespace
{
    class FUncachedGround : public Terrain
    {
    public:
        explicit FUncachedGround(TerrainRegion* Region):Terrain(Region) { Airfields.Reset(); }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAirfieldBakeTest,"Starshatter.Terrain.AirfieldBakes",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FAirfieldBakeTest::RunTest(const FString&)
{
    using B=FAirfieldBake;
    const bool Write=FParse::Param(FCommandLine::Get(),TEXT("SSWBakeAirfields"));
    const FString Catalog=FPaths::ProjectContentDir()/TEXT("GameData/Galaxy/terrain_regions.json");
    FString Json;
    TSharedPtr<FJsonObject> Root;
    if (!FFileHelper::LoadFileToString(Json,*Catalog) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root)) return false;
    for (const auto& Site:B::Sites)
    {
        TSharedPtr<FJsonObject> Row;
        for (const auto& V:Root->GetArrayField(TEXT("regions")))
            if (V->AsObject()->GetStringField(TEXT("name"))==Site.Region) { Row=V->AsObject(); break; }
        if (!TestTrue(Site.Region,Row.IsValid())) return false;
        const FString Sys=Row->GetStringField(TEXT("system")),Body=Row->GetStringField(TEXT("parent"));
        StarSystem System(TCHAR_TO_UTF8(*Sys),FVector::ZeroVector);
        auto* Planet=new OrbitalBody(&System,TCHAR_TO_UTF8(*Body),Orbital::PLANET,6e24,5.4e6,1e11);
        System.AddBody(Planet);
        auto* Surface=static_cast<TerrainRegion*>(System.LoadTerrainRegion(Catalog,TCHAR_TO_UTF8(Site.Region),Planet));
        if (!TestNotNull(Site.Region,Surface)) return false;
        FUncachedGround Source(Surface);
        Source.BuildTerrain();
        if (!TestTrue(Site.Name,Source.HasHeightfield())) return false;
        const double Datum=Source.Height(Site.X,Site.Z);
        Source.RegisterRunway(FVector(Site.X,Datum,Site.Z));
        if (FString(Site.Name)==TEXT("Tiger") || FString(Site.Name)==TEXT("Radix"))
        {
            bool Clear=true;
            for (int32 J=-23000;J<=23000;J+=250)
            for (int32 I=-23000;I<=23000;I+=250)
            {
                const int32 D=FMath::Max(FMath::Abs(I),FMath::Abs(J));
                Clear &= Source.Height(Site.X+I,Site.Z+J)<=Datum+.085*FMath::Max(0,D-8400)+.01;
            }
            TestTrue(TEXT("Scaled mountain approach envelope"),Clear);
        }
        TArray<uint8> Data;
        TSet<FName> Biomes;
        int32 Active=0;
        for (int32 J=-B::Radius;J<=B::Radius;J+=B::Step)
        for (int32 I=-B::Radius;I<=B::Radius;I+=B::Step)
        {
            const double X=Site.X+I,Z=Site.Z+J,H=Source.Height(X,Z);
            const double Slope=FVector2D(Source.Height(X+32,Z)-H,Source.Height(X,Z+32)-H).Size()/32.;
            const auto Climate=HyperPlanetClimate::Sample(Sys,Body,Site.Region,{X,Z},H,Slope,12.,0.,Weather::CLEAR);
            const auto Index=[](FName Name){return HyperBiomes::Definitions().IndexOfByPredicate([Name](const auto& D){return D.Name==Name;});};
            const int32 A=Index(Climate.Biome),C=Index(Climate.NeighborBiome);
            if (A<0 || C<0 || !FMath::IsFinite(H)) { AddError(Site.Name); return false; }
            Biomes.Add(Climate.Biome);
            B::FCell Cell{float(H),uint8(A),uint8(C),uint8(FMath::RoundToInt(255.*Climate.NeighborWeight)),0};
            if (FMath::Max(FMath::Abs(I),FMath::Abs(J))>JanekSurfaceGrade::BaseExclusionHalfWidth && Slope<.65)
                Cell.Density=uint8(FMath::Lerp(double(B::Density(A)),double(B::Density(C)),Climate.NeighborWeight));
            if (Cell.Density) ++Active;
            Data.Append(reinterpret_cast<const uint8*>(&Cell),sizeof(Cell));
        }
        const uint32 CRC=FCrc::MemCrc32(Data.GetData(),Data.Num(),B::Signature(Site));
        Data.Append(reinterpret_cast<const uint8*>(&CRC),4);
        if (Write && !FFileHelper::SaveArrayToFile(Data,*B::Path(Site))) { AddError(Site.Name); return false; }
        B Loaded;
        if (!TestTrue(Site.Name,Loaded.Load(Site))) return false;
        TestTrue(TEXT("Saved cells match source"),!FMemory::Memcmp(Loaded.Cells.GetData(),Data.GetData(),Data.Num()-4));
        TestTrue(TEXT("Flat centre"),FMath::Abs(Loaded.Interpolate(Site.X,Site.Z)-Datum)<.01);
        TestTrue(TEXT("Clear apron"),Loaded.Find(Site.X,Site.Z)->Density==0);
        TestNull(TEXT("Procedural outside"),Loaded.Find(Site.X+B::Radius+1,Site.Z));
        AddInfo(FString::Printf(TEXT("%s datum %.3f, %d primary biomes, %d PCG cells"),Site.Name,Datum,Biomes.Num(),Active));
    }
    return true;
}
#endif
