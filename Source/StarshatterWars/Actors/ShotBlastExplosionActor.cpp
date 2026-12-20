#include "ShotBlastExplosionActor.h"
#include "Components/MaterialBillboardComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

namespace { constexpr float DetonationDuration = .32f; }

AShotBlastExplosionActor::AShotBlastExplosionActor()
{
    ExplosionType = EExplosionType::SHOT_BLAST;
    VisualScale = .025f;
    FallbackLifetime = .8f;
    Glow = CreateDefaultSubobject<UMaterialBillboardComponent>(TEXT("DetonationGlow"));
    Glow->SetupAttachment(EffectRoot);
    Glow->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Glow->SetGenerateOverlapEvents(false);
    Glow->SetCastShadow(false);
    Glow->SetVisibility(false);
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(
        TEXT("/Game/Models/Weapons/Bolt/Shared/M_BoltGlow.M_BoltGlow"));
    GlowMaterial = Material.Object;
}

void AShotBlastExplosionActor::StartFlash(float Scale, float UnitsPerMeter, EExplosionType Surface)
{
    Glow->SetVisibility(false);
    FlashTime = 0.f;
    // Suppress routine bolt expiry and small contact sparks on pooled reuse.
    if (Scale < 10.f || !GlowMaterial) return;
    if (!GlowMID)
    {
        GlowMID = UMaterialInstanceDynamic::Create(GlowMaterial, this);
    }
    // Reset on reuse. Airbursts are amber, shield contacts blue and hull hits red.
    const FLinearColor Color = Surface == EExplosionType::SHIELD_FLASH ? FLinearColor(.08f,.42f,1.f) :
        Surface == EExplosionType::HULL_FLASH ? FLinearColor(1.f,.035f,.01f) : FLinearColor(1.f,.32f,.05f);
    GlowMID->SetVectorParameterValue(TEXT("BoltColor"), Color);
    // Material billboard half extents are world units, independent of actor scale.
    FMaterialSpriteElement Sprite;
    Sprite.Material = GlowMID;
    Sprite.BaseSizeX = Sprite.BaseSizeY = UnitsPerMeter * FMath::Min(175.f, Scale * 7.f);
    Glow->SetElements({Sprite});
    FlashTime = DetonationDuration;
    FadeFlash(0.);
    Glow->SetVisibility(true);
}

void AShotBlastExplosionActor::FadeFlash(double Seconds)
{
    if (FlashTime <= 0.f) return;
    FlashTime = FMath::Max(0.f, FlashTime - float(Seconds));
    if (FlashTime <= 0.f) Glow->SetVisibility(false);
    else GlowMID->SetScalarParameterValue(TEXT("GlowIntensity"),
        18.f * FMath::Square(FlashTime / DetonationDuration));
}
