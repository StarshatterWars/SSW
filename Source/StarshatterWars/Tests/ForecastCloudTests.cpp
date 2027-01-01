#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "HyperCloudController.h"
#include "PlanetFront.h"
#include "SurfaceIce.h"
#include "AirfieldATIS.h"
#include "SolarHeating.h"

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
    TestEqual(TEXT("First issue"),AirfieldATIS::Information(0),FString(TEXT("Alpha")));
    TestEqual(TEXT("Twenty sixth issue"),AirfieldATIS::Information(25),FString(TEXT("Zulu")));
    TestEqual(TEXT("Continuous cycle"),AirfieldATIS::Information(26),FString(TEXT("Alpha")));
    const double June=FMath::DegreesToRadians(23.44);
    TestTrue(TEXT("North and south seasons are reversed"),SolarHeating::Daily(.8,June)>SolarHeating::Daily(-.8,June)
        && SolarHeating::Daily(.8,June)==SolarHeating::Daily(-.8,-June));
    TestTrue(TEXT("Polar winter"),SolarHeating::Daily(-1.5,June)==0.);
    TestTrue(TEXT("Equinox baseline"),FMath::Abs(SolarHeating::Seasonal(.8,0.,.18,255.))<1.e-8);
    Weather::FForcing Vacuum{12,3000000.,8900.,.00002,.7,18.,.2,FVector::ForwardVector,false};
    Vacuum.DatumHpa=0.;
    const auto NoAir=Weather::ForecastAt(Vacuum,FVector::ForwardVector);
    TestTrue(TEXT("Airless body has no wind or clouds"),NoAir.WindMps.IsZero() && NoAir.Cloud==0. && NoAir.State==Weather::CLEAR);
    const auto Warm=FieldPressure::Lift(.6,20.,1013.,30.,1013.);
    const auto Cold=FieldPressure::Lift(.6,20.,1013.,5.,900.);
    TestTrue(TEXT("Warming reduces RH"),Warm.Relative>0. && Warm.Relative<.6);
    TestTrue(TEXT("Lifting and cooling makes condensate"),Cold.Relative==1. && Cold.CondensedKgPerKg>0.);
    TestTrue(TEXT("Water conserved"),FMath::IsNearlyEqual(Warm.VapourKgPerKg,Cold.VapourKgPerKg+Cold.CondensedKgPerKg,1.e-9));
    const auto Standard=FieldPressure::Calculate(9.80665,6371000.,1000.,8.5,1013.25,287.05,0.);
    TestTrue(TEXT("Station pressure at 1000 m"),FMath::Abs(Standard.StationHpa-898.8)<.2);
    TestTrue(TEXT("Pressure reduced to datum"),FMath::Abs(Standard.InchesHg()-29.92)<.01);
    TArray<FString> Takes;
    const auto ATISLines=AirfieldATIS::Transmission(W,S,Standard,3600,1,TEXT("Runway 31"),Takes);
    TestTrue(TEXT("Request issues altimeter and runway"),Takes.Contains(TEXT("altimeter")) && Takes.Contains(TEXT("runway")) && ATISLines.Contains(TEXT("ALT 29.92 INHG")));
    AirfieldATIS::Transmission(W,S,{},0,0,TEXT(""),Takes);
    TestTrue(TEXT("No fictitious airless altimeter"),Takes.Contains(TEXT("altimeter_unavailable")) && !Takes.Contains(TEXT("wind")));
    const auto JanekSurvey=UHyperClimateLibrary::GetPlanetSurvey(TEXT("Janus"),TEXT("Janek"));
    TestTrue(TEXT("Baked Janek atmosphere"),JanekSurvey.AtmosphereType==EAtmosphereType::Standard && JanekSurvey.SolarHourSeconds>0.);
    const auto VolanteSurvey=UHyperClimateLibrary::GetPlanetSurvey(TEXT("Trocanther"),TEXT("Volante"));
    TestTrue(TEXT("Volante exterior and pressure domes"),VolanteSurvey.bRequiresSealedHabitat && VolanteSurvey.DatumHpa>0.);
    TestTrue(TEXT("Report includes storm base AGL"),Report.Num()>=4 && Report[3].StartsWith(TEXT("CB ")) && Report[3].EndsWith(TEXT(" M AGL")));
    return true;
}
#endif
