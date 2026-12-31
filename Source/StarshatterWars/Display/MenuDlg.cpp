/*=============================================================================
    Project:        Starshatter Wars
    Studio:         Fractal Dev Studios
    Copyright:      (C) 2025-2026.

    SUBSYSTEM:      Stars.exe
    FILE:           MenuDlg.cpp
    AUTHOR:         Carlos Bott

    OVERVIEW
    ========
    Main Menu dialog (legacy MenuDlg) for Unreal UMG.

    CHANGE NOTE (OPTIONS HUB)
    =========================
    Audio/Video/Controls/Keyboard/Joystick are managed by
    UOptionsScreen via a WidgetSwitcher. Therefore:

      - MenuDlg no longer binds or routes any "Video", "Controls", or "Mod" buttons.
      - MenuDlg exposes ONLY one "Options" entry point: ShowOptionsScreen().
      - Sub-option navigation is handled entirely within OptionsScreen.

=============================================================================*/

#include "MenuDlg.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "FractalVerseStatusWidget.h"
#include "ReleasePresentation.h"
#include "RuntimeFeaturePolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"
#include "HAL/FileManager.h"
#include "RHI.h"
#include "FactionInsignia.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// UMG
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Border.h"
#include "Components/Image.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ButtonSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/ScaleBox.h"
#include "Brushes/SlateColorBrush.h"
#include "MissionUIStyle.h"
#include "Components/NativeWidgetHost.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Styling/CoreStyle.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "StarshatterGameDataSubsystem.h"

// Legacy
#include "Starshatter.h"
#include "Campaign.h"
#include "CombatGroup.h"
#include "SSWGameInstance.h"
#include "MenuScreen.h"
#include "CampaignOperations.h"
#include "Engine/GameViewportClient.h"
#include "MultiplayerDlg.h"
#include "Blueprint/UserWidget.h"
#include "GameFramework/PlayerController.h"
#include "StarshatterPlayerSubsystem.h"
#include "StarshatterUIStyleSubsystem.h"
#include "TimerSubsystem.h"
#include "CampaignSave.h"
#include "Misc/DateTime.h"

DEFINE_LOG_CATEGORY_STATIC(LogMenuDlg, Log, All);

UMenuDlg::UMenuDlg(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
}

TSharedRef<SWidget> UMenuDlg::RebuildWidget()
{
    if (!WidgetTree)
        WidgetTree = NewObject<UWidgetTree>(this, UWidgetTree::StaticClass(), TEXT("WidgetTree"));
    BuildModernMenu();
    return Super::RebuildWidget();
}

void UMenuDlg::BuildModernMenu()
{
    if (!WidgetTree) return;
    // Remove stale Blueprint controls as well as the native entry point.
    if(auto* OldOptions=Cast<UButton>(WidgetTree->FindWidget(TEXT("BtnOptions"))))
    {
        OldOptions->OnClicked.Clear();OldOptions->OnHovered.Clear();OldOptions->OnUnhovered.Clear();
        OldOptions->SetIsEnabled(false);OldOptions->SetVisibility(ESlateVisibility::Collapsed);OldOptions->RemoveFromParent();
    }
    BtnOptions=nullptr;
    if (WidgetTree->FindWidget(TEXT("SSWMenu_ModernRoot"))) return;
    auto Existing=[this](const TCHAR* Name){return Cast<UButton>(WidgetTree->FindWidget(Name));};
    UButton* Start=Existing(TEXT("BtnStart"));
    UButton* Tactical=Existing(TEXT("BtnTac"));
    UButton* Exit=Existing(TEXT("BtnQuit"));
    bDesignerGameButton=Start!=nullptr;bDesignerTacButton=Tactical!=nullptr;bDesignerExitButton=Exit!=nullptr;
    for(UButton* Button:{Start,Tactical,Exit})if(Button)Button->RemoveFromParent();
    auto* Root=WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(),TEXT("SSWMenu_ModernRoot"));
    WidgetTree->RootWidget=Root;
    auto* Backdrop=WidgetTree->ConstructWidget<UImage>();
    if(auto* Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Game/SciFiUIComponents/Textures/Bg/T_SciFi_Bg001.T_SciFi_Bg001")))Backdrop->SetBrushFromTexture(Texture);
    Backdrop->SetColorAndOpacity(FLinearColor(.58f,.7f,.85f,1));Backdrop->SetVisibility(ESlateVisibility::HitTestInvisible);
    auto* BackgroundSlot=Root->AddChildToCanvas(Backdrop);BackgroundSlot->SetAnchors(FAnchors(0,0,1,1));BackgroundSlot->SetOffsets(FMargin(0));
    auto* Fit=WidgetTree->ConstructWidget<UScaleBox>();Fit->SetStretch(EStretch::ScaleToFit);
    auto* FitSlot=Root->AddChildToCanvas(Fit);FitSlot->SetAnchors(FAnchors(0,0,1,1));FitSlot->SetOffsets(FMargin(0));
    auto* Frame=WidgetTree->ConstructWidget<USizeBox>();Frame->SetWidthOverride(1920);Frame->SetHeightOverride(1080);Fit->SetContent(Frame);
    auto* Page=WidgetTree->ConstructWidget<UCanvasPanel>();Frame->SetContent(Page);
    auto Place=[Page](UWidget* Widget,float X,float Y,float W,float H){auto* Slot=Page->AddChildToCanvas(Widget);Slot->SetPosition(FVector2D(X,Y));Slot->SetSize(FVector2D(W,H));return Slot;};
    const FLinearColor White(.9f,.96f,1,1),Muted(.4f,.56f,.65f,1),Cyan(.3f,.82f,.95f,1);
    auto Label=[&](const TCHAR* Value,int Size,FLinearColor Color,float X,float Y,float W,float H,bool Header=false){
        auto* Text=WidgetTree->ConstructWidget<UTextBlock>();Text->SetText(FText::FromString(Value));
        Text->SetFont(Header?MissionUIStyle::GetHeaderFont(Size):MissionUIStyle::GetInfoLabelFont(Size));
        Text->SetColorAndOpacity(Color);Text->SetAutoWrapText(false);Text->SetVisibility(ESlateVisibility::HitTestInvisible);Place(Text,X,Y,W,H);return Text;
    };
    auto Panel=[&](float X,float Y,float W,float H,FLinearColor Color){
        auto* Border=WidgetTree->ConstructWidget<UBorder>();Border->SetBrush(FSlateColorBrush(FLinearColor::White));Border->SetBrushColor(Color);
        Border->SetVisibility(ESlateVisibility::HitTestInvisible);Place(Border,X,Y,W,H);return Border;
    };
    Panel(176,184,1568,2,FLinearColor(.2f,.48f,.6f,.6f));
    Panel(176,850,1568,1,FLinearColor(.2f,.48f,.6f,.6f));
    Label(TEXT("FRACTAL DEV GAMES"),13,Muted,305,96,650,24);
    Label(TEXT("STARSHATTER WARS"),38,White,305,120,1020,52,true);
    // A real, silent attract movie inside a 16:9 frame; artwork remains behind
    // it until media opens, and survives missing/unsupported video codecs.
    Panel(174,220,1028,580,FLinearColor(.2f,.45f,.56f,.8f));
    auto* Fallback=WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(),TEXT("SSWMenu_AttractFallback"));
    if(auto* Art=LoadObject<UTexture2D>(nullptr,TEXT("/Game/UI/Splash/SSW_OrionLaunch_1080p.SSW_OrionLaunch_1080p")))Fallback->SetBrushFromTexture(Art);
    Fallback->SetVisibility(ESlateVisibility::HitTestInvisible);Place(Fallback,176,222,1024,576);
    AttractPicture=WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(),TEXT("SSWMenu_AttractVideo"));
    AttractPicture->SetVisibility(ESlateVisibility::Collapsed);Place(AttractPicture,176,222,1024,576);
    auto* Logo=WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(),TEXT("SSWMenu_CircularLogo"));
    if(auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/UI/Materials/M_UISSWCircularLogo.M_UISSWCircularLogo")))Logo->SetBrushFromMaterial(Material);
    else if(auto* Texture=LoadObject<UTexture2D>(nullptr,TEXT("/Game/UI/SSW_Circular.SSW_Circular")))Logo->SetBrushFromTexture(Texture);
    Logo->SetVisibility(ESlateVisibility::HitTestInvisible);Place(Logo,176,72,108,108);
    Panel(1240,222,504,312,FLinearColor(.006f,.015f,.026f,.90f));
    Panel(1240,222,2,312,FLinearColor(.13f,.45f,.6f,.55f));
    Label(TEXT("OPERATIONS"),22,White,1272,244,440,36,true);
    auto NewButton=[this](const TCHAR* Name){return WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(),Name);};
    BtnStart=Start?Start:NewButton(TEXT("BtnStart"));BtnCampaign=nullptr;BtnMission=nullptr;
    if (BtnPlayer) BtnPlayer->SetVisibility(ESlateVisibility::Collapsed);
    BtnPlayer=nullptr;BtnMulti=nullptr;BtnOptions=nullptr;
    if (Tactical) Tactical->SetVisibility(ESlateVisibility::Collapsed);
    BtnTac=nullptr;BtnQuit=Exit?Exit:NewButton(TEXT("BtnQuit"));
    BtnFreeMode = nullptr;
    BtnTestMission = nullptr;
    const auto PlaceAction=[this,&Place](UButton* Button,const TCHAR* Icon,const FText& Tooltip,float X,float Y,float Width)
    {
        Button->ClearChildren();
        MissionUIStyle::SetToolTip(Button,Tooltip);
        Place(Button,X,Y,Width,Width*(134.f/334.f));
        auto* Image=WidgetTree->ConstructWidget<UImage>();
        MissionUIStyle::SetActionIcon(Image,Icon,FLinearColor(.95f,.96f,1.f));
        auto* Size=WidgetTree->ConstructWidget<USizeBox>();
        const float IconSize=Button==BtnStart?62.f:36.f;
        Size->SetWidthOverride(IconSize);
        Size->SetHeightOverride(IconSize);
        Size->SetContent(Image);
        Size->SetVisibility(ESlateVisibility::HitTestInvisible);
        const bool bPlay = Button == BtnStart;
        UWidget* Content = Size;
        if (bPlay)
        {
            auto* Layers = WidgetTree->ConstructWidget<UOverlay>();
            Layers->SetVisibility(ESlateVisibility::HitTestInvisible);
            auto* Fill = WidgetTree->ConstructWidget<UNativeWidgetHost>(UNativeWidgetHost::StaticClass(), TEXT("SSWMenu_PlayFill"));
            Fill->SetVisibility(ESlateVisibility::HitTestInvisible);
            Fill->ForceVolatile(true);
            auto* Track = Layers->AddChildToOverlay(Fill);
            Track->SetHorizontalAlignment(HAlign_Fill);
            Track->SetVerticalAlignment(VAlign_Fill);
            Track->SetPadding(FMargin(19.f, 20.f));
            auto* Symbol = Layers->AddChildToOverlay(Size);
            Symbol->SetHorizontalAlignment(HAlign_Center);
            Symbol->SetVerticalAlignment(VAlign_Center);
            Content = Layers;
        }
        Button->SetContent(Content);
        if(auto* Slot=Cast<UButtonSlot>(Content->Slot))
        {
            Slot->SetPadding(FMargin(0));
            Slot->SetHorizontalAlignment(bPlay ? HAlign_Fill : HAlign_Center);
            Slot->SetVerticalAlignment(bPlay ? VAlign_Fill : VAlign_Center);
        }
    };
    PlaceAction(BtnStart,TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Play_256x256.T_Play_256x256"),INVTEXT("Play Game"),1332,284,320);
    PlaceAction(BtnQuit,TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_OnOff_256x256.T_OnOff_256x256"),INVTEXT("Exit Game"),1412,433,160);
    Label(TEXT("ACTIVE CAMPAIGN"),12,Cyan,1272,562,440,22);
    CampaignIdentityText=Label(TEXT("NO ACTIVE CAMPAIGN"),19,White,1272,587,440,28);
    CampaignTimeText=Label(TEXT("Day 01 00:00:00"),12,Muted,1272,616,440,22);
    Label(TEXT("PILOT"),12,Cyan,1272,652,440,22);
    PlayerIdentityText=Label(TEXT("PLAYER NOT LOADED"),19,White,1272,677,440,28);
    UnitText=Label(TEXT("UNASSIGNED"),12,Muted,1272,706,440,22);
    Label(TEXT("UNIVERSE TIME"),12,Cyan,1272,742,440,22);
    UniverseTimeText=Label(TEXT("--"),17,White,1272,766,440,32);
    auto* UniverseStatus=WidgetTree->ConstructWidget<UNativeWidgetHost>();
    UniverseStatus->SetContent(SNew(SFractalVerseIndicator).GameInstance(GetGameInstance()));
    Place(UniverseStatus,1272,806,440,36);
    DescriptionText=Label(TEXT(""),13,Muted,1272,480,440,52);
    DescriptionText->SetAutoWrapText(true);
    DescriptionText->SetJustification(ETextJustify::Center);
    const auto Release=SSWReleasePresentation::Read();
    const FString AlphaNotice=Release.Stage.ToUpper()+TEXT(" — ")+Release.Warning;
    auto* Warning=Label(*AlphaNotice,12,FLinearColor(.95f,.73f,.37f),176,875,1160,48);
    Warning->SetAutoWrapText(true);
    VersionText=Label(TEXT(""),11,Muted,1376,875,368,25);
    VersionText->SetJustification(ETextJustify::Right);
}

void UMenuDlg::ApplyModernActionStyles()
{
    for(UButton* Button:{BtnStart.Get(),BtnMulti.Get(),BtnMission.Get(),BtnQuit.Get()})
    {
        if(!Button)continue;
        const TCHAR* Color=Button==BtnStart?TEXT("Green"):Button==BtnQuit?TEXT("Red"):
            Button==BtnMulti?TEXT("Blue"):TEXT("Cyan");
        MissionUIStyle::ApplyActionButtonStyle(Button,Color);
        FButtonStyle Style=Button->GetStyle();
        Style.NormalPadding=Style.PressedPadding=FMargin(0);
        Button->SetStyle(Style);
    }
}
void UMenuDlg::StartAttractVideo()
{
    if(GUsingNullRHI || !AttractPicture || GetVisibility()==ESlateVisibility::Collapsed || GetVisibility()==ESlateVisibility::Hidden || bAttractOpenRequested)return;
    const FString File=FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()/TEXT("Movies/Menu/BattleAttract.mp4"));
    if(!IFileManager::Get().FileExists(*File))return;
    if(!AttractPlayer)
    {
        AttractPlayer=NewObject<UMediaPlayer>(this);AttractPlayer->PlayOnOpen=true;AttractPlayer->SetLooping(true);
        AttractPlayer->OnMediaOpened.AddDynamic(this,&UMenuDlg::OnAttractOpened);
        AttractPlayer->OnMediaOpenFailed.AddDynamic(this,&UMenuDlg::OnAttractFailed);
        AttractTexture=NewObject<UMediaTexture>(this);AttractTexture->SetMediaPlayer(AttractPlayer);AttractTexture->UpdateResource();
    }
    // No MediaSoundComponent is created; menu music keeps its own audio routing.
    AttractPlayer->SetNativeVolume(0.f);bAttractOpenRequested=true;
    if(!AttractPlayer->OpenFile(File)){bAttractOpenRequested=false;AttractPicture->SetVisibility(ESlateVisibility::Collapsed);}
}
void UMenuDlg::StopAttractVideo()
{
    bAttractOpenRequested=false;
    if(AttractPlayer)AttractPlayer->Close();
    if(AttractPicture)AttractPicture->SetVisibility(ESlateVisibility::Collapsed);
}
void UMenuDlg::OnAttractOpened(FString Url)
{
    if(!bAttractOpenRequested || GetVisibility()==ESlateVisibility::Hidden || GetVisibility()==ESlateVisibility::Collapsed){StopAttractVideo();return;}
    AttractPlayer->SelectTrack(EMediaPlayerTrack::Audio,INDEX_NONE);
    AttractPlayer->SetNativeVolume(0.f);AttractPlayer->SetLooping(true);
    AttractPicture->SetBrushResourceObject(AttractTexture);AttractPicture->SetVisibility(ESlateVisibility::HitTestInvisible);
    AttractPlayer->Play();
}
void UMenuDlg::OnAttractFailed(FString Url)
{
    bAttractOpenRequested=false;
    if(AttractPicture)AttractPicture->SetVisibility(ESlateVisibility::Collapsed);
    UE_LOG(LogMenuDlg,Display,TEXT("[MainMenu] Attract movie unavailable; retaining SSW artwork."));
}
void UMenuDlg::SetVisibility(ESlateVisibility InVisibility)
{
    if(InVisibility==ESlateVisibility::Hidden || InVisibility==ESlateVisibility::Collapsed)StopAttractVideo();
    Super::SetVisibility(InVisibility);
    // Startup routing may reveal a cached menu without calling Show().
    if(InVisibility!=ESlateVisibility::Hidden && InVisibility!=ESlateVisibility::Collapsed)
        StartAttractVideo();
}
void UMenuDlg::Hide(){StopAttractVideo();Super::Hide();}
void UMenuDlg::CloseOperations()
{
    if (!Operations) return;
    if (auto* GI=GetGameInstance())
        if (auto* View=GI->GetGameViewportClient()) View->RemoveViewportWidgetContent(Operations.ToSharedRef());
    Operations.Reset();
}
void UMenuDlg::NativeDestruct(){CloseOperations();StopAttractVideo();Super::NativeDestruct();}

void UMenuDlg::RefreshIdentityLabels()
{
    if (!PlayerIdentityText || !CampaignIdentityText) return;
    FString Name = TEXT("NO PLAYER SAVE");
    FString CampaignName = TEXT("NO ACTIVE CAMPAIGN");
    if (UGameInstance* GI = GetGameInstance())
    {
        if (UStarshatterPlayerSubsystem* PlayerSS = GI->GetSubsystem<UStarshatterPlayerSubsystem>())
        {
            if (!PlayerSS->HasLoaded()) PlayerSS->LoadPlayer();
            if (PlayerSS->HadExistingSaveOnLoad())
            {
                const FS_PlayerGameInfo& Info = PlayerSS->GetPlayerInfo();
                Name = Info.Name.IsEmpty() ? TEXT("UNNAMED PLAYER") : Info.GetRankedDisplayName();
                if(auto* Logo=Cast<UImage>(GetWidgetFromName(TEXT("SSWMenu_CircularLogo"))))
                {
                    if(Info.Empire==static_cast<int32>(EEMPIRE_NAME::Marakan))FactionInsignia::Set(Logo,TEXT("Marakan"),214.f);
                    else if(auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/UI/Materials/M_UISSWCircularLogo.M_UISSWCircularLogo")))
                        if(Logo->GetBrush().GetResourceObject()!=Material)Logo->SetBrushFromMaterial(Material);
                }
                if (Info.Campaign > 0)
                {
                    if (UStarshatterGameDataSubsystem* Data = GI->GetSubsystem<UStarshatterGameDataSubsystem>())
                    {
                        if (const FS_Campaign* Row = Data->GetCampaignByIndex1Based(Info.Campaign))
                            CampaignName = Row->Name;
                    }
                }
            }
        }
    }
    PlayerIdentityText->SetText(FText::FromString(Name));
    PlayerIdentityText->SetJustification(ETextJustify::Left);
    CampaignIdentityText->SetText(FText::FromString(CampaignName));
    CampaignIdentityText->SetJustification(ETextJustify::Left);
    if (UnitText)
    {
        FString UnitName = TEXT("UNASSIGNED");
        if (Campaign* Live = Campaign::GetCampaign())
            if (CombatGroup* Group = Live->GetPlayerGroup())
                UnitName = Group->GetDescription();
        UnitText->SetText(FText::FromString(UnitName));
        UnitText->SetJustification(ETextJustify::Left);
    }
    RefreshClockLabels();
}

void UMenuDlg::BindMenuClock()
{
    UGameInstance* GI = GetGameInstance();
    if (!GI) return;
    UTimerSubsystem* Timer = GI->GetSubsystem<UTimerSubsystem>();
    if (!Timer) return;
    Timer->OnUniverseSecond.RemoveAll(this);
    Timer->OnUniverseSecond.AddUObject(this, &UMenuDlg::HandleMenuClock);
    RefreshClockLabels();
}

void UMenuDlg::HandleMenuClock(uint64)
{
    RefreshClockLabels();
}

void UMenuDlg::RefreshClockLabels()
{
    if (!UniverseTimeText && !CampaignTimeText) return;
    UGameInstance* GI = GetGameInstance();
    if (!GI) return;
    UTimerSubsystem* Timer = GI->GetSubsystem<UTimerSubsystem>();
    if (!Timer) return;

    const uint64 Now = Timer->GetUniverseTimeSeconds();
    int64 BaseUnixSeconds = Timer->UniverseBaseUnixSeconds;
    if (BaseUnixSeconds <= 0)
        BaseUnixSeconds = FDateTime(2228, 1, 1).ToUnixTimestamp();

    if (UniverseTimeText)
    {
        const FDateTime UniverseDateTime = FDateTime::FromUnixTimestamp(BaseUnixSeconds + static_cast<int64>(Now));
        UniverseTimeText->SetText(FText::FromString(UniverseDateTime.ToString(TEXT("%Y-%m-%d %H:%M:%S"))));
    }

    if (CampaignTimeText)
    {
        const auto* Players=GI?GI->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;
        if(Players && Players->GetPlayerInfo().Campaign<=0)
        {CampaignTimeText->SetText(INVTEXT("UNASSIGNED"));return;}
        uint64 TPlusSeconds = Timer->GetCampaignTPlusSeconds();
        UCampaignSave* Save = Timer->GetCampaignSave();
        if (!Save)
            if (USSWGameInstance* SSW = Cast<USSWGameInstance>(GI))
                Save = SSW->CampaignSave;
        if (Save)
            TPlusSeconds = Save->GetTPlusSeconds(Now);

        const uint64 Days = TPlusSeconds / 86400ULL;
        const uint64 Rest = TPlusSeconds % 86400ULL;
        CampaignTimeText->SetText(FText::FromString(FString::Printf(
            TEXT("Day %02llu  %02llu:%02llu:%02llu"),
            (unsigned long long)(Days + 1ULL),
            (unsigned long long)(Rest / 3600ULL),
            (unsigned long long)((Rest % 3600ULL) / 60ULL),
            (unsigned long long)(Rest % 60ULL))));
        CampaignTimeText->SetJustification(ETextJustify::Left);
    }
}

void UMenuDlg::NativeOnInitialized()
{
    Super::NativeOnInitialized();

    // Static strings (only need to set once)
    AltStart = TEXT("Enter the Janek environment and receive missions from your agent");
    AltCampaign = TEXT("Start a new dynamic campaign, or load a saved game");
    AltMission = TEXT("Manage mod packs and author custom missions. A live pilot must be docked.");
    AltMulti = TEXT("Start or join a multiplayer scenario");
    AltPlayer = TEXT("Manage your logbook and player preferences");

    // IMPORTANT: all sub-option routing is now inside OptionsScreen:
    AltOptions = TEXT("Audio, Video, Gameplay, Keyboard and Joystick options");

    AltTac = TEXT("View ship and weapon stats and mission roles");
    AltQuit = TEXT("Exit Starshatter and return to Windows");

    BindUMGDelegates();
}

void UMenuDlg::NativeConstruct()
{
    Super::NativeConstruct();

    BuildModernMenu();
    // Native widget hosts release their Slate content when the menu leaves the viewport.
    if (auto* Fill = Cast<UNativeWidgetHost>(WidgetTree->FindWidget(TEXT("SSWMenu_PlayFill"))))
    {
        const double StartTime = FPlatformTime::Seconds();
        Fill->SetContent(SNew(SProgressBar)
            .BackgroundImage(FCoreStyle::Get().GetBrush("NoBrush"))
            .FillImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .FillColorAndOpacity(FSlateColor(FLinearColor(.04f, .93f, .42f, .34f)))
            .BarFillType(EProgressBarFillType::LeftToRight)
            .BorderPadding(FVector2D::ZeroVector)
            .Percent_Lambda([StartTime]() -> TOptional<float>
            {
                return static_cast<float>(FMath::Fmod(FPlatformTime::Seconds() - StartTime, 2.4) / 2.4);
            }));
    }
    BindUMGDelegates();
    ApplyModernActionStyles();
    // Cache legacy singletons (fine to do here)
    Stars = Starshatter::GetInstance();
    CampaignPtr = Campaign::GetCampaign();

    // Version text
    if (VersionText)
    {
        // __DATE__ uses the compiler's English "Mmm dd yyyy" format.
        const FString CompileDate = ANSI_TO_TCHAR(__DATE__);
        const FString Months = TEXT("Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec");
        const int32 Month = Months.Find(CompileDate.Left(3)) / 4 + 1;
        const int32 Day = FCString::Atoi(*CompileDate.Mid(4, 2));
        const int32 Year = FCString::Atoi(*CompileDate.Right(2));
        FString Build = FString::Printf(TEXT("%02d%02d.%02d"), Year, Month, Day);
        FString BuildRecord;
        TSharedPtr<FJsonObject> BuildObject;
        if (FFileHelper::LoadFileToString(BuildRecord,*(FPaths::ProjectContentDir()/TEXT("Build/build-version.json"))) &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(BuildRecord),BuildObject) && BuildObject.IsValid())
            BuildObject->TryGetStringField(TEXT("version"),Build);
#if !WITH_EDITOR
        // Packaged executable: <install>/StarshatterWars/Binaries/<platform>/.
        FString InstalledBuild;
        const FString VersionFile = FPaths::ConvertRelativePathToFull(
            FPlatformProcess::BaseDir(), TEXT("../../../.ssw-version"));
        if (FFileHelper::LoadFileToString(InstalledBuild, *VersionFile))
        {
            InstalledBuild.TrimStartAndEndInline();
            if (!InstalledBuild.IsEmpty())
                Build = MoveTemp(InstalledBuild);
        }
#endif
        VersionText->SetText(FText::FromString(SSWReleasePresentation::Read().Version(Build)));
    }
    else
    {
        UE_LOG(LogMenuDlg, Warning, TEXT("VersionText is not bound (BindWidgetOptional)."));
    }

    RefreshFromPlayerState();
    RefreshIdentityLabels();
    BindMenuClock();
    ApplyMenuGating();

    // First run routing AFTER gating
    if (bFirstRun_NoPlayerSave)
    {
        if (Manager)
        {
            Manager->ShowFirstTimeDlg();
        }
        else
        {
            UE_LOG(LogMenuDlg, Warning, TEXT("First run detected, but Manager is null."));
        }
    }

    Show();
}

void UMenuDlg::BindUMGDelegates()
{
    // Idempotent AddUniqueDynamic permits rebinding native buttons after widget reconstruction.

    // Click bindings:
    if (BtnStart)    BtnStart->OnClicked.AddUniqueDynamic(this, &UMenuDlg::OnStart);
    if (BtnCampaign) BtnCampaign->OnClicked.AddUniqueDynamic(this, &UMenuDlg::OnCampaign);
    if (BtnMission)  BtnMission->OnClicked.AddUniqueDynamic(this, &UMenuDlg::OnMission);
    if (BtnPlayer)   BtnPlayer->OnClicked.AddUniqueDynamic(this, &UMenuDlg::OnPlayer);
    if (BtnMulti)    BtnMulti->OnClicked.AddUniqueDynamic(this, &UMenuDlg::OnMultiplayer);

    // SINGLE entry point for all options:

    if (BtnFreeMode) BtnFreeMode->OnClicked.AddUniqueDynamic(this, &UMenuDlg::OnFreeMode);
    if (BtnTestMission) BtnTestMission->OnClicked.AddUniqueDynamic(this, &UMenuDlg::OnTestMission);
    if (BtnTac)      BtnTac->OnClicked.AddUniqueDynamic(this, &UMenuDlg::OnTacReference);
    if (BtnQuit)     BtnQuit->OnClicked.AddUniqueDynamic(this, &UMenuDlg::OnQuit);

    // Hover bindings:
    if (BtnStart) { BtnStart->OnHovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonEnter_Start);       BtnStart->OnUnhovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonExit_Start); }
    if (BtnCampaign) { BtnCampaign->OnHovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonEnter_Campaign); BtnCampaign->OnUnhovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonExit_Campaign); }
    if (BtnMission) { BtnMission->OnHovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonEnter_Mission);   BtnMission->OnUnhovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonExit_Mission); }
    if (BtnPlayer) { BtnPlayer->OnHovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonEnter_Player);    BtnPlayer->OnUnhovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonExit_Player); }
    if (BtnMulti) { BtnMulti->OnHovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonEnter_Multi);      BtnMulti->OnUnhovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonExit_Multi); }
    if (BtnTac) { BtnTac->OnHovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonEnter_Tac);          BtnTac->OnUnhovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonExit_Tac); }
    if (BtnQuit) { BtnQuit->OnHovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonEnter_Quit);        BtnQuit->OnUnhovered.AddUniqueDynamic(this, &UMenuDlg::OnButtonExit_Quit); }

    const bool bAny =
        (BtnStart || BtnCampaign || BtnMission || BtnPlayer || BtnMulti ||
            BtnOptions || BtnTac || BtnQuit);

    if (!bAny)
    {
        UE_LOG(LogMenuDlg, Error, TEXT("NO BUTTON WIDGETS ARE BOUND. Check BP widget names match C++ and are variables."));
    }

    bDelegatesBound = true;
}

void UMenuDlg::RefreshFromPlayerState()
{
    // Default assumptions
    bFirstRun_NoPlayerSave = false;
    bHasCampaignSelected = true;

    if (UGameInstance* GI = GetGameInstance())
    {
        if (UStarshatterPlayerSubsystem* PlayerSS = GI->GetSubsystem<UStarshatterPlayerSubsystem>())
        {
            if (!PlayerSS->HasLoaded())
            {
                PlayerSS->LoadFromBoot();
            }

            const bool bHasPlayerSave = PlayerSS->HadExistingSaveOnLoad();
            bFirstRun_NoPlayerSave = !bHasPlayerSave;

            if (bHasPlayerSave)
            {
                const FS_PlayerGameInfo& Info = PlayerSS->GetPlayerInfo();
                bHasCampaignSelected = (Info.Campaign > 0) && (!Info.CampaignRowName.IsNone());
            }
            else
            {
                bHasCampaignSelected = false;
            }
        }
    }
}

void UMenuDlg::Show()
{
    RefreshFromPlayerState();
    RefreshIdentityLabels();
    BindMenuClock();
    ApplyMenuGating();

    StartAttractVideo();

    ClearDescription();
}

void UMenuDlg::ExecFrame(double DeltaTime)
{
    (void)DeltaTime;
}

// --------------------------------------------------------------------
// Click handlers
// --------------------------------------------------------------------

void UMenuDlg::OnStart()
{
    ClearDescription();
    UE_LOG(LogMenuDlg, Log, TEXT("[MainMenu] Start Game: entering pilot starting location in Janek"));
    if (auto* Menu = GetMenuManager())
    {
#if !UE_BUILD_SHIPPING
        if (FParse::Param(FCommandLine::Get(), TEXT("SSWFullScaleFlight")) &&
            FParse::Param(FCommandLine::Get(), TEXT("SSWTrainingFlightFixture")))
        {
            Menu->StartTestMission();
            return;
        }
#endif
        auto* GI=GetGameInstance();
        auto* Players=GI?GI->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;
        auto* View=GI?GI->GetGameViewportClient():nullptr;
        if (!View || !Players || Players->GetPlayerInfo().Name.IsEmpty() || FApp::IsUnattended())
        {
            Menu->StartFreeFlight();
            return;
        }
        if (Operations) return;
        StopAttractVideo();
        Operations=CampaignOperations::Create(GI,[Weak=TWeakObjectPtr<UMenuDlg>(this)](int32 Enter)
        {
            if (!Weak.IsValid()) return;
            Weak->CloseOperations();
            if (Enter==2)
            {
                if (auto* MenuScreen=Weak->GetMenuManager()) MenuScreen->StartTestMission(false,true);
                return;
            }
            if (Enter)
            {
                if (auto* ScreenManager=Weak->GetMenuManager()) ScreenManager->StartFreeFlight();
            }
            else Weak->StartAttractVideo();
        });
        View->AddViewportWidgetContent(Operations.ToSharedRef(),500);
    }
    else UE_LOG(LogMenuDlg, Error, TEXT("[MainMenu] Start Game: MenuScreen manager unavailable"));
}

void UMenuDlg::OnCampaign()
{
    ClearDescription();
    UE_LOG(LogMenuDlg, Log, TEXT("OnCampaign()"));

    if (Manager)
        Manager->ShowCampaignSelectDlg();
    else
        UE_LOG(LogMenuDlg, Warning, TEXT("Manager is null in OnCampaign()."));
}

void UMenuDlg::OnMission()
{
    ClearDescription();
    UE_LOG(LogMenuDlg, Log, TEXT("OnMission()"));

    if (Manager)
        Manager->ShowModEditorDlg();
    else
        UE_LOG(LogMenuDlg, Warning, TEXT("Manager is null in OnMission()."));
}

void UMenuDlg::OnPlayer()
{
    ClearDescription();
    UE_LOG(LogMenuDlg, Log, TEXT("OnPlayer()"));

    if (Manager)
        Manager->ShowPlayerDlg();
    else
        UE_LOG(LogMenuDlg, Warning, TEXT("Manager is null in OnPlayer()."));
}

void UMenuDlg::OnMultiplayer()
{
    if(!FSSWFeaturePolicy::Multiplayer())return;
    ClearDescription();
    UE_LOG(LogMenuDlg, Warning, TEXT("[MultiplayerNav] CLICK: OnMultiplayer; Manager=%s; enabled=%d"),
        *GetNameSafe(Manager.Get()), BtnMulti && BtnMulti->GetIsEnabled() ? 1 : 0);

    if (!Manager)
    {
        UE_LOG(LogMenuDlg, Error, TEXT("[MultiplayerNav] FAILED: MenuDlg.Manager is null"));
        return;
    }

    APlayerController* PC = GetOwningPlayer();
    if (!PC)
    {
        PC = Manager->GetOwningPlayer();
        UE_LOG(LogMenuDlg, Warning, TEXT("[MultiplayerNav] Menu owner missing, manager owner=%s"), *GetNameSafe(PC));
    }
    if (!PC)
    {
        UE_LOG(LogMenuDlg, Error, TEXT("[MultiplayerNav] FAILED: neither menu nor manager has an owning player"));
        return;
    }

    if (!MultiplayerScreen)
    {
        MultiplayerScreen = CreateWidget<UMultiplayerDlg>(PC, UMultiplayerDlg::StaticClass());
        if (!MultiplayerScreen)
        {
            UE_LOG(LogMenuDlg, Error, TEXT("[MultiplayerNav] FAILED: CreateWidget<UMultiplayerDlg> returned null"));
            return;
        }
        MultiplayerScreen->SetMenuManager(Manager);
        MultiplayerScreen->InitializeDlg(Manager);
        UE_LOG(LogMenuDlg, Warning, TEXT("[MultiplayerNav] CREATED widget=%s class=%s"),
            *GetNameSafe(MultiplayerScreen.Get()), *GetNameSafe(MultiplayerScreen->GetClass()));
    }

    // Build/refresh while this main menu is still visible, then transfer focus.
    MultiplayerScreen->Show();
    if (!MultiplayerScreen->IsInViewport())
    {
        MultiplayerScreen->AddToViewport(300);
    }
    MultiplayerScreen->SetVisibility(ESlateVisibility::Visible);
    MultiplayerScreen->SetIsEnabled(true);
    MultiplayerScreen->SetIsFocusable(true);
    MultiplayerScreen->SetDialogInputEnabled(true);

    // Previously the menu stayed on screen and retained focus. It is now
    // hidden only after the multiplayer widget has been created successfully.
    SetVisibility(ESlateVisibility::Hidden);
    FInputModeGameAndUI InputMode;
    InputMode.SetWidgetToFocus(MultiplayerScreen->TakeWidget());
    InputMode.SetHideCursorDuringCapture(false);
    PC->SetInputMode(InputMode);
    PC->bShowMouseCursor = true;

    UE_LOG(LogMenuDlg, Warning,
        TEXT("[MultiplayerNav] OPEN: viewport=%d visible=%d widget=%s"),
        MultiplayerScreen->IsInViewport() ? 1 : 0,
        MultiplayerScreen->GetVisibility() == ESlateVisibility::Visible ? 1 : 0,
        *GetNameSafe(MultiplayerScreen.Get()));
}

void UMenuDlg::OnOptions()
{
    // Retained as a harmless Blueprint compatibility hook. Settings are in flight.
}

void UMenuDlg::OnTacReference()
{
    ClearDescription();
    UE_LOG(LogMenuDlg, Log, TEXT("OnTacReference()"));

    if (Manager)
        Manager->ShowTacRefDlg();
    else
        UE_LOG(LogMenuDlg, Warning, TEXT("Manager is null in OnTacReference()."));
}

void UMenuDlg::OnQuit()
{
    ClearDescription();
    UE_LOG(LogMenuDlg, Log, TEXT("OnQuit()"));

    if (Manager)
        Manager->ShowExitDlg();
    else
        UE_LOG(LogMenuDlg, Warning, TEXT("Manager is null in OnQuit()."));
}

// --------------------------------------------------------------------
// Hover handlers
// --------------------------------------------------------------------

void UMenuDlg::OnButtonEnter_Start() { SetDescription(AltStart); }
void UMenuDlg::OnButtonExit_Start() { ClearDescription(); }

void UMenuDlg::OnButtonEnter_Campaign() { SetDescription(AltCampaign); }
void UMenuDlg::OnButtonExit_Campaign() { ClearDescription(); }

void UMenuDlg::OnButtonEnter_Mission() { SetDescription(AltMission); }
void UMenuDlg::OnButtonExit_Mission() { ClearDescription(); }

void UMenuDlg::OnButtonEnter_Player() { SetDescription(AltPlayer); }
void UMenuDlg::OnButtonExit_Player() { ClearDescription(); }

void UMenuDlg::OnButtonEnter_Multi() { SetDescription(AltMulti); }
void UMenuDlg::OnButtonExit_Multi() { ClearDescription(); }

void UMenuDlg::OnButtonEnter_Options() { SetDescription(AltOptions); }
void UMenuDlg::OnButtonExit_Options() { ClearDescription(); }

void UMenuDlg::OnButtonEnter_Tac() { SetDescription(AltTac); }
void UMenuDlg::OnButtonExit_Tac() { ClearDescription(); }

void UMenuDlg::OnButtonEnter_Quit() { SetDescription(AltQuit); }
void UMenuDlg::OnButtonExit_Quit() { ClearDescription(); }

// --------------------------------------------------------------------
// Helpers
// --------------------------------------------------------------------

void UMenuDlg::ClearDescription()
{
    if (DescriptionText)
        DescriptionText->SetText(FText::GetEmpty());
}

void UMenuDlg::OnFreeMode()
{
    if (auto* Menu = GetMenuManager()) Menu->StartFreeFlight();
}
void UMenuDlg::OnTestMission()
{
    if (auto* Menu = GetMenuManager()) Menu->StartTestMission();
}

void UMenuDlg::SetDescription(const FString& Text)
{
    if (DescriptionText)
        DescriptionText->SetText(FText::FromString(Text));
}

void UMenuDlg::SetButtonEnabled(UButton* Button, bool bEnable)
{
    if (Button)
        Button->SetIsEnabled(bEnable);
}

void UMenuDlg::EnableMenuButtons(bool bEnable)
{
    SetButtonEnabled(BtnStart, bEnable);
    SetButtonEnabled(BtnFreeMode, bEnable);
    SetButtonEnabled(BtnTestMission, bEnable);
    SetButtonEnabled(BtnCampaign, bEnable);
    SetButtonEnabled(BtnMission, bEnable);
    SetButtonEnabled(BtnPlayer, bEnable);

    // No legacy filesystem gate.
    SetButtonEnabled(BtnMulti, false);

    // Options is a top-level menu entry now (single entry point to all sub-options):
    SetButtonEnabled(BtnOptions, bEnable);

    SetButtonEnabled(BtnTac, bEnable);

    // Quit is always allowed in your legacy logic
    SetButtonEnabled(BtnQuit, true);
}

/* --------------------------------------------------------------------
   ApplyMenuGating
   - MenuDlg gating is based on state, not "first run overlay"
   - First run overlay disabling is handled by MenuScreen
   -------------------------------------------------------------------- */
void UMenuDlg::ApplyMenuGating()
{
    // The launcher owns the other modes. Both Exit and Escape open the quit prompt.
    SetButtonEnabled(BtnStart, true);
    SetButtonEnabled(BtnQuit, true);

}
