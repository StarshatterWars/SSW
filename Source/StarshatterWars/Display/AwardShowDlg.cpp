/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (c) 2025-2026. All Rights Reserved.

    ORIGINAL AUTHOR AND STUDIO
    ==========================
    John DiCamillo / Destroyer Studios LLC

    SUBSYSTEM:    Stars.exe
    FILE:         AwardShowDlg.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    UAwardShowDlg implementation (Unreal port)
*/

#include "AwardShowDlg.h"
#include "MusicManager.h"
#include "AwardCeremonyVoice.h"
#include "AwardPresentation.h"
#include "Components/AudioComponent.h"
#include "Components/CanvasPanel.h"
#include "MenuScreen.h"
#include "AwardInfoRegistry.h"
#include "AudioRouting.h"
#include "Sim.h"
#include "SSWRuntimeSubsystem.h"
#include "GameFramework/PlayerController.h"

// UMG:
#include "Components/TextBlock.h"
#include "Components/Button.h"
#include "Components/Image.h"

// Input:
#include "Input/Reply.h"
#include "InputCoreTypes.h"

// Starshatter core:
#include "PlayerCharacter.h"

// If you have specific manager widget type (MenuScreen), include it and cast Manager accordingly.
// #include "MenuScreen.h"

UAwardShowDlg::UAwardShowDlg(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
}

TSharedRef<SWidget> UAwardShowDlg::RebuildWidget()
{
    EnsureUi();
    return Super::RebuildWidget();
}

void UAwardShowDlg::EnsureUi()
{
    if(bModernUiBuilt)return;
    if(!WidgetTree)return;
    if(!RootCanvas)
    {
        RootCanvas=Cast<UCanvasPanel>(GetRootWidget());
        if(!RootCanvas){RootCanvas=WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(),TEXT("RootCanvas"));WidgetTree->RootWidget=RootCanvas;}
    }
    auto* Box=EnsureAutoVerticalBoxWithOffsets(FMargin(24));if(!Box)return;
    if(RootCanvas)for(auto* Child:RootCanvas->GetAllChildren())if(Child!=Box)Child->SetVisibility(ESlateVisibility::Collapsed);
    Box->RemoveFromParent();
    AwardPresentation::Build(WidgetTree,Box,lbl_name,lbl_info,img_rank,btn_close);
    AwardFrame=AwardPresentation::Mount(WidgetTree,RootCanvas,Box);
    bModernUiBuilt=true;BindFormWidgets();btn_close->OnClicked.AddUniqueDynamic(this,&UAwardShowDlg::OnCloseClicked);
}

void UAwardShowDlg::NativeConstruct()
{
    Super::NativeConstruct();
    EnsureUi();

    if (btn_close)
    {
        btn_close->OnClicked.AddUniqueDynamic(this, &UAwardShowDlg::OnCloseClicked);
    }

    // Latch to prevent immediate close on first input frame.
    bExitLatch = true;
}

FReply UAwardShowDlg::NativeOnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
    const FKey Key = InKeyEvent.GetKey();

    if (Key == EKeys::Enter || Key == EKeys::Virtual_Gamepad_Accept.GetVirtualKey() ||
        Key == EKeys::Escape || Key == EKeys::Virtual_Gamepad_Back.GetVirtualKey())
    {
        if (!InKeyEvent.IsRepeat()) OnCloseClicked();
        return FReply::Handled();
    }

    // Any other key releases latch (simple approximation of legacy key-up gating).
    bExitLatch = false;

    return Super::NativeOnKeyDown(InGeometry, InKeyEvent);
}

void UAwardShowDlg::UpdateExitLatchFromInput(const FKeyEvent& InKeyEvent, bool& bOutHandled)
{
    bOutHandled = false;

    const FKey Key = InKeyEvent.GetKey();

    const bool bIsAccept = (Key == EKeys::Enter || Key == EKeys::Virtual_Gamepad_Accept.GetVirtualKey());
    const bool bIsBack = (Key == EKeys::Escape || Key == EKeys::Virtual_Gamepad_Back.GetVirtualKey());

    if (!bIsAccept && !bIsBack)
        return;

    if (bExitLatch)
    {
        // First press while latched: consume and release.
        bExitLatch = false;
        bOutHandled = true;
        return;
    }

    OnCloseClicked();
    bOutHandled = true;
}

// --------------------------------------------------------------------
// UBaseScreen overrides
// --------------------------------------------------------------------

void UAwardShowDlg::BindFormWidgets()
{
    BindLabel(203, lbl_name);
    BindLabel(201, lbl_info);
    BindImage(202, img_rank);
    BindButton(1, btn_close);
}

FString UAwardShowDlg::GetLegacyFormText() const
{
    // You did not provide AwardShowDlg.frm in the snippet.
    // Return empty for now so BaseScreen does not attempt to parse.
    // If you paste the FORM, I�ll embed it exactly like AwardDlg.
    return FString();
}

// --------------------------------------------------------------------
// Public API
// --------------------------------------------------------------------

void UAwardShowDlg::SetManager(UBaseScreen* InManager)
{
    Manager = InManager;
}

void UAwardShowDlg::ShowDialog()
{
    MusicManager::SetScreenMusic(this, MusicMode::PROMOTION);
    EnsureUi();
    SetVisibility(ESlateVisibility::Visible);

    ShowAward();
    SetIsFocusable(true);
    if (APlayerController* PC = GetOwningPlayer() ? GetOwningPlayer() : (GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr))
    {
        FInputModeUIOnly Mode;
        Mode.SetWidgetToFocus(TakeWidget());
        Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        PC->SetInputMode(Mode);
        PC->bShowMouseCursor = true;
        SetUserFocus(PC);
    }
    SetKeyboardFocus();
    if (UAudioComponent* Previous = CeremonyAudio.Get())
        Previous->Stop();
    CeremonyAudio.Reset();
    const PlayerCharacter* Pilot = PlayerCharacter::GetCurrentPlayer();
    const EEMPIRE_NAME Empire = Pilot ? Pilot->GetEmpire() : EEMPIRE_NAME::Terellian;
    const int32 Id = Rank >= 0 ? Rank : Medal;
    if (Pilot && Id >= 0)
    {
        CeremonyAudio = AwardCeremonyVoice::Play(this, Pilot->GetEmpire(), Rank >= 0, Id);
        if (CeremonyAudio.IsValid() && lbl_info)
            lbl_info->SetText(FText::FromString(AwardCeremonyVoice::Find(Pilot->GetEmpire(), Rank >= 0, Id)->Caption));
    }
    if (!CeremonyAudio.IsValid() && Rank >= 0)
        if (const FRankInfo* Row = UAwardInfoRegistry::FindRank(Rank, Empire))
            if (USoundBase* Sound = Row->GrantSound.LoadSynchronous())
                CeremonyAudio = SSWAudioRouting::Play2D(this, Sound, EStarshatterAudioChannel::Voice);

    bExitLatch = true;
}

void UAwardShowDlg::SetRank(int32 InRank)
{
    Rank = InRank;
    Medal = -1;
}

void UAwardShowDlg::SetMedal(int32 InMedal)
{
    Rank = -1;
    Medal = InMedal;
}

void UAwardShowDlg::ShowAward()
{
    const auto* Pilot = PlayerCharacter::GetCurrentPlayer();
    const EEMPIRE_NAME Empire = Pilot ? Pilot->GetEmpire() : EEMPIRE_NAME::Terellian;
    if (Rank >= 0)
    {
        if (lbl_name)
        {
            FString TitleText = FString(TEXT("Rank of ")) + PlayerCharacter::RankName(Rank);
            lbl_name->SetText(FText::FromString(TitleText));
        }

        if (lbl_info)
        {
            const FRankInfo* Row = UAwardInfoRegistry::FindRank(Rank, Empire);
            lbl_info->SetText(Row && !Row->AwardText.IsEmpty() ? FText::FromString(Row->AwardText)
                : FText::FromString(PlayerCharacter::RankDescription(Rank)));
        }

        if (img_rank)
        {
            if(const auto* Row=UAwardInfoRegistry::FindRank(Rank, Empire))
                if(auto* Texture=Row->LargeImage.LoadSynchronous())img_rank->SetBrushFromTexture(Texture, true);
            img_rank->SetVisibility(ESlateVisibility::Visible);
        }
    }
    else if (Medal >= 0)
    {
        if (lbl_name)
            lbl_name->SetText(FText::FromString(PlayerCharacter::MedalName(Medal)));

        if (lbl_info)
            lbl_info->SetText(FText::FromString(PlayerCharacter::MedalDescription(Medal)));

        if (img_rank)
        {
            if(const auto* Row=UAwardInfoRegistry::FindMedal(Medal, Empire))
                if(auto* Texture=Row->LargeImage.LoadSynchronous())img_rank->SetBrushFromTexture(Texture, true);
            img_rank->SetVisibility(ESlateVisibility::Visible);
        }
    }
    else
    {
        if (lbl_name) lbl_name->SetText(FText::GetEmpty());
        if (lbl_info) lbl_info->SetText(FText::GetEmpty());
        if (img_rank) img_rank->SetVisibility(ESlateVisibility::Hidden);
    }
}

// --------------------------------------------------------------------
// Actions
// --------------------------------------------------------------------

void UAwardShowDlg::OnCloseClicked()
{
    MusicManager::ClearScreenMusic(this);
    if (UAudioComponent* Audio = CeremonyAudio.Get())
        Audio->Stop();
    CeremonyAudio.Reset();
    if(auto* P=PlayerCharacter::GetCurrentPlayer())P->ClearShowAward();
    SetVisibility(ESlateVisibility::Collapsed);
    auto* GI=GetGameInstance();auto* Runtime=GI?GI->GetSubsystem<USSWRuntimeSubsystem>():nullptr;
    if(Runtime && Runtime->GetGameMode()==EGameMode::PLAY && UMenuScreen::HasLivePlayerSession() && Sim::GetSim() && !Sim::GetSim()->IsComplete())
    {
        if(auto* Menu=GetMenuManager())Menu->DismissLivePopup(this);
        if(auto* PC=GetOwningPlayer()){PC->SetInputMode(FInputModeGameAndUI());PC->bShowMouseCursor=true;}
        return;
    }
    if(auto* Menu=GetMenuManager())Menu->ReturnFromMissionBriefing();

}

void UAwardShowDlg::NativeDestruct()
{
    if (UAudioComponent* Audio = CeremonyAudio.Get())
        Audio->Stop();
    CeremonyAudio.Reset();
    Super::NativeDestruct();
}

void UAwardShowDlg::NativeTick(const FGeometry& Geometry,float Seconds)
{ Super::NativeTick(Geometry,Seconds); AwardPresentation::Resize(RootCanvas,AwardFrame); }
FReply UAwardShowDlg::NativeOnMouseButtonDown(const FGeometry& Geometry,const FPointerEvent& Event)
{
    auto* AwardTitle=WidgetTree?WidgetTree->FindWidget(TEXT("AwardTitleBar")):nullptr;
    if(Event.GetEffectingButton()==EKeys::LeftMouseButton && AwardTitle && AwardTitle->GetCachedGeometry().IsUnderLocation(Event.GetScreenSpacePosition()))
    { bDraggingAward=true;return FReply::Handled().CaptureMouse(TakeWidget()); }
    return Super::NativeOnMouseButtonDown(Geometry,Event);
}
FReply UAwardShowDlg::NativeOnMouseMove(const FGeometry& Geometry,const FPointerEvent& Event)
{
    if(bDraggingAward){AwardPresentation::Drag(RootCanvas,AwardFrame,Event);return FReply::Handled();}
    return Super::NativeOnMouseMove(Geometry,Event);
}
FReply UAwardShowDlg::NativeOnMouseButtonUp(const FGeometry& Geometry,const FPointerEvent& Event)
{
    if(bDraggingAward && Event.GetEffectingButton()==EKeys::LeftMouseButton)
    {bDraggingAward=false;return FReply::Handled().ReleaseMouseCapture();}
    return Super::NativeOnMouseButtonUp(Geometry,Event);
}
