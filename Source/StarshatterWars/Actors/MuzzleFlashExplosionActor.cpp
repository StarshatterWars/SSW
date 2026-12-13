#include "MuzzleFlashExplosionActor.h"
#include "Misc/PackageName.h"
#include "Components/MaterialBillboardComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"
AMuzzleFlashExplosionActor::AMuzzleFlashExplosionActor(){ExplosionType=EExplosionType::NONE;VisualScale=.05f;FallbackLifetime=.1f;
 FlashGlow=CreateDefaultSubobject<UMaterialBillboardComponent>(TEXT("FlashGlow"));FlashGlow->SetupAttachment(EffectRoot);FlashGlow->SetCollisionEnabled(ECollisionEnabled::NoCollision);FlashGlow->SetCastShadow(false);
 static ConstructorHelpers::FObjectFinder<UMaterialInterface> M(TEXT("/Game/Models/Weapons/Bolt/Shared/M_BoltGlow.M_BoltGlow"));if(M.Succeeded())GlowMaterial=M.Object;
}
TSubclassOf<AExplosionActor> AMuzzleFlashExplosionActor::MuzzleClass()
{
 static TWeakObjectPtr<UClass> LoadedClass;
 if (!GIsEditor)
  if (UClass* Class = LoadedClass.Get()) return Class;
 const FString P=TEXT("/Game/Effects/Explosions/MuzzleFlashExplosion/BP_MuzzleFlashExplosion");
 UClass* Class = FPackageName::DoesPackageExist(P)
    ? LoadClass<AExplosionActor>(nullptr, *(P + TEXT(".BP_MuzzleFlashExplosion_C"))) : nullptr;
 if (!Class) Class = StaticClass();
 if (!GIsEditor) LoadedClass = Class;
 return Class;
}

void AMuzzleFlashExplosionActor::SetFlashAppearance(const FString& FlashId,float Scale)
{
 if(!GlowMaterial)return;
 const FString Id=FPaths::GetBaseFilename(FlashId).ToLower();FLinearColor Color=FLinearColor::White;
 if(Id==TEXT("flash1"))Color=FLinearColor(.15f,1,.25f);
 else if(Id==TEXT("flash2") || Id==TEXT("flash3"))Color=FLinearColor(.7f,.2f,1);
 else if(Id==TEXT("flash4") || Id==TEXT("flash6") || Id==TEXT("flash9"))Color=FLinearColor(1,.85f,.1f);
 else if(Id==TEXT("flash5"))Color=FLinearColor(1,.1f,.05f);
 else if(Id==TEXT("flash7"))Color=FLinearColor(.15f,.4f,1);
 if (!GlowMID)
 {
  GlowMID=UMaterialInstanceDynamic::Create(GlowMaterial,this);
  GlowMID->SetScalarParameterValue(TEXT("GlowIntensity"),6.f);
 }
 GlowMID->SetVectorParameterValue(TEXT("BoltColor"),Color);
 const float Size = 20.f * FMath::Abs(Scale);
 const auto& Elements = FlashGlow->Elements;
 if (Elements.Num() == 1 && Elements[0].Material == GlowMID &&
     Elements[0].BaseSizeX == Size && Elements[0].BaseSizeY == Size) return;
 FMaterialSpriteElement E;
 E.Material = GlowMID;
 E.BaseSizeX = E.BaseSizeY = Size;
 FlashGlow->SetElements({E});
}
