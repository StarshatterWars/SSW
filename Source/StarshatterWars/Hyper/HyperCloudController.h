#pragma once
#include "CoreMinimal.h"
#include "ForecastClouds.h"
#include "HyperCloudController.generated.h"

UCLASS(Transient)
class UHyperCloudController final : public UObject
{
    GENERATED_BODY()
public:
    void Configure(class UMaterialInstanceDynamic* Material,const Weather& Forecast,const ForecastClouds::FColumn& Column);
    void UpdateStorm(double Seconds,double AGL,bool bActive);
    void ResetStorm();
    static FLinearColor WindControls(const Weather& Forecast,const ForecastClouds::FColumn& Column);
private:
    UPROPERTY(Transient) TObjectPtr<class UMaterialInstanceDynamic> WeatherClouds;
    UPROPERTY(Transient) TObjectPtr<class UTexture2D> HeightProfile;
    UPROPERTY(Transient) TObjectPtr<class UAudioComponent> Thunder;
    UPROPERTY(Transient) TObjectPtr<class UAudioComponent> Rumble;
    FRandomStream StormMix;
    double RumbleWait=0.;
    float NextGain=0.f,NextPitch=0.f;
    ForecastClouds::FColumn ProfileColumn{};
    uint32 ProfileKey=0;
    double FlashWait=0.,ThunderWait=-1.,FlashRemaining=0.;
};
