#include "../StarshatterWarsCharacter.h"

#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "HyperHealthComponent.h"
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
    case 0: return HyperHealth->GetRecentDamage() * .60f;
    case 1: return OrionSickness * .40f;
    case 2: return OrionWetness * .48f;
    case 3: return OrionLocalCold * .50f;
    case 4: return OrionHeat * .30f;
    default: return 0.f;
    }
}

void AStarshatterWarsCharacter::ShowHyperConditionOverlay()
{
    if (HyperOverlay)
        return;
    const auto* PC = Cast<APlayerController>(GetController());
    ULocalPlayer* Player = PC ? PC->GetLocalPlayer() : nullptr;
    if (!Player || !Player->ViewportClient)
        return;

    auto Overlay = SNew(SOverlay).Visibility(EVisibility::HitTestInvisible);
    const TWeakObjectPtr<AStarshatterWarsCharacter> Character(this);
    for (int32 Layer = 0; Layer < HyperOverlayTextures.Num(); ++Layer)
    {
        const auto Brush = MakeShared<FSlateBrush>();
        Brush->SetResourceObject(HyperOverlayTextures[Layer]);
        Brush->DrawAs = ESlateBrushDrawType::Image;
        Overlay->AddSlot()
        [
            SNew(SImage)
            .Image_Lambda([Brush]() { return &Brush.Get(); })
            .Visibility_Lambda([Character, Layer]()
            {
                return Character.IsValid() && Character->GetHyperOverlayOpacity(Layer) > .005f
                    ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
            })
            .ColorAndOpacity_Lambda([Character, Layer]()
            {
                return FSlateColor(FLinearColor(1.f, 1.f, 1.f,
                    Character.IsValid() ? Character->GetHyperOverlayOpacity(Layer) : 0.f));
            })
        ];
    }
    HyperOverlay = Overlay;
    HyperOverlayPlayer = Player;
    Player->ViewportClient->AddViewportWidgetForPlayer(Player, Overlay, 80);
}

void AStarshatterWarsCharacter::HideHyperConditionOverlay()
{
    if (HyperOverlay && HyperOverlayPlayer.IsValid() && HyperOverlayPlayer->ViewportClient)
        HyperOverlayPlayer->ViewportClient->RemoveViewportWidgetForPlayer(HyperOverlayPlayer.Get(), HyperOverlay.ToSharedRef());
    HyperOverlay.Reset();
    HyperOverlayPlayer.Reset();
}
