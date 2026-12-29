#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SurfaceFlight.h"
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
    using namespace SurfaceFlight;
    TestTrue(TEXT("All fighter designs follow airfield traffic rules"),UsesFighterPattern(CLASSIFICATION::FIGHTER));
    TestTrue(TEXT("Attack craft share the fighter approach"),UsesFighterPattern(CLASSIFICATION::ATTACK));
    TestFalse(TEXT("Landing craft retain their own approach"),UsesFighterPattern(CLASSIFICATION::LCA));
    TestTrue(TEXT("Below traffic ceiling"), Restricted(2999.99,false));
    TestFalse(TEXT("At traffic ceiling"), Restricted(3000.,false));
    TestFalse(TEXT("Combat exemption"), Restricted(1200.,true));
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
        const FVector Threshold(Site.X,Datum+16.,Site.Z);
        // Exercise both traffic sides and rotate through the graded terrain envelope.
        for (int Angle=0; Angle<360; Angle+=45)
        {
            const FVector Axis = FVector(1.,0.,0.).RotateAngleAxis(Angle,FVector(0.,1.,0.));
            const FVector Start = Threshold + Axis*13000. + FVector(0.,1984.,0.);
            const auto Pattern = FPattern::Make(Start,Threshold,Threshold+Axis*6000.+FVector(Axis.Z,0.,-Axis.X)*2400.);
            TestTrue(Site.Name,LocalCircuit(Pattern.Base,Start,Threshold));
            TestFalse(Site.Name,LocalCircuit(Start,Start,Threshold));
            const FGlide Glide{Pattern.Join,Threshold,(Threshold-Start).GetSafeNormal(),95.4};
            bool ClearPath = true;
            for (int Sample=0; Sample<=100; ++Sample)
            {
                const double T = Sample*.01;
                const FVector P = Glide.Position(Glide.Duration()*T);
                const FVector Q = FMath::Lerp(Pattern.Base,Pattern.Join,T);
                ClearPath &= P.Y >= Source.Height(P.X,P.Z) && Q.Y >= Source.Height(Q.X,Q.Z)+100.;
            }
            TestTrue(Site.Name,ClearPath);
            TestTrue(TEXT("No snap at join"),Glide.Position(0.).Equals(Pattern.Join,.001));
            TestTrue(TEXT("Ends at threshold"),Glide.Position(Glide.Duration()).Equals(Threshold,.001));
            const FVector V = (Threshold-Glide.Position(Glide.Duration()-.01))/.01;
            TestTrue(TEXT("Flare finishes level"),FMath::Abs(V.Y)<.1 && (V|-Axis)>45.);
            // Exercise an offset intercept, gear clearance and a partial touchdown step.
            const FGlide OffsetGlide{Pattern.Join + FVector(Axis.Z,0.,-Axis.X)*900.,Threshold,
                Glide.Axis,95.4,(Pattern.Join-Pattern.Base).GetSafeNormal()};
            for (double Dt : {1./15.,1./60.})
            {
                double Cursor=0., Speed=OffsetGlide.Entry, Acceleration=0.;
                FVector Previous=OffsetGlide.From;
                bool Smooth=true;
                for (int Frame=0; Cursor<OffsetGlide.Duration() && Frame<9000; ++Frame)
                {
                    const auto Step=OffsetGlide.Advance(Cursor,Dt,30.);
                    if (Step.AirSeconds<=0. || Step.Cursor<=Cursor) { Smooth=false; break; }
                    const double Actual=FVector::Distance(Previous,Step.Point)/Step.AirSeconds;
                    const double Rate=(Actual-Speed)/Dt;
                    Smooth &= Rate<=.001 && Rate>=-3. && FMath::Abs(Rate-Acceleration)<1.*Dt;
                    Acceleration=Rate;
                    Speed=Actual;
                    Previous=Step.Point;
                    Cursor=Step.Cursor;
                }
                TestTrue(TEXT("Smooth guided speed through touchdown"),Smooth &&
                    Previous.Equals(Threshold+FVector(0.,30.,0.),.001) && FMath::Abs(Speed-50.)<.001 && FMath::Abs(Acceleration)<.001);
            }
        }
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
