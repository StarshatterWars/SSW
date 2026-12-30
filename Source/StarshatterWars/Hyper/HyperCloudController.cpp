#include "HyperCloudController.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "StarshatterAudioSubsystem.h"
#include "StarSystem.h"
#include "Components/AudioComponent.h"
#include "GameFramework/Actor.h"
#include "Engine/World.h"
#include "Sound/SoundBase.h"

// Hyper uses U for normalized height and V for cloud pattern variation.
// Reuse a small linear lookup across weather refreshes and world-origin shifts.
static void UploadCloudProfile(UMaterialInstanceDynamic& Material,TObjectPtr<UTexture2D>& Texture,
    uint32& LastKey,const ForecastClouds::FColumn& Column)
{
    constexpr int32 Width=256,Rows=32;
    if (!Column.Count || !FApp::CanEverRender()) return;
    TArray<uint8> Pixels;
    Pixels.SetNumUninitialized(Width*Rows);
    for (int32 Y=0;Y<Rows;++Y)
    {
        const float Variation=Y/float(Rows-1);
        for (int32 X=0;X<Width;++X)
        {
            const float H=FMath::Lerp(Column.Base,Column.Top,X/float(Width-1));
            float Density=0;
            for (int32 I=0;I<Column.Count;++I)
            {
                const auto& L=Column.Layers[I];
                const bool Tower=L.Type==ForecastClouds::EType::Cumulonimbus || L.Type==ForecastClouds::EType::Cumulus;
                const float Fraction=Tower ? .55f+.45f*Variation : .87f+.13f*Variation;
                Density=FMath::Max(Density,L.Density(L.BaseAGL+(H-L.BaseAGL)/Fraction)*(.75f+.25f*Variation));
            }
            Pixels[Y*Width+X]=uint8(FMath::RoundToInt(255.f*Density));
        }
    }
    const uint32 Key=FCrc::MemCrc32(Pixels.GetData(),Pixels.Num());
    if (Texture && Key==LastKey) return;
    if (!Texture)
    {
        Texture=UTexture2D::CreateTransient(Width,Rows,PF_G8,NAME_None,Pixels);
        if (!Texture) return;
        Texture->SRGB=false;
        Texture->AddressX=Texture->AddressY=TA_Clamp;
        Texture->Filter=TF_Bilinear;
        Texture->UpdateResource();
        Material.SetTextureParameterValue(TEXT("Layout_CloudHeightProfile"),Texture);
    }
    else
    {
        auto* Data=static_cast<uint8*>(FMemory::Malloc(Pixels.Num()));
        FMemory::Memcpy(Data,Pixels.GetData(),Pixels.Num());
        Texture->UpdateTextureRegions(0,1,new FUpdateTextureRegion2D(0,0,0,0,Width,Rows),Width,1,Data,
            [](uint8* Src,const FUpdateTextureRegion2D* Area){FMemory::Free(Src);delete Area;});
    }
    LastKey=Key;
}

FLinearColor UHyperCloudController::WindControls(const Weather& Forecast,const ForecastClouds::FColumn& Column)
{
    if (!Column.Count) return FLinearColor(0,0,0,0);
    const auto& Main=Column.Layers[0];
    const FVector Wind=ForecastClouds::WindUE(Forecast,Main.BaseAGL+.45*Main.Depth);
    const FVector Unit=Wind.GetSafeNormal();
    const float Speed=FMath::Clamp(float(Wind.Size()/20.),0.f,3.f);
    return FLinearColor(float(Unit.X),float(Unit.Y),Speed,Speed*.66f);
}

void UHyperCloudController::Configure(UMaterialInstanceDynamic* Material,const Weather& Forecast,
    const ForecastClouds::FColumn& Column)
{
    if (Material!=WeatherClouds)
    {
        ResetStorm();
        WeatherClouds=Material;
        HeightProfile=nullptr;
    }
    if (!Material || !Column.Count) return;
    // Compare the inputs before generating 8,192 texels. Wind remains independent.
    bool Changed=!HeightProfile || ProfileColumn.Base!=Column.Base ||
        ProfileColumn.Top!=Column.Top || ProfileColumn.Count!=Column.Count;
    for (int32 I=0; !Changed && I<Column.Count; ++I)
    {
        const auto& A=ProfileColumn.Layers[I];
        const auto& B=Column.Layers[I];
        Changed=A.Type!=B.Type || A.BaseAGL!=B.BaseAGL || A.Depth!=B.Depth || A.Coverage!=B.Coverage;
    }
    if (Changed)
    {
        UploadCloudProfile(*Material,HeightProfile,ProfileKey,Column);
        if (HeightProfile) ProfileColumn=Column;
    }
    Material->SetVectorParameterValue(TEXT("Layout_WindControls"),WindControls(Forecast,Column));
}

void UHyperCloudController::ResetStorm()
{
    if (Thunder) Thunder->Stop();
    if (Rumble) Rumble->Stop();
    if (Thunder && Rumble)
        UE_LOG(LogTemp,Verbose,TEXT("Storm stopped strike=%d rumble=%d"),
               int32(Thunder->IsPlaying()),int32(Rumble->IsPlaying()));
    RumbleWait=0.;
    if (WeatherClouds && FlashWait>0.)
    {
        WeatherClouds->SetScalarParameterValue(TEXT("StormClouds"),0.f);
        WeatherClouds->SetVectorParameterValue(TEXT("Storm_LightningColor"),FLinearColor(0,0,0,0));
    }
    FlashWait=FlashRemaining=0.;
    ThunderWait=-1.;
}

void UHyperCloudController::UpdateStorm(double Seconds,double AGL,bool bActive)
{
    if (!bActive || !WeatherClouds)
    {
        if (FlashWait>0.) ResetStorm();
        return;
    }
    if (FlashWait==0.)
    {
        WeatherClouds->SetScalarParameterValue(TEXT("StormClouds"),1.f);
        WeatherClouds->SetVectorParameterValue(TEXT("Storm_LightningColor"),FLinearColor(0,0,0,0));
        FlashWait=4.;
        StormMix.Initialize(FMath::FloorToInt(FMath::Fmod(StarSystem::GetStardate(),1000000.)));
        if (!Thunder && FApp::CanEverRender() && GetWorld() && GetWorld()->AllowAudioPlayback())
        {
            // The graph is a single event. Never loop a lightning crack at a fixed interval.
            auto* Sound=LoadObject<USoundBase>(nullptr,TEXT("/Game/Hyper/ResourcePack/Sounds/Weather/MS_SSW_Thunder.MS_SSW_Thunder"));
            if (Sound)
            {
                auto MakeVoice=[&]()
                {
                    auto* Voice=NewObject<UAudioComponent>(GetTypedOuter<AActor>());
                    Voice->bAutoActivate=false;
                    Voice->bAllowSpatialization=false;
                    Voice->SetSound(Sound);
                    Voice->RegisterComponent();
                    if (auto* Audio=UStarshatterAudioSubsystem::Get(Voice))
                        Audio->RouteAudioComponent(Voice,EStarshatterAudioChannel::Effects);
                    return Voice;
                };
                Thunder=MakeVoice();
                Rumble=MakeVoice();
                Rumble->SetLowPassFilterEnabled(true);
            }
        }
    }
    if (Seconds<=0.) return;
    // A quiet, filtered roll fills the spaces between strikes. Let the previous
    // tail finish, then leave a variable gap. No recurring per-frame RNG.
    if (Rumble && (RumbleWait-=Seconds)<=0. && !Rumble->IsPlaying())
    {
        Rumble->SetFloatParameter(TEXT("ThunderPitch"),StormMix.FRandRange(-8.f,-3.f));
        Rumble->SetLowPassFilterFrequency(StormMix.FRandRange(150.f,420.f));
        Rumble->FadeIn(2.5f,StormMix.FRandRange(.055f,.13f));
        RumbleWait=StormMix.FRandRange(9.f,20.f);
        UE_LOG(LogTemp,Verbose,TEXT("Storm rumble graph=%s playing=%d next=%.2fs"),
            *GetNameSafe(Rumble->Sound),int32(Rumble->IsPlaying()),RumbleWait);
    }
    if (ThunderWait>=0. && (ThunderWait-=Seconds)<=0.)
    {
        if (Thunder)
        {
            Thunder->SetVolumeMultiplier(NextGain);
            Thunder->SetFloatParameter(TEXT("ThunderPitch"),NextPitch);
            Thunder->Play();
            UE_LOG(LogTemp,Verbose,TEXT("Storm strike graph=%s playing=%d pitch=%.2f gain=%.3f"),
                *GetNameSafe(Thunder->Sound),int32(Thunder->IsPlaying()),NextPitch,NextGain);
        }
        ThunderWait=-1.;
    }
    if (FlashRemaining>0. && (FlashRemaining-=Seconds)<=0.)
        WeatherClouds->SetVectorParameterValue(TEXT("Storm_LightningColor"),FLinearColor(0,0,0,0));
    FlashWait-=Seconds;
    if (FlashWait<=0.)
    {
        // Seed effects independently of gameplay randomness.
        FRandomStream Stream(FMath::FloorToInt(FMath::Fmod(StarSystem::GetStardate(),1000000.)));
        FlashWait=Stream.FRandRange(14.f,26.f);
        FlashRemaining=.25;
        WeatherClouds->SetVectorParameterValue(TEXT("Storm_LightningColor"),FLinearColor(2.f,2.1f,2.45f,10.f));
        const double Range=Stream.FRandRange(550.f,2200.f);
        const double Height=FMath::Max(0.,AGL-5000.);
        const double Distance=FMath::Sqrt(Range*Range+Height*Height);
        ThunderWait=Distance/343.;
        NextGain=float(FMath::Clamp(800./Distance,.08,.85));
        NextPitch=StormMix.FRandRange(-2.5f,1.5f);
    }
}

