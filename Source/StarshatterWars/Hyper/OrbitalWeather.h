#pragma once
#include "PlanetFront.h"
#include "Engine/Texture2D.h"

namespace OrbitalWeather
{
    constexpr int32 Width = 512, Height = 256;
    struct FInput
    {
        uint32 Seed;
        double Radius, Time, Rate, Humidity, Celsius, Declination;
        FVector Sun;
        bool bDust;
    };

    inline TArray<uint8> Raster(const FInput& Input)
    {
        const PlanetFront::FSystems Systems(Input.Seed,Input.Time,Input.Rate);
        TArray<uint8> Pixels;
        Pixels.SetNumUninitialized(Width*Height*4);
        for (int32 Y=0; Y<Height; ++Y)
        {
            const double Angle = (Y+.5)*UE_DOUBLE_PI/Height;
            const double Ring = FMath::Sin(Angle), Z = FMath::Cos(Angle);
            for (int32 X=0; X<Width; ++X)
            {
                const double L = ((X+.5)/Width-.5)*UE_DOUBLE_TWO_PI;
                const FVector P(Ring*FMath::Cos(L), Ring*FMath::Sin(L), Z);
                const auto Sample = PlanetFront::Evaluate(Input.Seed,P,Input.Radius,Input.Time,
                    Input.Humidity,Input.Celsius,Input.Declination,
                    FMath::Max(0.,FVector::DotProduct(P,Input.Sun)),0.,Input.bDust,Input.Rate,&Systems);
                const auto Texture=[](const FVector& Parcel)
                {
                    return .32*FMath::PerlinNoise3D(Parcel*13.) + .22*FMath::PerlinNoise3D(Parcel*30.) +
                        .14*FMath::PerlinNoise3D(Parcel*69.) + .08*FMath::PerlinNoise3D(Parcel*131.);
                };
                const double Weight=Sample.WesterlyWeight;
                const double Detail=Weight<=0. ? Texture(Sample.Parcel) : Weight>=1. ? Texture(Sample.WesterlyParcel) :
                    FMath::Lerp(Texture(Sample.Parcel),Texture(Sample.WesterlyParcel),Weight);
                const double Density = .60*Sample.Cloud + .12*Sample.Strength + .23*Sample.Spiral +
                    (Input.bDust ? 0. : .24*Sample.Cirrus) + Detail*(1.-.43*Sample.Spiral);
                const double Opacity = FMath::SmoothStep(.32,.88,Density);
                const uint8 Value = uint8(255.*FMath::Sqrt(Opacity*(Input.bDust ? .39 : .86)));
                uint8* Dest = Pixels.GetData()+4*(Y*Width+X);
                Dest[0]=Dest[1]=Dest[2]=Value;
                Dest[3]=255;
            }
        }
        return Pixels;
    }

    inline UTexture2D* MakeTexture(const TArray<uint8>& Pixels)
    {
        UTexture2D* Texture = UTexture2D::CreateTransient(Width,Height,PF_B8G8R8A8,NAME_None,Pixels);
        if (Texture)
        {
            Texture->AddressX = TA_Wrap;
            Texture->AddressY = TA_Clamp;
            Texture->Filter = TF_Bilinear;
            Texture->SRGB = true;
            Texture->UpdateResource();
        }
        return Texture;
    }
}
