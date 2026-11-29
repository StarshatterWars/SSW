#include "OrionReadyRoomTerminal.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/BoxComponent.h"
#include "GameFramework/PlayerController.h"
#include "MissionBriefingDlg.h"

AOrionReadyRoomTerminal::AOrionReadyRoomTerminal()
{
    auto* Target = CreateDefaultSubobject<UBoxComponent>(TEXT("InteractionTarget"));
    SetRootComponent(Target);
    Target->InitBoxExtent(FVector(30.0, 125.0, 55.0));
    Target->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Target->SetCollisionResponseToAllChannels(ECR_Ignore);
    Target->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Target->SetGenerateOverlapEvents(false);
    Target->SetCanEverAffectNavigation(false);
}

bool AOrionReadyRoomTerminal::Activate(APlayerController& Player) const
{
    TArray<UUserWidget*> Screens;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Screens, UMissionBriefingDlg::StaticClass(), false);
    for (UUserWidget* Widget : Screens)
        if (auto* Briefing = Cast<UMissionBriefingDlg>(Widget); Briefing && Briefing->GetOwningPlayer() == &Player)
            if (Briefing->OpenOrionReadyRoomTerminal(Screen))
                return true;

    Player.ClientMessage(TEXT("This terminal needs an active Orion pilot session."));
    return false;
}
