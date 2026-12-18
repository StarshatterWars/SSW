#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "PlanetFront.h"
#include "TerrainRegion.h"
#include "OrbitalBody.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGlobalFrontTest, "Starshatter.Terrain.GlobalFront",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGlobalFrontTest::RunTest(const FString&)
{
    constexpr double R = 6371000.;
    const auto At = [](FVector P, double Time)
    {
        return PlanetFront::Evaluate(12451, P, 6371000., Time, .7, 18., .21, .5, 100., false);
    };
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
    Weather WeatherModel;
    WeatherModel.ApplyState(Weather::STORM);
    TestTrue(TEXT("Storm affects simulation visibility"),WeatherModel.Visibility()<1. && WeatherModel.Ceiling()>0.);
    WeatherModel.ApplyState(Weather::CLEAR);
    TestEqual(TEXT("Visibility recovers"),WeatherModel.Visibility(),1.);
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
    Site->RefreshWeather(FVector2D(200000.,50000.),542.);
    TestTrue(TEXT("Crossing sectors refreshes the forecast"),Site->FrontStrength()!=Strength);
    return true;
}
#endif
