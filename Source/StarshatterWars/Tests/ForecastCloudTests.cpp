#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "HyperCloudController.h"
#include "PlanetFront.h"
#include "SurfaceIce.h"
#include "AirfieldATIS.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FForecastColumnTest,"Starshatter.Terrain.CloudColumn",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FForecastColumnTest::RunTest(const FString&)
{
    using namespace ForecastClouds;
    using P=ESurfacePrecipitation;
    const auto C=Generate(Weather::OVERCAST,.78,.85,.5,.66);
    TestEqual(TEXT("Low, middle and high layers"),C.Count,3);
    for (int32 I=0;I<C.Count;++I)
    {
        const auto& L=C.Layers[I];
        TestTrue(TEXT("Cloud interior"),C.Density(L.BaseAGL+.4f*L.Depth)>0.f);
        if (I>0) TestTrue(TEXT("Clear between decks"),C.Density(L.BaseAGL-100.f)==0.f);
    }
    const auto Storm=Generate(Weather::STORM,.92,.94,.4,.9);
    FPlanetClimateSample S;
    S.Precipitation=P::HeavyRain;
    S.TemperatureCelsius=20.;
    TestTrue(TEXT("Rain in flight"),AtAltitude(S,Storm,1650.)==P::HeavyRain);
    TestTrue(TEXT("Cold layer above freezing level"),AtAltitude(S,Storm,4800.)==P::Snow);
    TestTrue(TEXT("Dry above storm"),AtAltitude(S,Storm,Storm.Top+100.)==P::None);
    TestTrue(TEXT("Cirrus does not rain"),AtAltitude(S,Generate(Weather::HIGH_CLOUDS,.2,.3,.6,0.),200.)==P::None);
    PlanetFront::FSample Sample;
    Sample.WindMps=FVector(6.,0.,-2.);
    Sample.UpperWindMps=FVector(-10.,0.,35.);
    Weather W;
    W.ApplyForecast(Sample,false);
    TestTrue(TEXT("Surface east/north axes"),WindUE(W,0.).Equals(FVector(-2.,6.,0.)));
    TestTrue(TEXT("Winds can reverse at altitude"),WindUE(W,11000.).Equals(FVector(35.,-10.,0.)));
    const auto Low=UHyperCloudController::WindControls(W,Generate(Weather::FOG,.5,.8,0.,0.));
    const auto High=UHyperCloudController::WindControls(W,Generate(Weather::HIGH_CLOUDS,.5,.4,.28,0.));
    TestTrue(TEXT("Material wind follows height"),Low.R<0 && Low.G>0 && High.R>0 && High.G<0);
    TestEqual(TEXT("Air at runway"),AltitudeWeather::OutsideAir(-8.,0.),-8.);
    TestEqual(TEXT("Two kilometres above runway"),AltitudeWeather::OutsideAir(20.,2000.),7.);
    TestTrue(TEXT("Warm valley below snowline"),AltitudeWeather::Encode(200.)<AltitudeWeather::SnowLine(14.,200.));
    TestTrue(TEXT("Cold ridge above snowline"),AltitudeWeather::Encode(4200.)>AltitudeWeather::SnowLine(14.,200.));
    TestTrue(TEXT("Rock faces and arid ground shed snow"),AltitudeWeather::Retention(.2,1.)==0. && AltitudeWeather::Retention(1.,.05)==0.);
    TestTrue(TEXT("Snow persists then melts"),AltitudeWeather::Accumulate(.5,.7,-4.,true,3600.)>.5 &&
        AltitudeWeather::Accumulate(.5,.7,10.,false,3600.)<.5);
    SurfaceIce::FState Fresh,Sea;
    Fresh.Update(0.,-1.,false);
    Sea.Update(0.,-1.,true);
    Fresh.Update(86400.,-1.,false);
    Sea.Update(86400.,-1.,true);
    TestTrue(TEXT("Thin fresh ice, liquid sea"),Fresh.Thickness>0 && !Fresh.Solid && Sea.Thickness==0.);
    Fresh.Update(4.*86400.,-12.,false);
    TestTrue(TEXT("Sustained cold solidifies ice"),Fresh.Solid);
    Fresh.Update(10.*86400.,12.,false);
    TestTrue(TEXT("Thaw removes support"),!Fresh.Solid && Fresh.Thickness==0.);
    TestTrue(TEXT("Exclude shore and dry ground"),SurfaceIce::Wet(24.,30.,false) && !SurfaceIce::Wet(31.,30.,false)
        && SurfaceIce::Wet(30.,30.,true) && !SurfaceIce::Wet(32.,30.,true));
    TestEqual(TEXT("Southbound air comes from north"),AirfieldATIS::WindLine(FVector(-10.,0.,0.)),FString(TEXT("WIND 360 / 19 KT")));
    TestEqual(TEXT("Calm report"),AirfieldATIS::WindLine(FVector::ZeroVector),FString(TEXT("WIND CALM")));
    Sample.State=Weather::STORM;
    Sample.Cloud=.95;
    Sample.Humidity=.9;
    W.ApplyForecast(Sample,false);
    S.WeatherState=Weather::STORM;
    const auto Report=AirfieldATIS::Bulletin(W,S);
    TestTrue(TEXT("Report includes storm base AGL"),Report.Num()>=4 && Report[3].StartsWith(TEXT("CB ")) && Report[3].EndsWith(TEXT(" M AGL")));
    return true;
}
#endif
