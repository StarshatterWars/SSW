#include "SystemSceneBuilder.h"
#include "RegionalWeather.h"
#include "OrbitalWeather.h"
#include "OrbitalBody.h"
#include "BodyRotation.h"
#include "StarSystem.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "WorldScapeRoot.h"
#include "HyperPlanetClimate.h"
#include "Async/Async.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Misc/Crc.h"

struct FOrbitalWeatherView
{
    TWeakObjectPtr<UStaticMeshComponent> Shell;
    TWeakObjectPtr<UMaterialInstanceDynamic> Material;
    TWeakObjectPtr<UTexture2D> Texture;
    TFuture<TArray<uint8>> Pending;
    FString Requested, Displayed, SeasonBody;
    double SeasonTime = 0., Declination = 0., OrbitalDelta=0.;
    double RequestedAt = 0., DisplayedAt = 0.;
};

void ASystemSceneBuilder::HideOrbitalWeather()
{
    if (WeatherView && WeatherView->Shell.IsValid()) WeatherView->Shell->SetVisibility(false);
}

void ASystemSceneBuilder::UpdateOrbitalWeather(const FVector& Eye, const FVector& Forward)
{
    if (GetNetMode()==NM_DedicatedServer || !FApp::CanEverRender()) return;
    const OrbitalBody* Target = nullptr;
    FPlanetSurvey Survey;
    FVector Center = FVector::ZeroVector;
    FString Key, Lights;
    bool bClouds = false;
    const auto* Env=GetEnvironmentSubsystem();
    double Radius = 0., Best = .012;
    bool bFixed = false;
    const FVector View = Forward.GetSafeNormal();
    for (const auto& Pair : RuntimeBodyMap)
    {
        const auto* Body = Pair.Value;
        if (!Body || (Body->GetType()!=Orbital::PLANET && Body->GetType()!=Orbital::MOON) || !Body->System() || Body->Radius()<=0.) continue;
        const auto* Ref = BodyActorMap.Find(Pair.Key);
        AActor* Proxy = Ref ? Ref->Get() : nullptr;
        if (!Proxy) continue;
        AActor* Visible = Proxy==FocusedWorldProxy.Get() ? FocusedWorldScape.Get() : Proxy;
        if (!IsValid(Visible) || Visible->IsHidden()) continue;
        const auto* Globe = Cast<AWorldScapeRoot>(Visible);
        double R = 0.;
        if (Globe) R = Globe->PlanetScale;
        else if (const double* Base = MissionBodyRadii.Find(Proxy))
        {
            const FTransform* Original = MissionBodyTransforms.Find(Proxy);
            if (!Original || Original->GetScale3D().IsNearlyZero()) continue;
            R = *Base * Proxy->GetActorScale3D().Size()/Original->GetScale3D().Size();
        }
        const FVector Delta = Visible->GetActorLocation()-Eye;
        const double D = Delta.Size();
        if (R<=0. || D<=R*1.004 || R/D<=Best || FVector::DotProduct(Delta,View)<-R) continue;
        FString SystemName(UTF8_TO_TCHAR(Body->System()->GetName()));
        SystemName.RemoveFromEnd(TEXT(" System"));
        const FString Name(UTF8_TO_TCHAR(Body->GetName()));
        const auto Data = UHyperClimateLibrary::GetPlanetSurvey(SystemName,Name);
        using E = EPlanetSurveyClass;
        const bool bMoon=Body->GetType()==Orbital::MOON;
        const bool bWeather=Data.DatumHpa>0. && !bMoon && (Data.Classification==E::M || Data.Classification==E::L ||
            Data.Classification==E::H || Data.Classification==E::K || (Data.Classification==E::P && Data.MeanHumidity>.1));
        FString Mask;
        if (Env && bMoon)
        {
            const auto* Row=Env->FindMoonMapByName(Name);
            if (Row && !Row->Locations.IsEmpty())
                Mask=TEXT("ssw_")+Name.ToLower().Replace(TEXT(" "),TEXT("_"))+TEXT("_sites");
        }
        else if (Env)
        {
            if (const auto* Row=Env->FindPlanetMapByName(Name)) Mask=Row->Lights;
        }
        if (!bWeather && Mask.IsEmpty()) continue;
        bClouds=bWeather;
        Lights=MoveTemp(Mask);
        Target=Body;
        Survey=Data;
        Radius=R;
        Best=R/D;
        Center=Visible->GetActorLocation();
        Key=SystemName+TEXT("/")+Name;
        bFixed=Globe!=nullptr;
    }
    if (!Target || !Target->Primary()) { HideOrbitalWeather(); return; }
    if (!WeatherView) WeatherView=MakeShared<FOrbitalWeatherView>();
    auto& State=*WeatherView;
    if (!State.Shell.IsValid())
    {
        auto* Sphere=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        auto* Parent=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Game/M_OrbitalWeather.M_OrbitalWeather"));
        if (!Sphere || !Parent) return;
        auto* Shell=NewObject<UStaticMeshComponent>(this);
        Shell->SetMobility(EComponentMobility::Movable);
        Shell->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Shell->SetGenerateOverlapEvents(false);
        Shell->SetCanEverAffectNavigation(false);
        Shell->SetCastShadow(false);
        Shell->SetStaticMesh(Sphere);
        Shell->SetVisibility(false);
        Shell->SetAbsolute(true,true,true);
        AddInstanceComponent(Shell);
        Shell->RegisterComponent();
        State.Shell=Shell;
        State.Material=Shell->CreateDynamicMaterialInstance(0,Parent);
        State.Displayed.Reset();
    }
    auto* Shell=State.Shell.Get();
    auto* Material=State.Material.Get();
    if (!Shell || !Material) return;
    const auto* Shared=FRegionalWeather::Find(Key,GetWorld());
    const double Now=Shared ? Shared->Seconds : StarSystem::GetStardate();
    const double Rate=Target->Rotation()>0. ? UE_DOUBLE_TWO_PI/Target->Rotation() : 0.;
    const auto* Planet=Target->GetType()==Orbital::MOON ? Target->Primary() : Target;
    const auto* Star=Planet->Primary();
    if (!Star) { HideOrbitalWeather(); return; }
    // WorldScape pins surface sites. In that frame the sun must travel
    // around the globe even though the texture stays fixed to the terrain.
    const double Spin=BodyRotation::Phase(*Target,Now);
    const double Phase=bFixed ? 0. : Spin;
    const FVector Equatorial=BodyRotation::EquatorialSun(Star->Location()-Planet->Location(),
        Planet->InclinationRadians(),Planet->Retrograde() ? -Target->Tilt() : Target->Tilt());
    if (State.SeasonBody!=Key || FMath::Abs(Now-State.SeasonTime)>=300.)
    {
        State.SeasonBody=Key;
        State.SeasonTime=Now;
        const auto Year=HyperPlanetClimate::SolarYear(Target,Now);
        State.Declination=Year.Declination;
        State.OrbitalDelta=Survey.Response*Survey.EquilibriumK*(FMath::Sqrt(FMath::Sqrt(Year.FluxRatio))-1.);
    }
    const double Declination=Shared ? Shared->Declination : State.Declination;
    const double Longitude=FMath::Atan2(Equatorial.Y,Equatorial.X)-Spin;
    const FVector BodySun=Shared ? Shared->Sun : FVector(FMath::Cos(Longitude)*FMath::Cos(Declination),
        FMath::Sin(Longitude)*FMath::Cos(Declination),FMath::Sin(Declination));
    const FVector Light=FQuat(FVector::UpVector,Phase).RotateVector(BodySun);
    if (State.Pending.IsValid() && State.Pending.IsReady())
    {
        auto Pixels=State.Pending.Get();
        State.Pending=TFuture<TArray<uint8>>();
        if (State.Requested==Key && FMath::Abs(Now-State.RequestedAt)<600.)
        {
            if (auto* Texture=State.Texture.Get())
            {
                auto* Upload=new TArray<uint8>(MoveTemp(Pixels));
                static const FUpdateTextureRegion2D Whole(0,0,0,0,OrbitalWeather::Width,OrbitalWeather::Height);
                Texture->UpdateTextureRegions(0,1,&Whole,OrbitalWeather::Width*4,4,Upload->GetData(),
                    [Upload](uint8*,const FUpdateTextureRegion2D*){delete Upload;});
            }
            else State.Texture=OrbitalWeather::MakeTexture(Pixels);
            if (State.Texture.IsValid())
            {
                Material->SetTextureParameterValue(TEXT("WeatherMap"),State.Texture.Get());
                UTexture2D* Mask=nullptr;
                if (!Lights.IsEmpty())
                {
                    const auto Path=FString::Printf(TEXT("/Game/GameData/Galaxy/PlanetMaterials/%s.%s"),*Lights,*Lights);
                    Mask=LoadObject<UTexture2D>(nullptr,*Path);
                }
                Material->SetScalarParameterValue(TEXT("SettlementLights"),Mask ? 1.f : 0.f);
                if (Mask) Material->SetTextureParameterValue(TEXT("LightsTexture"),Mask);
                State.Displayed=Key;
                State.DisplayedAt=State.RequestedAt;
            }
        }
    }
    if (!State.Pending.IsValid() && (State.Displayed!=Key || (bClouds && FMath::Abs(Now-State.DisplayedAt)>=300.)))
    {
        State.Requested=Key;
        State.RequestedAt=Now;
        const OrbitalWeather::FInput Input=Shared ? OrbitalWeather::FInput{
            Shared->Seed,Shared->Radius,Now,Shared->SpinRate,Shared->Humidity,Shared->Celsius+Shared->TemperatureDelta,
            Declination,BodySun,Shared->Dust,Shared->Pressure,Shared->Gravity,Shared->GasConstant,Shared->Celsius}
            : OrbitalWeather::FInput{FCrc::StrCrc32(*Key),Target->Radius(),Now,
            Target->Retrograde() ? -Rate : Rate, Survey.MeanHumidity, Survey.MeanCelsius+State.OrbitalDelta,
            Declination,BodySun,Survey.Classification==EPlanetSurveyClass::H,
            Survey.DatumHpa,Survey.GravityMps2,Survey.SpecificGasConstant,Survey.MeanCelsius};
        State.Pending=Async(EAsyncExecution::ThreadPool,[Input,bClouds,Response=Survey.Response,EquilibriumK=Survey.EquilibriumK]()
        {
            if (bClouds) return OrbitalWeather::Raster(Input,Response,EquilibriumK);
            TArray<uint8> Clear;
            Clear.SetNumZeroed(OrbitalWeather::Width*OrbitalWeather::Height*4);
            return Clear;
        });
    }
    if (State.Displayed!=Key) { HideOrbitalWeather(); return; }
    Material->SetScalarParameterValue(TEXT("Turns"),float(Phase/UE_DOUBLE_TWO_PI));
    Material->SetVectorParameterValue(TEXT("ToStar"),FLinearColor(Light.Y,-Light.X,Light.Z,1.));
    Shell->SetWorldTransform(FTransform(FQuat::Identity,Center,FVector(Radius*1.003/Shell->GetStaticMesh()->GetBounds().BoxExtent.X)));
    Shell->SetVisibility(true);
}
