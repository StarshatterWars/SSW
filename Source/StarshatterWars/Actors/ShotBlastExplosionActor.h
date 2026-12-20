#pragma once
#include "ExplosionActor.h"
#include "ShotBlastExplosionActor.generated.h"
UCLASS(Blueprintable, BlueprintType)
class STARSHATTERWARS_API AShotBlastExplosionActor : public AExplosionActor
{
 GENERATED_BODY()
public:
 AShotBlastExplosionActor();
 void StartFlash(float Scale, float UnitsPerMeter, EExplosionType Surface);
 void FadeFlash(double Seconds);
private:
 UPROPERTY() TObjectPtr<class UMaterialBillboardComponent> Glow;
 UPROPERTY() TObjectPtr<class UMaterialInterface> GlowMaterial;
 UPROPERTY(Transient) TObjectPtr<class UMaterialInstanceDynamic> GlowMID;
 float FlashTime = 0.f;
};
