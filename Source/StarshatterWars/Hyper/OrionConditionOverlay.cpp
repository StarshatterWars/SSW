#include "../StarshatterWarsCharacter.h"

#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "HyperHealthComponent.h"
#include "PilotExposure.h"
#include "../System/SSWRuntimeSubsystem.h"
#include "Engine/GameInstance.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SOverlay.h"

void AStarshatterWarsCharacter::InitializeHyperOverlayAssets()
{
    static const ConstructorHelpers::FObjectFinder<UTexture2D> Blood(TEXT("/Game/Hyper/ResourcePack/UI_Elements/Screen_Effects/T_Blood_Spatter_Top"));
    static const ConstructorHelpers::FObjectFinder<UTexture2D> Sick(TEXT("/Game/Hyper/ResourcePack/UI_Elements/Screen_Effects/T_Poison_Splatter"));
    static const ConstructorHelpers::FObjectFinder<UTexture2D> Wet(TEXT("/Game/Hyper/ResourcePack/UI_Elements/Screen_Effects/T_water_splatter"));
    static const ConstructorHelpers::FObjectFinder<UTexture2D> Cold(TEXT("/Game/Hyper/ResourcePack/UI_Elements/Screen_Effects/T_Ice_Screen"));
    static const ConstructorHelpers::FObjectFinder<UTexture2D> Heat(TEXT("/Game/Hyper/ResourcePack/UI_Elements/Screen_Effects/T_sweat_screen"));
    HyperOverlayTextures = {Blood.Object, Sick.Object, Wet.Object, Cold.Object, Heat.Object};
}

float AStarshatterWarsCharacter::GetHyperOverlayOpacity(int32 Layer) const
{
    switch (Layer)
    {
    case 0: return PilotExposure::Opacity(Layer,HyperHealth->GetRecentDamage());
    case 1: return PilotExposure::Opacity(Layer,OrionSickness);
    case 2:
    {
        if (OrionWetness<=0.f) return 0.f;
        const auto* Runtime=GetGameInstance() ? GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>() : nullptr;
        const auto* Sample=Runtime ? Runtime->GetActiveGroundClimate() : nullptr;
        return PilotExposure::Opacity(Layer,PilotExposure::Droplets(OrionWetness,Sample,GetCharacterMovement()->IsSwimming()));
    }
    case 3: return PilotExposure::Opacity(Layer,OrionLocalCold);
    case 4: return PilotExposure::Opacity(Layer,OrionHeat);
    default: return 0.f;
    }
}

template<class TAlpha>
static TSharedRef<SWidget> AddConditionLayers(ULocalPlayer* Player,
    const TArray<TObjectPtr<UTexture2D>>& HyperOverlayTextures, TAlpha Alpha)
{
    auto Overlay = SNew(SOverlay).Visibility(EVisibility::HitTestInvisible);
    for (int32 Layer = 0; Layer < HyperOverlayTextures.Num(); ++Layer)
    {
        const auto Brush = MakeShared<FSlateBrush>();
        Brush->SetResourceObject(HyperOverlayTextures[Layer]);
        Brush->DrawAs = ESlateBrushDrawType::Image;
        Overlay->AddSlot()
        [
            SNew(SImage)
            .Image_Lambda([Brush]() { return &Brush.Get(); })
            .Visibility_Lambda([Alpha, Layer]()
            {
                return Alpha(Layer) > .005f
                    ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
            })
            .ColorAndOpacity_Lambda([Alpha, Layer]()
            {
                return FSlateColor(FLinearColor(1.f, 1.f, 1.f,
                    Alpha(Layer)));
            })
        ];
    }
    Player->ViewportClient->AddViewportWidgetForPlayer(Player, Overlay, 80);
    return Overlay;
}

void AStarshatterWarsCharacter::ShowHyperConditionOverlay()
{
    if (HyperOverlay)
        return;
    const auto* PC = Cast<APlayerController>(GetController());
    ULocalPlayer* Player = PC ? PC->GetLocalPlayer() : nullptr;
    if (!Player || !Player->ViewportClient)
        return;

    const TWeakObjectPtr<AStarshatterWarsCharacter> Character(this);
    HyperOverlayPlayer = Player;
    HyperOverlay=AddConditionLayers(Player,HyperOverlayTextures,[Character](int32 Layer)
    {
        return Character.IsValid() ? Character->GetHyperOverlayOpacity(Layer) : 0.f;
    });
}

#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
#include "WeatherController.h"
// The isolated apron survey has a camera rather than a possessed ground pawn.
// Drive the same Slate layers with deterministic samples, without editing a pilot.
TSharedPtr<SWidget> JanekConditionLayers(ULocalPlayer* Player,int32 Step)
{
    TArray<TObjectPtr<UTexture2D>> Textures;
    for (const TCHAR* Name : {TEXT("T_Blood_Spatter_Top"),TEXT("T_Poison_Splatter"),TEXT("T_water_splatter"),TEXT("T_Ice_Screen"),TEXT("T_sweat_screen")})
    {
        const FString Path=FString::Printf(TEXT("/Game/Hyper/ResourcePack/UI_Elements/Screen_Effects/%s.%s"),Name,Name);
        UTexture2D* Texture=LoadObject<UTexture2D>(nullptr,*Path);
        if (!Texture) return nullptr;
        Textures.Add(Texture);
    }
    FPlanetClimateSample Sample;
    Sample.Precipitation=ESurfacePrecipitation::HeavyRain;
    const float Wet=Sample.RainExposure();
    if (Step!=1)
    {
        FWeatherExposure Shelter;
        Shelter.bSheltered=true;
        Shelter.Apply(Sample);
    }
    float Chill=0.f, Heat=0.f;
    for(int32 I=0;I<100;++I)
        PilotExposure::ThermalStep(Step==3 ? -5.f : Step==4 ? 40.f : 21.f,Chill,Heat);
    const float Sick=PilotExposure::IllnessStep(0.f,80.f,Step==5 ? 0.f : 80.f,0.f);
    const float Water=PilotExposure::Droplets(Wet,&Sample,false);
    UE_LOG(LogTemp,Display,TEXT("Janek condition %d water %.3f cold %.3f heat %.3f illness %.3f"),Step,Water,Chill*.01f,Heat,Sick);
    return AddConditionLayers(Player,Textures,[Sick,Water,Chill,Heat](int32 Layer)
    {
        const float Values[]={0.f,Sick,Water,Chill*.01f,Heat};
        return PilotExposure::Opacity(Layer,Values[Layer]);
    });
}
#endif

void AStarshatterWarsCharacter::HideHyperConditionOverlay()
{
    if (HyperOverlay && HyperOverlayPlayer.IsValid() && HyperOverlayPlayer->ViewportClient)
        HyperOverlayPlayer->ViewportClient->RemoveViewportWidgetForPlayer(HyperOverlayPlayer.Get(), HyperOverlay.ToSharedRef());
    HyperOverlay.Reset();
    HyperOverlayPlayer.Reset();
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "WeatherController.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPilotConditionTest,"Starshatter.Terrain.PlayerConditions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPilotConditionTest::RunTest(const FString&)
{
    using namespace PilotExposure;
    FPlanetClimateSample Sample;
    Sample.Precipitation=ESurfacePrecipitation::HeavyRain;
    const float Wet=Sample.RainExposure();
    TestEqual(TEXT("Heavy rain"),Opacity(2,Droplets(Wet,&Sample,false)),.48f);
    Sample.Precipitation=ESurfacePrecipitation::Rain;
    TestTrue(TEXT("Lighter rain"),FMath::IsNearlyEqual(Opacity(2,Droplets(Wet,&Sample,false)),.216f,1.e-6f));
    FWeatherExposure Shelter;
    Shelter.bSheltered=true;
    Shelter.Apply(Sample);
    TestEqual(TEXT("Damp pilot enters cover"),Droplets(Wet,&Sample,false),0.f);
    TestEqual(TEXT("Swimming still wets the view"),Droplets(Wet,&Sample,true),1.f);
    Sample.Precipitation=ESurfacePrecipitation::Snow;
    TestEqual(TEXT("Snow is not rain"),Droplets(Wet,&Sample,false),0.f);
    float Chill=0.f, Sweat=0.f;
    ThermalStep(21.f,Chill,Sweat);
    TestEqual(TEXT("No thermal effect at rest"),Chill+Sweat,0.f);
    for (int I=0;I<30;++I) ThermalStep(-12.f,Chill,Sweat);
    TestTrue(TEXT("Ice without sweat"),Opacity(3,Chill*.01f)>.005f && Sweat==0.f);
    for (int I=0;I<150;++I) ThermalStep(40.f,Chill,Sweat);
    TestTrue(TEXT("Sweat after warming"),Opacity(4,Sweat)>.005f && Chill==0.f);
    TestEqual(TEXT("Healthy pilot"),IllnessStep(0,80,80,0),0.f);
    TestEqual(TEXT("Dehydration"),Opacity(1,IllnessStep(0,80,0,0)),.4f);
    TestEqual(TEXT("Stimulant overload"),Opacity(1,IllnessStep(0,80,80,2)),.4f);
    TestTrue(TEXT("Recovery fades"),IllnessStep(.6f,80,80,0)<.6f);
    for (const TCHAR* Name : {TEXT("T_water_splatter"),TEXT("T_Ice_Screen"),TEXT("T_sweat_screen"),TEXT("T_Poison_Splatter")})
    {
        const FString Path=FString::Printf(TEXT("/Game/Hyper/ResourcePack/UI_Elements/Screen_Effects/%s.%s"),Name,Name);
        TestNotNull(Name,LoadObject<UTexture2D>(nullptr,*Path));
    }
    return true;
}
#endif
