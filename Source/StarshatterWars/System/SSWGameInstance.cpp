
// Fill out your copyright notice in the Description page of Project Settings.


#include "SSWGameInstance.h"
#include "CoreGlobals.h"
#include "PlatformAvatarSubsystem.h"
#include "FractalVerseSubsystem.h"

#include "FactionTrainingCatalog.h"
#include "LocalGameStateSubsystem.h"
#include "SSWSessionLobbyGameMode.h"
#include "SSWBootSubsystem.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "OnlineSubsystem.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "PlayerCharacter.h"
#include "Misc/SecureHash.h"
#include "Misc/CommandLine.h"
#include "PilotSaveRecovery.h"
#include "Misc/Parse.h"
#include "MissionUIStyle.h"
#include "PlatformSignInDlg.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "GameFramework/Actor.h"
#include "SimUniverse.h"
#include "Galaxy.h"
#include "Sound.h"
#include "Sim.h"
#include "FormattingUtils.h"

#include "MenuDlg.h"
#include "ExitDlg.h"
#include "FirstTimeDlg.h"
#include "CampaignScreen.h"
#include "MissionLoading.h"
#include "CampaignLoading.h"

#include "PlayerSaveGame.h"
#include "UniverseSaveGame.h" 
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "UObject/UObjectGlobals.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/Paths.h"
#include "Engine/Texture2D.h"
#include "UObject/Package.h" // For data asset support

#include "MusicController.h"
#include "MusicControllerInit.h"
#include "AudioDevice.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h" 
#include "SystemOverview.h"
#include "FontManager.h"

#include "CampaignSave.h"
#include "StarshatterGameDataSubsystem.h"
#include "StarshatterPlayerSubsystem.h"
#include "Campaign.h"
#include "StarshatterAssetRegistrySubsystem.h"

#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "RHI.h"
#include "Slate/DeferredCleanupSlateBrush.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"

#undef UpdateResource
#undef PlaySound


USSWGameInstance::USSWGameInstance(const FObjectInitializer& ObjectInitializer) 
{
}

void USSWGameInstance::OnStart()
{
    if(PilotSaveRecovery::IsRequested())return;
    if (UFractalVerseSubsystem::ProcessRole() != EFractalVerseRole::Disabled) return;
    if (IsRunningDedicatedServer()) return;
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().SetTimerForNextTick(this, &USSWGameInstance::ShowStartupSplashes);
    }
}

void USSWGameInstance::ShowStartupSplashes()
{
    if (GetWorld() && GetWorld()->GetFirstPlayerController<ASSWSessionLobbyController>()) return;
    UWorld* World = GetWorld();
    UGameViewportClient* Viewport = GetGameViewportClient();
    if (!World || !Viewport || World->WorldType != EWorldType::Game ||
        GUsingNullRHI || !FSlateApplication::IsInitialized())
    {
        ShowMainMenuScreen();
        return;
    }

    ShowStartupSplash(0);
}

void USSWGameInstance::ShowStartupSplash(int32 Index)
{
    static const TCHAR* const Art[] = {
        TEXT("/Game/UI/Splash/FractalDevStudios_1080p.FractalDevStudios_1080p"),
        TEXT("/Game/UI/Splash/SSW_OrionLaunch_1080p.SSW_OrionLaunch_1080p")
    };
    UWorld* World = GetWorld();
    UGameViewportClient* Viewport = GetGameViewportClient();
    if (!World || !Viewport || Index >= UE_ARRAY_COUNT(Art))
    {
        ShowMainMenuScreen();
        return;
    }

    UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, Art[Index]);
    if (!Texture)
    {
        UE_LOG(LogTemp, Warning, TEXT("[StartupSplash] Missing %s"), Art[Index]);
        ShowStartupSplash(Index + 1);
        return;
    }

    // The viewport owns the overlay and the image attribute retains its texture.
    // Both source images are 1920x1080. Imported texture padding can change the surface dimensions.
    const auto Brush = FDeferredCleanupSlateBrush::CreateBrush(Texture, FVector2D(1920, 1080));
    const TSharedRef<SWidget> Overlay =
        SNew(SBorder)
        .Padding(0)
        .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor::Black)
        [
            SNew(SScaleBox)
            .Stretch(EStretch::ScaleToFit)
            [
                SNew(SImage)
                .Image_Lambda([Brush]() { return Brush->GetSlateBrush(); })
            ]
        ];

    Viewport->AddViewportWidgetContent(Overlay, 1000);
    UE_LOG(LogTemp, Display, TEXT("[StartupSplash] Showing %s"), *Texture->GetName());

    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle,
        FTimerDelegate::CreateWeakLambda(this,
            [this, WeakViewport = TWeakObjectPtr<UGameViewportClient>(Viewport), Overlay, Index]()
            {
                if (UGameViewportClient* ActiveViewport = WeakViewport.Get())
                    ActiveViewport->RemoveViewportWidgetContent(Overlay);
                ShowStartupSplash(Index + 1);
            }), 1.75f, false);
}

void USSWGameInstance::StartGameTimers()
{
	UWorld* World = GetWorld();
	if (World)
	{
		World->GetTimerManager().SetTimer(TimerHandle, this, &USSWGameInstance::OnGameTimerTick, 1.0f, true);
	}
}

void USSWGameInstance::Print(const FString& A, const FString& B)
{
	const FString Msg = B.IsEmpty() ? A : (A + TEXT(" ") + B);

	UE_LOG(LogTemp, Log, TEXT("%s"), *Msg);

	// Startup/progress messages remain in UE_LOG only; no in-game overlay.
}


void USSWGameInstance::ClearCampaignAssignment()
{
    Campaign::ClearSelection();
    SelectedCampaignIndex=0;SelectedCampaignRowName=NAME_None;SelectedCampaignDisplayName.Empty();CampaignSave=nullptr;
    if(auto* Data=GetSubsystem<UStarshatterGameDataSubsystem>())
    {
        Data->CampaignIndex=INDEX_NONE;Data->SelectedCampaignRowName=NAME_None;Data->SetActiveCampaign(FS_Campaign{});
    }
    if(auto* Timer=GetSubsystem<UTimerSubsystem>())Timer->SetCampaignSave(nullptr);
}

bool USSWGameInstance::RestoreSavedActiveCampaign()
{
    // Idempotent: menu construction and the Missions driver may both request restoration.
    UStarshatterPlayerSubsystem* PlayerSS = GetSubsystem<UStarshatterPlayerSubsystem>();
    UStarshatterGameDataSubsystem* DataSS = GetSubsystem<UStarshatterGameDataSubsystem>();
    if (!PlayerSS || !DataSS)
        return false;

    if (!PlayerSS->HasLoaded() && !PlayerSS->LoadPlayer())
    {
        UE_LOG(LogTemp, Warning, TEXT("[CampaignRestore] Player save could not be read"));
        return false;
    }

    if (!PlayerSS->HadExistingSaveOnLoad())
    {
        ClearCampaignAssignment();
        UE_LOG(LogTemp, Log, TEXT("[CampaignRestore] No existing player save; campaign not selected"));
        return false;
    }

    const FS_PlayerGameInfo& SavedPlayer = PlayerSS->GetPlayerInfo();
    const int32 SavedIndex = SavedPlayer.Campaign; // 1-based, as stored by CampaignSelectDlg
    if (SavedIndex <= 0)
    {
        ClearCampaignAssignment();
        return false;
    }

    // LoadAll belongs to the normal EGameMode::INIT pipeline. Never invoke it here.
    if (!DataSS->IsLoaded())
    {
        UE_LOG(LogTemp, Log, TEXT("[CampaignRestore] Data subsystem not ready; deferred"));
        return false;
    }

    const FS_Campaign* SavedCampaign = DataSS->GetCampaignByIndex1Based(SavedIndex);
    if(SavedCampaign && SavedIndex==Campaign::TRAINING_CAMPAIGN)
    {FString Error;SavedCampaign=FactionTrainingCatalog::Resolve(*SavedCampaign,EEMPIRE_NAME(SavedPlayer.Empire),Error);}
    if (!SavedCampaign || !SavedCampaign->bAvailable)
    {
        UE_LOG(LogTemp, Warning, TEXT("[CampaignRestore] Invalid/unavailable saved campaign index=%d"), SavedIndex);
        return false;
    }

    if (!SavedPlayer.CampaignRowName.IsNone() &&
        SavedPlayer.CampaignRowName != SavedCampaign->RowName)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[CampaignRestore] Saved row mismatch: index=%d saved=%s resolved=%s; refusing to change campaigns"),
            SavedIndex, *SavedPlayer.CampaignRowName.ToString(), *SavedCampaign->RowName.ToString());
        return false;
    }

    Campaign* Live = Campaign::GetCampaign();
    if (!Live || Live->GetCampaignId() != SavedIndex || FString(UTF8_TO_TCHAR(Live->GetName()))!=SavedCampaign->Name)
    {
        if (!Campaign::SelectFromData(*SavedCampaign))
        {
            UE_LOG(LogTemp, Error, TEXT("[CampaignRestore] SelectFromData failed for %s"), *SavedCampaign->Name);
            return false;
        }
        Live = Campaign::GetCampaign();
        if (!Live)
            return false;
        Live->Start();
    }

    DataSS->CampaignIndex = SavedIndex - 1;
    DataSS->SelectedCampaignRowName = SavedCampaign->RowName;
    SelectedCampaignIndex = SavedIndex;
    SelectedCampaignRowName = SavedCampaign->RowName;
    SelectedCampaignDisplayName = SavedCampaign->Name;

    // Do not create/reset a campaign save. A saved slot is loaded only if it exists.
    if (!CampaignSave || CampaignSave->CampaignRowName != SavedCampaign->RowName)
    {
        const FString Slot = GetCampaignSaveSlot(SavedCampaign->RowName);
        if (UGameplayStatics::DoesSaveGameExist(Slot, 0))
            LoadOrCreateCampaignSave(SavedIndex, SavedCampaign->RowName, SavedCampaign->Name);
    }

    UE_LOG(LogTemp, Log, TEXT("[CampaignRestore] Active campaign='%s' id=%d missions=%d"),
        *SavedCampaign->Name, SavedIndex, Live->GetMissionList().size());
    return true;
}

void USSWGameInstance::ShowPlatformSignIn(APlayerController* PC)
{
    if (PlatformSignInView || !GetGameViewportClient()) return;

    UClass* ScreenClass = UPlatformSignInDlg::StaticClass();
    if (auto* Assets = GetSubsystem<UStarshatterAssetRegistrySubsystem>())
    {
        UClass* Registered = Assets->GetWidgetClass(TEXT("UI.PlatformSignInClass")).Get();
        if (Registered && Registered->IsChildOf(UPlatformSignInDlg::StaticClass()))
            ScreenClass = Registered;
    }
    PlatformSignInView = CreateWidget<UPlatformSignInDlg>(PC, ScreenClass);
    if (!PlatformSignInView) return;

    PlatformSignInView->AddToViewport(200);
    PC->SetInputMode(FInputModeUIOnly());
    PC->SetShowMouseCursor(true);
}

TSharedRef<SWidget> USSWGameInstance::BuildPlatformSignInContent()
{
    const auto LoadBrush = [](const TCHAR* Path, FVector2D Size) {
        return FDeferredCleanupSlateBrush::CreateBrush(LoadObject<UTexture2D>(nullptr, Path), Size);
    };
    const auto Splash = LoadBrush(
        TEXT("/Game/UI/Splash/SSW_OrionLaunch_1080p.SSW_OrionLaunch_1080p"), FVector2D(1920, 1080));
    const auto Power = LoadBrush(
        TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_OnOff_256x256.T_OnOff_256x256"), FVector2D(22, 22));
    const auto ExitNormal = LoadBrush(
        TEXT("/Game/SciFiUIComponents/Textures/Button/T_Btn01Red_n.T_Btn01Red_n"), FVector2D(420, 48));
    const auto ExitPressed = LoadBrush(
        TEXT("/Game/SciFiUIComponents/Textures/Button/T_Btn01Red_p.T_Btn01Red_p"), FVector2D(420, 48));
    const auto ExitStyle = MakeShared<FButtonStyle>(FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button"));
    ExitStyle->SetNormal(*ExitNormal->GetSlateBrush())
        .SetHovered(*ExitNormal->GetSlateBrush())
        .SetPressed(*ExitPressed->GetSlateBrush());

    const auto ProviderNormal = LoadBrush(
        TEXT("/Game/SciFiUIComponents/Textures/Button/T_Btn01Blue_n.T_Btn01Blue_n"), FVector2D(420, 54));
    const auto ProviderPressed = LoadBrush(
        TEXT("/Game/SciFiUIComponents/Textures/Button/T_Btn01Blue_p.T_Btn01Blue_p"), FVector2D(420, 54));
    const auto ProviderStyle = MakeShared<FButtonStyle>(FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button"));
    ProviderStyle->SetNormal(*ProviderNormal->GetSlateBrush())
        .SetHovered(*ProviderNormal->GetSlateBrush())
        .SetPressed(*ProviderPressed->GetSlateBrush());

    const auto SignInButton = [this, ProviderStyle, ProviderNormal, ProviderPressed](
        const FText& Label, FName Provider, const TCHAR* LogoPath) {
        UTexture2D* Logo = LoadObject<UTexture2D>(nullptr, LogoPath, nullptr, LOAD_NoWarn);
        auto Content = SNew(SHorizontalBox);
        if (Logo)
        {
            const auto Brush = FDeferredCleanupSlateBrush::CreateBrush(
                Logo, FVector2D(34, 34));
            Content->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 12, 0)
                [SNew(SImage).Image_Lambda([Brush] { return Brush->GetSlateBrush(); })];
        }
        Content->AddSlot().VAlign(VAlign_Center)
            [SNew(STextBlock).Text(Label).Font(MissionUIStyle::GetInfoValueFont(18))];

        return SNew(SButton).ButtonStyle(&ProviderStyle.Get())
            .IsEnabled_Lambda([this, Provider] { return !PendingPlatformIdentity.IsValid() &&
                (UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Client || Provider==TEXT("EOS")); })
            .ContentPadding(FMargin(16.f, 10.f))
            .OnClicked_Lambda([this, Provider, ProviderStyle, ProviderNormal, ProviderPressed] {
                BeginPlatformSignIn(Provider);
                return FReply::Handled();
            })
            [Content];
    };

    return SNew(SOverlay)
        + SOverlay::Slot()
        [
            SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
            [SNew(SImage).Image_Lambda([Splash] { return Splash->GetSlateBrush(); })]
        ]
        + SOverlay::Slot()
        [
            SNew(SBorder)
            .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(0.f, 0.f, 0.f, .32f))
        ]
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
        [
            SNew(SBorder)
            .Padding(24.f)
            .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(.025f, .04f, .065f, .96f))
            [
                SNew(SBox).WidthOverride(420.f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 16)
                    [SNew(STextBlock).Text(NSLOCTEXT("SSWSignIn", "Heading", "SIGN IN"))
                        .Font(MissionUIStyle::GetHeaderFont(28))]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
                    [SignInButton(NSLOCTEXT("SSWSignIn", "Epic", "Sign in with Epic Games"), TEXT("EOS"),
                        TEXT("/Game/UI/SignIn/T_EpicGamesLogo.T_EpicGamesLogo"))]
                    + SVerticalBox::Slot().AutoHeight()
                    [SignInButton(NSLOCTEXT("SSWSignIn", "Steam", "Sign in with Steam"), TEXT("STEAM"),
                        TEXT("/Game/UI/SignIn/T_SteamLogo.T_SteamLogo"))]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 0)
                    [SAssignNew(PlatformSignInStatus, STextBlock).AutoWrapText(true)
                        .Text(NSLOCTEXT("SSWSignIn", "Prompt", "Sign in to continue."))]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 16, 0, 0)
                    [
                        SNew(SButton).ButtonStyle(&ExitStyle.Get())
                        .ToolTip(MissionUIStyle::MakeToolTip(NSLOCTEXT("SSWSignIn", "Quit", "Exit to Windows")))
                        .HAlign(HAlign_Center).ContentPadding(FMargin(12, 10))
                        .OnClicked_Lambda([this, ExitStyle, ExitNormal, ExitPressed] {
                            UKismetSystemLibrary::QuitGame(this, nullptr, EQuitPreference::Quit, true);
                            return FReply::Handled();
                        })
                        [
                            SNew(SImage).Image_Lambda([Power] { return Power->GetSlateBrush(); })
                        ]
                    ]
                ]
            ]
        ];
}

namespace
{
    // One store launch per process. Consume the inherited value before starting any game services.
    FString PendingEpicStoreToken;
}

void USSWGameInstance::BeginPlatformSignIn(FName Provider)
{
    if (PendingPlatformIdentity) return;
    FString LauncherProvider;
    FParse::Value(FCommandLine::Get(), TEXT("SSWLauncherProvider="), LauncherProvider);
    const bool bLauncherAttempt = !PlatformSignInView && LauncherProvider == Provider.ToString();
    if (!PlatformSignInStatus && !bLauncherAttempt) return;
    const bool bStore = bLauncherAttempt && Provider == TEXT("EOS") && FParse::Param(FCommandLine::Get(), TEXT("SSWEpicStore"));
    FString StoreToken;
    if (bStore) StoreToken = MoveTemp(PendingEpicStoreToken);
    IOnlineSubsystem* Online = IOnlineSubsystem::Get(Provider);
    PendingPlatformIdentity = Online ? Online->GetIdentityInterface() : nullptr;
    if (!PendingPlatformIdentity || (bStore && StoreToken.IsEmpty()))
    {
        FinishPlatformSignIn(Provider, false, FString());
        return;
    }

    if (PlatformSignInStatus)
        PlatformSignInStatus->SetText(NSLOCTEXT("SSWSignIn", "Connecting", "Signing in..."));
    // Steam may complete synchronously. Retain the interface through the call.
    const IOnlineIdentityPtr Identity = PendingPlatformIdentity;
    if (Identity->GetLoginStatus(0) == ELoginStatus::LoggedIn)
    {
        const FUniqueNetIdPtr Id = Identity->GetUniquePlayerId(0);
        FinishPlatformSignIn(Provider, Id.IsValid(), Id.IsValid() ? Id->ToString() : FString());
        return;
    }

    PlatformLoginHandle = Identity->AddOnLoginCompleteDelegate_Handle(0,
        FOnLoginCompleteDelegate::CreateWeakLambda(this,
            [this, Provider](int32, bool bSuccess, const FUniqueNetId& Id, const FString&) {
                FinishPlatformSignIn(Provider, bSuccess && Id.IsValid(), bSuccess ? Id.ToString() : FString());
            }));
    const FOnlineAccountCredentials Credentials(
        bStore ? TEXT("refreshtoken") :
        Provider == TEXT("EOS") ? (bLauncherAttempt ? TEXT("persistentauth") : TEXT("accountportal")) : TEXT(""), TEXT(""), StoreToken);
    if (!Identity->Login(0, Credentials) && PendingPlatformIdentity)
        FinishPlatformSignIn(Provider, false, FString());
}

void USSWGameInstance::ClearPlatformSignInRequest()
{
    if (PendingPlatformIdentity && PlatformLoginHandle.IsValid())
        PendingPlatformIdentity->ClearOnLoginCompleteDelegate_Handle(0, PlatformLoginHandle);
    PlatformLoginHandle.Reset();
    PendingPlatformIdentity.Reset();
}

void USSWGameInstance::FinishPlatformSignIn(FName Provider, bool bSuccess, const FString& AccountId)
{
    const FString DisplayName = bSuccess && PendingPlatformIdentity
        ? PendingPlatformIdentity->GetPlayerNickname(0).TrimStartAndEnd() : FString();
    ClearPlatformSignInRequest();

    auto* Players = GetSubsystem<UStarshatterPlayerSubsystem>();
    FString ExpectedSteamAccount;
    if (!PlatformSignInView && Provider == TEXT("STEAM"))
        FParse::Value(FCommandLine::Get(), TEXT("SSWLauncherSteamAccount="), ExpectedSteamAccount);
    if (AccountId.IsEmpty() || DisplayName.IsEmpty() || !Players ||
        (!ExpectedSteamAccount.IsEmpty() && AccountId != ExpectedSteamAccount))
    {
        if (!PlatformSignInView)
            if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
                ShowPlatformSignIn(PC);
        if (PlatformSignInStatus)
            PlatformSignInStatus->SetText(Provider == TEXT("STEAM")
                ? NSLOCTEXT("SSWSignIn", "SteamFailed", "Sign into the Steam client and try again.")
                : NSLOCTEXT("SSWSignIn", "EpicFailed", "Epic sign-in did not complete. Try again."));
        return;
    }

    if (UFractalVerseSubsystem::ProcessRole()==EFractalVerseRole::Client)
    {
        // Authentication only. Career/profile state arrives from the server, never local saves.
        PlatformPilotName=DisplayName;
        if (auto* Avatars=GetSubsystem<UPlatformAvatarSubsystem>()) Avatars->SetAccount(Provider,AccountId);
        if (PlatformSignInView) PlatformSignInView->RemoveFromParent();
        PlatformSignInView=nullptr; PlatformSignInStatus.Reset();
        UE_LOG(LogTemp,Display,TEXT("[FractalVerseClient] Platform sign-in complete; awaiting verified server pilot."));
        return;
    }

    const FString AccountKey = Provider.ToString() + TEXT(":") + AccountId;
    const FString AccountSlot = TEXT("PlayerSave_") + FMD5::HashAnsiString(*AccountKey);
    if (Players->GetSlotName() != AccountSlot)
    {
        CampaignSave = nullptr;
        if (auto* Timer = GetSubsystem<UTimerSubsystem>())
            Timer->ClearCampaignSave();
    }
    Players->SetSaveSlot(AccountSlot, 0);
    Players->ResetToDefaults();
    if (!Players->LoadFromBoot())
    {
        if (!PlatformSignInView)
            if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
                ShowPlatformSignIn(PC);
        if (PlatformSignInStatus)
            PlatformSignInStatus->SetText(NSLOCTEXT("SSWSignIn", "ProfileFailed", "Could not load this account's pilot save."));
        return;
    }
    if (auto* Avatars = GetSubsystem<UPlatformAvatarSubsystem>())
        Avatars->SetAccount(Provider, AccountId);
    PlatformPilotName = DisplayName;
    Players->GetMutablePlayerInfo().Name = DisplayName;
    PlayerCharacter::SetWorldContext(this);
    if (PlayerCharacter* Pilot = PlayerCharacter::GetCurrentPlayer())
        Pilot->FromPlayerInfo(Players->GetPlayerInfo());

    if (PlatformSignInView)
        PlatformSignInView->RemoveFromParent();
    PlatformSignInView = nullptr;
    PlatformSignInStatus.Reset();
    LoadOrCreateUniverse();
    ShowMainMenuScreen();
}

void USSWGameInstance::ShowMainMenuScreen()
{
    if (UFractalVerseSubsystem::ProcessRole()==EFractalVerseRole::Client)
    {
        // During migration the connection review owns presentation; no local career/menu boot.
        if (auto* Online=IOnlineSubsystem::Get(TEXT("EOS")))
            if (auto Identity=Online->GetIdentityInterface(); Identity && Identity->GetLoginStatus(0)!=ELoginStatus::LoggedIn)
                PlatformPilotName.Empty();
        if (PlatformPilotName.IsEmpty() && !PendingPlatformIdentity)
        {
            FString Provider; FParse::Value(FCommandLine::Get(),TEXT("SSWLauncherProvider="),Provider);
            if (!bLauncherPlatformSignInStarted && Provider==TEXT("EOS"))
            { bLauncherPlatformSignInStarted=true; BeginPlatformSignIn(TEXT("EOS")); }
            else if (auto* PC=UGameplayStatics::GetPlayerController(this,0)) ShowPlatformSignIn(PC);
        }
        return;
    }

    if (GetWorld() && GetWorld()->GetFirstPlayerController<ASSWSessionLobbyController>()) return;
    FString LauncherProvider;
    FParse::Value(FCommandLine::Get(), TEXT("SSWLauncherProvider="), LauncherProvider);
    const bool bLauncherSignIn = LauncherProvider == TEXT("EOS") || LauncherProvider == TEXT("STEAM");
    if ((bLauncherSignIn || GetDefault<USSWDiagnosticsSettings>()->bRequirePlatformSignIn) &&
        PlatformPilotName.IsEmpty())
    {
        if (bLauncherSignIn && !bLauncherPlatformSignInStarted)
        {
            bLauncherPlatformSignInStarted = true;
            BeginPlatformSignIn(FName(*LauncherProvider));
        }
        else if (!PendingPlatformIdentity)
        {
            if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
                ShowPlatformSignIn(PC);
        }
        return;
    }

	RestoreSavedActiveCampaign();
	RemoveScreens();

	UWorld* World = GetWorld();
	if (!World)
	{
		UE_LOG(LogTemp, Error, TEXT("[ShowMainMenuScreen]: World is NULL"));
		return;
	}

	APlayerController* PC = UGameplayStatics::GetPlayerController(World, 0);
	if (!PC)
	{
		UE_LOG(LogTemp, Error, TEXT("[ShowMainMenuScreen]: PC is NULL"));
		return;
	}

	if (!MenuScreenWidgetClass)
	{
		UE_LOG(LogTemp, Error, TEXT("[ShowMainMenuScreen]: MenuScreenWidgetClass is NULL"));
		return;
	}

	if (!MenuScreenWidgetClass->IsChildOf(UMenuScreen::StaticClass()))
	{
		UE_LOG(LogTemp, Error, TEXT("[ShowMainMenuScreen]: MenuScreenWidgetClass '%s' is not derived from UMenuScreen"),
			*GetNameSafe(MenuScreenWidgetClass));
		return;
	}

	UE_LOG(LogTemp, Warning, TEXT("[ShowMainMenuScreen]: Creating MenuScreen from class '%s'"),
		*GetNameSafe(MenuScreenWidgetClass));

	MenuScreen = CreateWidget<UMenuScreen>(PC, MenuScreenWidgetClass);
	if (!MenuScreen)
	{
		UE_LOG(LogTemp, Error, TEXT("[ShowMainMenuScreen]: Failed to create MenuScreen"));
		return;
	}

	UMenuScreen* Screen = MenuScreen.Get();

	Screen->AddToViewport(100);
	Screen->SetVisibility(ESlateVisibility::Visible);

	// Let NativeConstruct() handle Initialize(GetGameInstance()).
	Screen->Setup();
	Screen->Show();

	if (UBaseScreen* Top = Screen->GetCurrentDialog())
	{
		FInputModeUIOnly InputMode;
		InputMode.SetWidgetToFocus(Top->TakeWidget());
		InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		PC->SetInputMode(InputMode);
		PC->SetShowMouseCursor(true);
		PC->bEnableClickEvents = true;
		PC->bEnableMouseOverEvents = true;
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("ShowMainMenuScreen: No CurrentDialog after Show()"));
	}
}


void USSWGameInstance::ShowOperationsAfterLevelLoad()
{
	RemoveScreens();

	UWorld* World = GetWorld();
	if (!World)
	{
		UE_LOG(LogTemp, Error,
			TEXT("[GI] ShowOperationsAfterLevelLoad: World is NULL"));
		return;
	}

	APlayerController* PC =
		UGameplayStatics::GetPlayerController(World, 0);

	if (!PC)
	{
		UE_LOG(LogTemp, Error,
			TEXT("[GI] ShowOperationsAfterLevelLoad: PlayerController is NULL"));
		return;
	}

	if (!MenuScreenWidgetClass)
	{
		UE_LOG(LogTemp, Error,
			TEXT("[GI] ShowOperationsAfterLevelLoad: MenuScreenWidgetClass is NULL"));
		return;
	}

	MenuScreen =
		CreateWidget<UMenuScreen>(
			PC,
			MenuScreenWidgetClass);

	if (!MenuScreen)
	{
		UE_LOG(LogTemp, Error,
			TEXT("[GI] ShowOperationsAfterLevelLoad: failed to create MenuScreen"));
		return;
	}

	UMenuScreen* Screen = MenuScreen.Get();

	Screen->AddToViewport(100);
	Screen->SetVisibility(ESlateVisibility::Visible);
	Screen->Setup();

	// Reuse the existing MenuScreen -> Campaign/Operations entry path.
	Screen->ReturnFromMissionBriefing();

	PC->bShowMouseCursor = true;
	PC->bEnableClickEvents = true;
	PC->bEnableMouseOverEvents = true;

	if (UBaseScreen* Top = Screen->GetCurrentDialog())
	{
		FInputModeGameAndUI InputMode;
		InputMode.SetWidgetToFocus(Top->TakeWidget());
		InputMode.SetLockMouseToViewportBehavior(
			EMouseLockMode::DoNotLock);
		InputMode.SetHideCursorDuringCapture(false);

		PC->SetInputMode(InputMode);
	}

	UE_LOG(LogTemp, Warning,
		TEXT("[GI] Starfield loaded -> Operations shown"));
}


void USSWGameInstance::HandlePostLoadMap(
	UWorld* LoadedWorld)
{
	if (!LoadedWorld || !bShowOperationsAfterLevelLoad)
	{
		return;
	}

	// The flag is set immediately before opening the Operations Starfield.
	// Do not compare the raw package name here: PIE prefixes world/package
	// names (for example UEDPIE_0_Starfield), which breaks exact matches.
	const FString MapName =
		UGameplayStatics::GetCurrentLevelName(
			LoadedWorld,
			true);

	UE_LOG(LogTemp, Warning,
		TEXT("[GI] PostLoadMap: World=%s Map=%s -> scheduling Operations UI"),
		*GetNameSafe(LoadedWorld),
		*MapName);

	// Consume before creating UI so this transition cannot run twice.
	bShowOperationsAfterLevelLoad = false;

	// Give the new world's PlayerController and viewport one frame to settle.
	LoadedWorld->GetTimerManager().SetTimerForNextTick(
		this,
		&USSWGameInstance::ShowOperationsAfterLevelLoad);
}


void USSWGameInstance::LoadTransitionScreen()
{
	UWorld* World = GetWorld();
	if (World)
	{
		APlayerController* PlayerController = World->GetFirstPlayerController();
		if (PlayerController)
		{
			FInputModeUIOnly InputModeData;
			PlayerController->SetInputMode(InputModeData);
			PlayerController->SetShowMouseCursor(false);
			PlayerController->bShowMouseCursor = false; UGameplayStatics::OpenLevel(this, "Transition");
		}
	}
}

void USSWGameInstance::Init()
{
#if PLATFORM_WINDOWS
    constexpr const TCHAR* TokenKey = TEXT("SSW_EOS_REFRESH_TOKEN");
    FString InheritedToken = FPlatformMisc::GetEnvironmentVariable(TokenKey);
    if (!InheritedToken.IsEmpty())
    {
        FPlatformMisc::SetEnvironmentVar(TokenKey, TEXT(""));
        if (FParse::Param(FCommandLine::Get(), TEXT("SSWEpicStore")))
            PendingEpicStoreToken = MoveTemp(InheritedToken);
    }
#endif
    if(PilotSaveRecovery::IsRequested()){PilotSaveRecovery::RunRequested();return;}
	Super::Init();
    // Game HUD messages use their own panels; Unreal diagnostics stay in the log.
    GAreScreenMessagesEnabled = false;
	USound::SetWorldContext(this);

	FCoreUObjectDelegates::PostLoadMapWithWorld.RemoveAll(this);
	FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(
		this,
		&USSWGameInstance::HandlePostLoadMap);

	UE_LOG(LogTemp, Log, TEXT("[GI] Init"));
}

void USSWGameInstance::SetActiveWidget(UUserWidget* Widget)
{
	ActiveWidget = Widget;
}

UUserWidget* USSWGameInstance::GetActiveWidget() {
	return ActiveWidget;
}

Campaign* USSWGameInstance::GetAgentTrainingCampaign()
{
    const auto* Pilot=PlayerCharacter::GetCurrentPlayer();const auto Empire=Pilot?Pilot->GetEmpire():EEMPIRE_NAME::Terellian;
    if(AgentTrainingCampaign && FString(UTF8_TO_TCHAR(AgentTrainingCampaign->GetName()))!=FactionTrainingCatalog::Title(Empire))AgentTrainingCampaign.Reset();
    if (!AgentTrainingCampaign)
        if (auto* Data = GetSubsystem<UStarshatterGameDataSubsystem>())
            if (const auto* Base = Data->GetCampaignByIndex1Based(Campaign::TRAINING_CAMPAIGN))
            {
                FString Error;if(const auto* Row=FactionTrainingCatalog::Resolve(*Base,Empire,Error))AgentTrainingCampaign=MakeShareable(Campaign::CreateFromData(*Row));
                else UE_LOG(LogTemp,Error,TEXT("[Training] %s"),*Error);
            }
    return AgentTrainingCampaign.Get();
}

void USSWGameInstance::Shutdown()
{
    if(PilotSaveRecovery::IsRequested())return;
    if (UFractalVerseSubsystem::ProcessRole() != EFractalVerseRole::Disabled)
    {
        FCoreUObjectDelegates::PostLoadMapWithWorld.RemoveAll(this);
        Super::Shutdown();
        return;
    }
    if(auto* State=GetSubsystem<ULocalGameStateSubsystem>())State->SaveAtExit();
    if(!IsRunningCommandlet() && !IsTrainingTestSession()){SaveCampaign();SaveUniverse();}
    ClearPlatformSignInRequest();
    if (PlatformSignInView)
        PlatformSignInView->RemoveFromParent();
    PlatformSignInView = nullptr;
    PlatformSignInStatus.Reset();

	USound::SetWorldContext(nullptr);
	FCoreUObjectDelegates::PostLoadMapWithWorld.RemoveAll(this);

	Super::Shutdown();

    // Game instance subsystems release their EOS interfaces during Super::Shutdown.
    // Editor play sessions may share the process-wide EOS instance.
    if (IsRunningGame() && IOnlineSubsystem::DoesInstanceExist(TEXT("EOS")))
        IOnlineSubsystem::Destroy(TEXT("EOS"));

	if (FAudioDevice* AudioDevice = GEngine->GetMainAudioDeviceRaw())
	{
		AudioDevice->Flush(nullptr); // Stops all active sounds immediately
	}
	ClearCampaignUIBundle();
}

bool USSWGameInstance::InitGame()
{
	return false;
}

void USSWGameInstance::InitializeScreens()
{
	UStarshatterAssetRegistrySubsystem* Assets =
		GetSubsystem<UStarshatterAssetRegistrySubsystem>();

	if (!ensure(Assets))
	{
		return;
	}

	// MenuScreen
	MenuScreenWidgetClass = Assets->GetWidgetClass(TEXT("UI.MenuScreenClass"), true);
	if (!ensureMsgf(MenuScreenWidgetClass,
		TEXT("[UI] UI.MenuScreenClass not bound or not a widget class")))
	{
		return;
	}

	// FirstRunDlg
	FirstTimeDlgWidgetClass = Assets->GetWidgetClass(TEXT("UI.FirstTimeDlgClass"), true);
	if (!ensureMsgf(FirstTimeDlgWidgetClass,
		TEXT("[UI] UI.FirstTimeDlgClass not bound or not a widget class")))
	{
		return;
	}

	// Exit/Quit dialog
	ExitDlgWidgetClass = Assets->GetWidgetClass(TEXT("UI.ExitDlgClass"), /*bLoadNow=*/true);

	if (!ExitDlgWidgetClass)
	{
		// This is almost always because Project Settings is bound to WB_QuitDlg (WidgetBlueprint)
		// instead of WB_QuitDlg_C (GeneratedClass).
		UE_LOG(LogTemp, Error,
			TEXT("[UI] UI.ExitDlgClass invalid. Bind the GENERATED CLASS (_C) in Project Settings. "
				"Example: /Game/Screens/WB_QuitDlg.WB_QuitDlg_C"));

		return;
	}
}

void USSWGameInstance::RemoveScreens()
{
	if (MenuScreen)
	{
		MenuScreen->TearDown();
		MenuScreen->RemoveFromParent();
		MenuScreen = nullptr;
	}
	
	if (CampaignScreen) {
		//RemoveCampaignScreen();
	}
	if (CampaignLoading) {
		//RemoveCampaignLoadScreen();
	}
	if (MainMenuDlg) {
		//RemoveMainMenuScreen();
	}
	if (MissionLoadingScreen) {
		//RemoveMissionBriefingScreen();
	}
}

void USSWGameInstance::OnGameTimerTick()
{
	SetGameTime(GetGameTime() + 1);
	SetCampaignTime(GetCampaignTime() + 1);
	UE_LOG(LogTemp, Log, TEXT("Campaign Timer: %d"), GetCampaignTime());
}

void USSWGameInstance::SetActiveCampaign(FS_Campaign campaign)
{
	ActiveCampaign = campaign;
}

void USSWGameInstance::SetActiveCampaignNr(int active)
{
	ActiveCampaignNr = active;
}

void USSWGameInstance::SetSelectedMissionNr(int active)
{
	SelectionMissionNr = active;
}

void USSWGameInstance::SetSelectedActionNr(int active)
{
	SelectionActionNr = active;
}

void USSWGameInstance::SetSelectedRosterNr(int active)
{
	SelectionRosterNr = active;
}

void USSWGameInstance::SetCampaignActive(bool bIsActive)
{
	bIsActiveCampaign = bIsActive;
}

FS_Campaign USSWGameInstance::GetActiveCampaign()
{
	return ActiveCampaign;
}

int USSWGameInstance::GetActiveCampaignNr()
{
	return ActiveCampaignNr;
}

int USSWGameInstance::GetSelectedMissionNr()
{
	return SelectionMissionNr;
}

int USSWGameInstance::GetSelectedActionNr()
{
	return SelectionActionNr;
}

int USSWGameInstance::GetSelectedRosterNr()
{
	return SelectionRosterNr;
}

bool USSWGameInstance::GetCampaignActive()
{
	return bIsActiveCampaign;
}

void USSWGameInstance::SetGameTime(int64 time)
{
	GameTime = time;
}

int64 USSWGameInstance::GetGameTime()
{
	return GameTime;
}

void USSWGameInstance::SetCampaignTime(int64 time)
{
	CampaignTime = time;
}

int64 USSWGameInstance::GetCampaignTime()
{
	return CampaignTime;
}


UTexture2D* USSWGameInstance::LoadPNGTextureFromFile(const FString& Path)
{
	TArray<uint8> FileData;
	if (!FFileHelper::LoadFileToArray(FileData, *Path)) {
		UE_LOG(LogTemp, Error, TEXT("Failed to load file: %s"), *Path);
		return nullptr;
	}

	// Get image wrapper for PNG
	IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
	TSharedPtr<IImageWrapper> ImageWrapper = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);

	// Decode PNG
	if (ImageWrapper.IsValid() && ImageWrapper->SetCompressed(FileData.GetData(), FileData.Num())) {
		TArray<uint8> RawData;
		
		if (ImageWrapper->GetRaw(ERGBFormat::RGBA, 8, RawData)) {
			int32 Width = ImageWrapper->GetWidth();
			int32 Height = ImageWrapper->GetHeight();

			// Create the texture
			UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, PF_R8G8B8A8);
			if (!Texture) return nullptr;

			// Lock and fill mip data
			void* TextureData = Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
			FMemory::Memcpy(TextureData, RawData.GetData(), RawData.Num());
			Texture->GetPlatformData()->Mips[0].BulkData.Unlock();

			// Update texture
			Texture->UpdateResource();
			return Texture;
		}
	}

	UE_LOG(LogTemp, Error, TEXT("Failed to decode PNG: %s"), *FilePath);
	return nullptr;
}

void USSWGameInstance::GetCampaignCombatant(int id, ECOMBATGROUP_TYPE Type) {
// Filters Table by Active in campaign
}

TArray<FS_Combatant> USSWGameInstance::GetCombatantList()
{
	return CampaignData[PlayerInfo.Campaign].Combatant;
}

void USSWGameInstance::SetupMusicController()
{
	UWorld* World = GetWorld();
	if (!World) return;

	if (TActorIterator<AMusicController> It(World); It)
	{
		return; // already exists
	}

	FVector Location = FVector(-1000, 0, 0);
	World->SpawnActor<AMusicController>(AMusicController::StaticClass(), Location, FRotator::ZeroRotator);
}

void USSWGameInstance::EnsureSystemOverview(UObject* InWorldContext, int32 Resolution)
{
	if (!InWorldContext)
	{
		UE_LOG(LogTemp, Warning, TEXT("EnsureSystemOverview: InWorldContext is null"));
		return;
	}

	UWorld* World = InWorldContext->GetWorld();
	if (!World)
	{
		UE_LOG(LogTemp, Warning, TEXT("EnsureSystemOverview: World is null"));
		return;
	}

	EnsureOverviewRT(Resolution);
	EnsureOverviewActor(World);

	if (OverviewActor && OverviewRT)
	{
		OverviewActor->SetRenderTarget(OverviewRT);
		OverviewActor->ConfigureCaptureForUI();
	}
}

void USSWGameInstance::EnsureOverviewRT(int32 Resolution)
{
	Resolution = FMath::Clamp(Resolution, 256, 4096);

	// If RT exists but wrong size, recreate it (optional).
	if (OverviewRT && OverviewRT.Get())
	{
		if (OverviewRT->SizeX == Resolution && OverviewRT->SizeY == Resolution)
		{
			return;
		}

		// Recreate to new size
		OverviewRT = nullptr;
	}

	// IMPORTANT: Outer = GameInstance, so it survives widget rebuilds and UI transitions
	OverviewRT = NewObject<UTextureRenderTarget2D>(this, TEXT("RT_SystemOverview"), RF_Transient);
	if (!OverviewRT)
	{
		UE_LOG(LogTemp, Error, TEXT("EnsureOverviewRT: Failed to allocate OverviewRT"));
		return;
	}

	OverviewRT->RenderTargetFormat = RTF_RGBA16f;
	OverviewRT->ClearColor = FLinearColor::Black;
	OverviewRT->bAutoGenerateMips = false;
	OverviewRT->InitAutoFormat(Resolution, Resolution);
	OverviewRT->UpdateResourceImmediate(true);

	UE_LOG(LogTemp, Log, TEXT("EnsureOverviewRT: Created OverviewRT %s (%dx%d) Outer=%s"),
		*GetNameSafe(OverviewRT.Get()), OverviewRT->SizeX, OverviewRT->SizeY, *GetNameSafe(this));
}

void USSWGameInstance::EnsureOverviewActor(UWorld* World)
{
	if (!World)
	{
		return;
	}

	// Actor is world-owned. GI holds a reference and respawns if level/world changes.
	if (OverviewActor && IsValid(OverviewActor))
	{
		if (OverviewActor->GetWorld() == World)
		{
			return;
		}

		// Different world (level travel): drop pointer so we respawn
		OverviewActor = nullptr;
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.Name = TEXT("SystemOverviewActor");

	// Spawn far away so it's never seen in the playable scene
	const FVector SpawnLoc(1000000.f, 1000000.f, 1000000.f);
	const FRotator SpawnRot = FRotator::ZeroRotator;

	OverviewActor = World->SpawnActor<ASystemOverview>(ASystemOverview::StaticClass(), SpawnLoc, SpawnRot, Params);
	if (!OverviewActor)
	{
		UE_LOG(LogTemp, Error, TEXT("EnsureOverviewActor: Failed to spawn ASystemOverview"));
		return;
	}

	OverviewActor->SetActorHiddenInGame(true);
	OverviewActor->SetActorEnableCollision(false);

	UE_LOG(LogTemp, Log, TEXT("EnsureOverviewActor: Spawned %s in World=%s"),
		*GetNameSafe(OverviewActor), *GetNameSafe(World));
}

void USSWGameInstance::BuildAndCaptureSystemOverview(const TArray<FOverviewBody>& Bodies)
{
	if (!OverviewActor || !IsValid(OverviewActor))
	{
		UE_LOG(LogTemp, Warning, TEXT("BuildAndCaptureSystemOverview: OverviewActor invalid"));
		return;
	}

	if (!OverviewRT || !IsValid(OverviewRT))
	{
		UE_LOG(LogTemp, Warning, TEXT("BuildAndCaptureSystemOverview: OverviewRT invalid"));
		return;
	}

	OverviewActor->SetRenderTarget(OverviewRT);
	OverviewActor->BuildDiorama(Bodies);
	OverviewActor->CaptureOnce();
}

void USSWGameInstance::DestroySystemOverview()
{
	if (OverviewActor && IsValid(OverviewActor))
	{
		OverviewActor->Destroy();
	}
	OverviewActor = nullptr;

	// Usually keep the RT alive, since you said GI should own it.
	// If you want to fully clean up, uncomment:
	// OverviewRT = nullptr;
}

void USSWGameInstance::RebuildSystemOverview(const FStarSystem& StarMap)
{
	if (!OverviewActor)
	{
		return;
	}

	TArray<FOverviewBody> Bodies;
	Bodies.Reserve(1 + StarMap.Planet.Num() * 2); // rough reserve

	// Star (index 0)
	FOverviewBody Star;
	Star.Name = StarMap.Name;
	Star.ParentIndex = INDEX_NONE;
	Star.RadiusKm = StarMap.Radius;
	Star.OrbitKm = 0.f;
	Bodies.Add(Star);

	const int32 StarIndex = 0;

	// Planets
	for (const FPlanet& Planet : StarMap.Planet)
	{
		FOverviewBody PlanetBody;
		PlanetBody.Name = Planet.Name;
		PlanetBody.ParentIndex = StarIndex;
		PlanetBody.OrbitKm = Planet.Orbit;
		PlanetBody.RadiusKm = Planet.Radius;
		PlanetBody.OrbitAngleDeg = Planet.OrbitAngle;      // if you have it; otherwise random/cache
		PlanetBody.InclinationDeg = Planet.Inclination;    // if present
		const int32 ThisPlanetIndex = Bodies.Add(PlanetBody);

		// Moons (parent = this planet)
		for (const FMoon& Moon : Planet.Moon)
		{
			FOverviewBody MoonBody;
			MoonBody.Name = Moon.Name;
			MoonBody.ParentIndex = ThisPlanetIndex;
			MoonBody.OrbitKm = Moon.Orbit;
			MoonBody.RadiusKm = Moon.Radius;
			MoonBody.InclinationDeg = Moon.Inclination;
			MoonBody.OrbitAngleDeg = Moon.OrbitAngle;       // if you have it; otherwise random/cache
			Bodies.Add(MoonBody);
		}
	}

	OverviewActor->BuildDiorama(Bodies);
	OverviewActor->FrameDiorama();
	OverviewActor->CaptureOnce();
}

void USSWGameInstance::EnsureSystemOverview(
	UObject* Context,
	const FStarSystem& StarMap,
	int32 Resolution)
{
	if (!Context) return;

	UWorld* World = Context->GetWorld();
	if (!World) return;

	EnsureOverviewRT(Resolution);
	EnsureOverviewActor(World);

	if (!OverviewActor || !OverviewRT) return;

	OverviewActor->SetRenderTarget(OverviewRT);
	OverviewActor->ConfigureCaptureForUI();

	// Only rebuild if system changed
	if (LastOverviewSystemName != StarMap.Name)
	{
		LastOverviewSystemName = StarMap.Name;
		RebuildSystemOverview(StarMap);
	}
}

void USSWGameInstance::LoadCampaignUIBundle(const FString& CampaignFolder)
{
	ActiveCampaignUIBundle = FS_CampaignUIBundle{};
	ActiveCampaignUIBundle.CampaignFolder = CampaignFolder.TrimStartAndEnd();

	static const TCHAR* TopTexturePath =
		TEXT("/Game/UI/LoadDlg2.LoadDlg2");

	static const TCHAR* BottomTexturePath =
		TEXT("/Game/UI/LoadDlg1.LoadDlg1");

	ActiveCampaignUIBundle.LoadTop =
		LoadObject<UTexture2D>(nullptr, TopTexturePath);

	if (!ActiveCampaignUIBundle.LoadTop)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("[CampaignUI] Failed to load top texture: %s"),
			TopTexturePath);
	}

	ActiveCampaignUIBundle.LoadBottom =
		LoadObject<UTexture2D>(nullptr, BottomTexturePath);

	if (!ActiveCampaignUIBundle.LoadBottom)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("[CampaignUI] Failed to load bottom texture: %s"),
			BottomTexturePath);
	}

	const FString CompleteTexturePath = FString::Printf(
		TEXT("/Game/UI/Campaigns/%s/campaign-complete.campaign-complete"),
		*ActiveCampaignUIBundle.CampaignFolder);

	ActiveCampaignUIBundle.CampaignComplete =
		LoadObject<UTexture2D>(nullptr, *CompleteTexturePath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!ActiveCampaignUIBundle.CampaignComplete)
		ActiveCampaignUIBundle.CampaignComplete = ActiveCampaignUIBundle.LoadTop;

	UE_LOG(LogTemp, Log,
		TEXT("[CampaignUI] Bundle loaded for folder '%s'"),
		*ActiveCampaignUIBundle.CampaignFolder);
}

void USSWGameInstance::ClearCampaignUIBundle()
{
	ActiveCampaignUIBundle = FS_CampaignUIBundle{};

	UE_LOG(LogTemp, Log, TEXT("[CampaignUI] Bundle cleared"));
}
//void USSWGameInstance::SetTimeScale(double NewTimeScale)
//{
//	TimeScale = FMath::Clamp(NewTimeScale, 0.0, 1.0e7);
//	UE_LOG(LogTemp, Warning, TEXT("TimeScale set to %.2f"), TimeScale);
//}

/*void USSWGameInstance::StartUniverseClock()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		UE_LOG(LogTemp, Warning, TEXT("StartUniverseClock: World is null"));
		return;
	}

	if (TimeStepSeconds <= 0.0)
	{
		TimeStepSeconds = 1.0;
	}

	FTimerManager& TM = World->GetTimerManager();

	// Prevent duplicates
	if (TM.IsTimerActive(UniverseTimerHandle))
	{
		TM.ClearTimer(UniverseTimerHandle);
	}

	TM.SetTimer(
		UniverseTimerHandle,
		this,
		&USSWGameInstance::OnUniverseClockTick,
		(float)TimeStepSeconds,
		true
	);

	UE_LOG(LogTemp, Log, TEXT("Universe clock started: Active=%s Step=%.3f TimeScale=%.2f"),
		TM.IsTimerActive(UniverseTimerHandle) ? TEXT("TRUE") : TEXT("FALSE"),
		TimeStepSeconds,
		TimeScale);
}

void USSWGameInstance::StopUniverseClock()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(UniverseTimerHandle);
	}

	UE_LOG(LogTemp, Log, TEXT("Universe clock stopped"));
}

void USSWGameInstance::OnUniverseClockTick()
{
	// Advance universe time
	const double DeltaUniverse = TimeStepSeconds * TimeScale;
	const uint64 AddSeconds = (uint64)FMath::Max(1.0, FMath::RoundToDouble(DeltaUniverse));
	UniverseTimeSeconds += AddSeconds;

	// ---------------------------------------------
	// PUB-SUB BROADCASTS
	// ---------------------------------------------

	// 1) Per-second broadcast
	if (UniverseTimeSeconds != LastBroadcastSecond)
	{
		LastBroadcastSecond = UniverseTimeSeconds;
		OnUniverseSecond.Broadcast(UniverseTimeSeconds);
	}

	// 2) Per-minute broadcast (Intel refresh)
	const uint64 CurrentMinute = UniverseTimeSeconds / 60ULL;
	if (CurrentMinute != LastBroadcastMinute)
	{
		LastBroadcastMinute = CurrentMinute;
		OnUniverseMinute.Broadcast(UniverseTimeSeconds);
	}

	// 3) Campaign T+ broadcast (only if campaign active)
	if (CampaignSave)
	{
		const uint64 TPlus = CampaignSave->GetTPlusSeconds(UniverseTimeSeconds);
		if (TPlus != LastBroadcastTPlus)
		{
			LastBroadcastTPlus = TPlus;
			OnCampaignTPlusChanged.Broadcast(UniverseTimeSeconds, TPlus);
		}
	}*/

	// ---------------------------------------------
	// Autosave / playtime logic (unchanged)
	// ---------------------------------------------
	//PlayerPlaytimeSeconds += (int64)TimeStepSeconds;

	//if (bUniverseAutosaveRequested)
	//{
	//	SaveUniverse();
		//bUniverseAutosaveRequested = false;
	//}
//}

/*void USSWGameInstance::HandlePostLoadMap(UWorld* LoadedWorld)
{
	// Timers belong to the loaded UWorld, so restart the clock after travel
	StartUniverseClock();

	UE_LOG(LogTemp, Log, TEXT("HandlePostLoadMap: restarted universe clock for World=%s"),
		*GetNameSafe(LoadedWorld));
}*/

void USSWGameInstance::SetUniverseSaveContext(const FString& SlotName, int32 UserIndex, UUniverseSaveGame* LoadedSave)
{
	UniverseSaveSlotName = SlotName;
	UniverseSaveUserIndex = UserIndex;
	CachedUniverseSave = LoadedSave;

	UE_LOG(LogTemp, Log, TEXT("Universe save context set: Slot=%s UserIndex=%d SaveObj=%s"),
		*UniverseSaveSlotName, UniverseSaveUserIndex, *GetNameSafe(CachedUniverseSave.Get()));
}

bool USSWGameInstance::SaveUniverse()
{
	const UTimerSubsystem* Timer = UGameInstance::GetSubsystem<UTimerSubsystem>();

	// Guard: must have valid save context
	if (UniverseId.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("SaveUniverse: UniverseId is empty (notxloaded?)"));
		return false;
	}

	// Create a NEW object each time (no caching, no GC surprises)
	UUniverseSaveGame* SaveObj = Cast<UUniverseSaveGame>(
		UGameplayStatics::CreateSaveGameObject(UUniverseSaveGame::StaticClass())
	);
	if (!SaveObj)
	{
		UE_LOG(LogTemp, Error, TEXT("SaveUniverse: CreateSaveGameObject failed"));
		return false;
	}

	SaveObj->UniverseId = UniverseId;
	SaveObj->UniverseSeed = UniverseSeed;
	SaveObj->UniverseBaseUnixSeconds = Timer->UniverseBaseUnixSeconds;
	SaveObj->UniverseTimeSeconds = Timer->UniverseTimeSeconds;
    SaveObj->bTrackGmt = Timer->bTrackUniverseGmt;

	// Use slot saving first (simplest + safest)
	const FString Slot = GetUniverseSlotName();   // MUST return a valid slot
	constexpr int32 UserIndex = 0;

	const bool bOK = UGameplayStatics::SaveGameToSlot(SaveObj, Slot, UserIndex);
	if (!bOK)
		UE_LOG(LogTemp, Error, TEXT("SaveUniverse: could not write slot '%s'"), *Slot);

	return bOK;
}

void USSWGameInstance::RequestUniverseAutosave()
{
	bUniverseAutosaveRequested = true;
}


#include "Kismet/GameplayStatics.h"

namespace
{
bool WriteAllianceShipLocations(const FCampaignFleetState& Fleet, const FString& Slot)
{
    constexpr int32 AllianceFaction = 1;
    TArray<FGuid> HullIds;
    Fleet.Hulls.GetKeys(HullIds);
    HullIds.Sort([](const FGuid& A, const FGuid& B) { return A < B; });

    TArray<TSharedPtr<FJsonValue>> Ships;
    for (const FGuid& Id : HullIds)
    {
        const FCampaignFleetHull& Hull = Fleet.Hulls.FindChecked(Id);
        if (Hull.Faction != AllianceFaction || Hull.bStatic)
            continue;

        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("hullId"), Id.ToString(EGuidFormats::DigitsWithHyphens));
        Row->SetStringField(TEXT("name"), Hull.Name);
        Row->SetStringField(TEXT("design"), Hull.Design.ToString());
        Row->SetStringField(TEXT("assignment"), Hull.Assignment);
        Row->SetStringField(TEXT("currentOrder"), Hull.CurrentOrder);
        Row->SetStringField(TEXT("orderStatus"), Hull.OrderStatus);
        Row->SetStringField(TEXT("orderTarget"), Hull.OrderTarget);
        Row->SetStringField(TEXT("orderSector"), Hull.OrderSector);
        Row->SetStringField(TEXT("readiness"), FCampaignFleet::Status(Hull));
        Row->SetBoolField(TEXT("canMove"), FCampaignFleet::CanMove(Hull));
        Row->SetBoolField(TEXT("repairPriority"), Hull.bRepairPriority);
        Row->SetBoolField(TEXT("repairing"), Hull.bRepairing);
        Row->SetBoolField(TEXT("conditionKnown"), Hull.Condition.bHasCondition);
        if (Hull.Condition.bHasCondition)
            Row->SetNumberField(TEXT("hullCondition"), Hull.Condition.HullCondition);
        TArray<TSharedPtr<FJsonValue>> Systems;
        for (const FHangarSystemCondition& Condition : Hull.Condition.SystemConditions)
        {
            auto System = MakeShared<FJsonObject>();
            System->SetStringField(TEXT("name"), Condition.SystemName.ToString());
            System->SetNumberField(TEXT("index"), Condition.SystemIndex);
            System->SetNumberField(TEXT("availability"), Condition.Availability);
            System->SetNumberField(TEXT("status"), Condition.Status);
            Systems.Add(MakeShared<FJsonValueObject>(System));
        }
        Row->SetArrayField(TEXT("systems"), MoveTemp(Systems));
        TArray<TSharedPtr<FJsonValue>> RepairQueue;
        for (const int32 Index : Hull.Condition.RepairQueue)
            RepairQueue.Add(MakeShared<FJsonValueNumber>(Index));
        Row->SetArrayField(TEXT("repairQueue"), MoveTemp(RepairQueue));
        Row->SetStringField(TEXT("system"), Hull.System);
        Row->SetStringField(TEXT("sector"), Hull.Region);
        Row->SetBoolField(TEXT("destroyed"), Hull.bDestroyed);
        Row->SetBoolField(TEXT("transferred"), Hull.bTransferred);
        auto Position = MakeShared<FJsonObject>();
        Position->SetNumberField(TEXT("x"), Hull.Position.X);
        Position->SetNumberField(TEXT("y"), Hull.Position.Y);
        Position->SetNumberField(TEXT("z"), Hull.Position.Z);
        Row->SetObjectField(TEXT("position"), Position);
        Ships.Add(MakeShared<FJsonValueObject>(Row));
    }

    auto Document = MakeShared<FJsonObject>();
    Document->SetNumberField(TEXT("schemaVersion"), 1);
    Document->SetStringField(TEXT("generatedUtc"), FDateTime::UtcNow().ToIso8601());
    Document->SetStringField(TEXT("positionFrame"), TEXT("sector-local map coordinates"));
    Document->SetNumberField(TEXT("campaignId"), Fleet.CampaignId);
    Document->SetStringField(TEXT("fleetId"), Fleet.FleetId.ToString(EGuidFormats::DigitsWithHyphens));
    Document->SetArrayField(TEXT("ships"), MoveTemp(Ships));
    FString Json;
    if (!FJsonSerializer::Serialize(Document, TJsonWriterFactory<>::Create(&Json)))
        return false;

    IFileManager& Files = IFileManager::Get();
    const FString Directory = FPaths::ProjectSavedDir() / TEXT("FleetLocations");
    if (!Files.DirectoryExists(*Directory) && !Files.MakeDirectory(*Directory, true))
        return false;

    const FString Path = Directory / (FPaths::MakeValidFileName(Slot) + TEXT(".json"));
    const FString Temporary = Path + TEXT(".tmp");
    return FFileHelper::SaveStringToFile(Json, *Temporary, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
        && Files.Move(*Path, *Temporary, true);
}
}

bool USSWGameInstance::SaveCampaign()
{
	if (!CampaignSave)
	{
		UE_LOG(LogTemp, Warning, TEXT("SaveCampaign: No CampaignSave loaded"));
		return false;
	}

	if (CampaignSave->CampaignRowName.IsNone())
	{
		UE_LOG(LogTemp, Error, TEXT("SaveCampaign: CampaignRowName is None"));
		return false;
	}

    if(auto* Story=Campaign::GetCampaign();Story && Story->GetCampaignId()==CampaignSave->CampaignIndex)
    {
        if(auto* Simulation=Sim::GetSim();Simulation && Simulation->GetMission() && Story->OwnsMission(Simulation->GetMission()))FCampaignFleet::Capture(*Story,*Simulation);
        else FCampaignFleet::Prepare(*Story);
        CampaignSave->Fleet=Story->GetPersistentFleet();
        Story->RestorePersistentFleet(CampaignSave->Fleet);
    }
    if (const auto* Timer = GetSubsystem<UTimerSubsystem>())
        CampaignSave->AdvanceCampaignClock(Timer->GetUniverseTimeSeconds(), 0);

	const FString Slot =
		GetCampaignSaveSlot(CampaignSave->CampaignRowName);

	constexpr int32 UserIndex = 0;

	const bool bOK =
		UGameplayStatics::SaveGameToSlot(CampaignSave, Slot, UserIndex);
    if (bOK && CampaignSave->Fleet.bInitialized && !WriteAllianceShipLocations(CampaignSave->Fleet, Slot))
        UE_LOG(LogTemp, Error, TEXT("Could not write the Alliance ship location JSON for %s"), *Slot);

	UE_LOG(LogTemp, Warning,
		TEXT("SaveCampaign: slot=%s ok=%d row=%s"),
		*Slot,
		bOK ? 1 : 0,
		*CampaignSave->CampaignRowName.ToString());

	return bOK;
}

FString USSWGameInstance::GetCampaignSaveSlot(FName RowName) const
{
    const FString BaseSlot = UCampaignSave::MakeSlotNameFromRowName(RowName);
    if (const auto* Players = GetSubsystem<UStarshatterPlayerSubsystem>())
    {
        const FString PlayerSlot = Players->GetSlotName();
        if (PlayerSlot.StartsWith(TEXT("PlayerSave_")))
            return BaseSlot + TEXT("_") + PlayerSlot;
    }
    return BaseSlot;
}

UCampaignSave* USSWGameInstance::LoadOrCreateCampaignSave(int32 CampaignIndex, FName RowName, const FString& DisplayName)
{
	// Normalize
	CampaignIndex = FMath::Max(1, CampaignIndex);

	const FString CampaignFolder = FString::Printf(TEXT("%02d"), CampaignIndex);
	const FString Slot = GetCampaignSaveSlot(RowName);
	constexpr int32 UserIndex = 0;

	UTimerSubsystem* Timer = GetSubsystem<UTimerSubsystem>();

	// Try load
	if (USaveGame* Loaded = UGameplayStatics::LoadGameFromSlot(Slot, UserIndex))
	{
		if (UCampaignSave* LoadedSave = Cast<UCampaignSave>(Loaded))
		{
			UE_LOG(LogTemp, Warning, TEXT("Campaign load attempt: Index=%d Slot=%s"),
				CampaignIndex, *Slot);

			UE_LOG(LogTemp, Warning, TEXT("Campaign load result: %s"),
				Loaded ? TEXT("SUCCESS") : TEXT("FAIL"));

			// Repair identity fields (optional)
			if (LoadedSave->CampaignIndex != CampaignIndex)
				LoadedSave->CampaignIndex = CampaignIndex;

			if (LoadedSave->CampaignRowName.IsNone() && !RowName.IsNone())
				LoadedSave->CampaignRowName = RowName;

			if (LoadedSave->CampaignDisplayName.IsEmpty() && !DisplayName.IsEmpty())
				LoadedSave->CampaignDisplayName = DisplayName;

			CampaignSave = LoadedSave;
            if(auto* Story=Campaign::GetCampaign();Story && Story->GetCampaignId()==CampaignIndex)Story->BindFleetSaveSlot(Slot);
            CampaignSave->RestoreProgress(Campaign::GetCampaign());

			// Load campaign UI bundle for this campaign
			LoadCampaignUIBundle(CampaignFolder);

			if (Timer)
			{
				// One-time repair for older saves that never stored the anchor
				if (!CampaignSave->bInitialized || CampaignSave->CampaignStartUniverseSeconds == 0)
				{
					const uint64 Now = Timer->GetUniverseTimeSeconds();
					CampaignSave->InitializeCampaignClock(Now);

					UGameplayStatics::SaveGameToSlot(CampaignSave, Slot, UserIndex);
				}

				CampaignSave = LoadedSave;
				UE_LOG(LogTemp, Warning,
					TEXT("Loaded campaign from slot=%s  ObjName=%s  Row=%s  Index=%d  Start=%llu  Init=%d"),
					*Slot,
					*GetNameSafe(LoadedSave),
					*LoadedSave->CampaignRowName.ToString(),
					LoadedSave->CampaignIndex,
					(unsigned long long)LoadedSave->CampaignStartUniverseSeconds,
					LoadedSave->bInitialized ? 1 : 0);

				Timer->SetCampaignSave(LoadedSave);
			}

			return CampaignSave;
		}
	}

	// Create new
	UCampaignSave* NewSave = Cast<UCampaignSave>(
		UGameplayStatics::CreateSaveGameObject(UCampaignSave::StaticClass())
	);
	if (!NewSave)
	{
		UE_LOG(LogTemp, Error, TEXT("LoadOrCreateCampaignSave: Failed to create SaveGame object"));
		return nullptr;
	}

	NewSave->CampaignIndex = CampaignIndex;
	NewSave->CampaignRowName = RowName;
	NewSave->CampaignDisplayName = DisplayName;

	// Anchor campaign clock to current universe time
	const uint64 NowUniverse = Timer ? Timer->GetUniverseTimeSeconds() : 0ULL;
	NewSave->InitializeCampaignClock(NowUniverse);

	// Persist
	if (!UGameplayStatics::SaveGameToSlot(NewSave, Slot, UserIndex))
	{
		UE_LOG(LogTemp, Error, TEXT("LoadOrCreateCampaignSave: SaveGameToSlot failed for %s"), *Slot);
	}

	// Assign + inject
	CampaignSave = NewSave;
    if(auto* Story=Campaign::GetCampaign();Story && Story->GetCampaignId()==CampaignIndex)Story->BindFleetSaveSlot(Slot,true);

	// Load campaign UI bundle for this campaign
	LoadCampaignUIBundle(CampaignFolder);

	if (Timer)
	{
		Timer->SetCampaignSave(CampaignSave);
	}

	return CampaignSave;
}

UCampaignSave* USSWGameInstance::CreateNewCampaignSave(int32 CampaignIndex, FName RowName, const FString& DisplayName)
{
	// Normalize
	CampaignIndex = FMath::Max(1, CampaignIndex);

	if (RowName.IsNone())
	{
		UE_LOG(LogTemp, Error, TEXT("CreateNewCampaignSave: RowName is None"));
		return nullptr;
	}

	const FString Slot = GetCampaignSaveSlot(RowName);
	constexpr int32 UserIndex = 0;

	UTimerSubsystem* Timer = GetSubsystem<UTimerSubsystem>();

	// Create new save object
	UCampaignSave* NewSave = Cast<UCampaignSave>(
		UGameplayStatics::CreateSaveGameObject(UCampaignSave::StaticClass())
	);

	if (!NewSave)
	{
		UE_LOG(LogTemp, Error, TEXT("CreateNewCampaignSave: Failed to create SaveGame object"));
		return nullptr;
	}

	// Identity
	NewSave->CampaignIndex = CampaignIndex;
	NewSave->CampaignRowName = RowName;
	NewSave->CampaignDisplayName = DisplayName;

	// Reset campaign timeline by anchoring to current universe time
	const uint64 NowUniverse = Timer ? Timer->GetUniverseTimeSeconds() : 0ULL;
	NewSave->InitializeCampaignClock(NowUniverse);

	// Persist (overwrites existing slot for this campaign row)
	const bool bOK = UGameplayStatics::SaveGameToSlot(NewSave, Slot, UserIndex);

	UE_LOG(LogTemp, Warning,
		TEXT("CreateNewCampaignSave: slot=%s ok=%d row=%s index=%d start=%llu"),
		*Slot,
		bOK ? 1 : 0,
		*RowName.ToString(),
		CampaignIndex,
		(unsigned long long)NewSave->CampaignStartUniverseSeconds);

	// Assign + inject into timer subsystem so UI starts at T+ 00:00:00
	CampaignSave = NewSave;

	if (Timer)
	{
		Timer->SetCampaignSave(NewSave);
	}

	return NewSave;
}

UCampaignSave* USSWGameInstance::LoadOrCreateSelectedCampaignSave()
{
    if(SelectedCampaignIndex<=0 || SelectedCampaignRowName.IsNone())return nullptr;
	return LoadOrCreateCampaignSave(SelectedCampaignIndex, SelectedCampaignRowName, SelectedCampaignDisplayName);
}

void USSWGameInstance::EnsureCampaignSaveLoaded()
{
	// If already loaded, nothing to do
	if (CampaignSave)
		return;

    if(PlayerInfo.Campaign<=0){ClearCampaignAssignment();return;}
	int32 UiIndex = PlayerInfo.Campaign-1;
	if (UiIndex < 0)
	{
		UiIndex = 0;
		PlayerInfo.Campaign = 0;
	}

	SelectedCampaignRowName = NAME_None;
	SelectedCampaignDisplayName = TEXT("");

	if (CampaignDataTable)
	{
		TArray<FName> RowNames = CampaignDataTable->GetRowNames();

		struct FTempCampaignRef
		{
			int32 Index0 = 0;
			FName RowName = NAME_None;
			FString Name;
			bool bAvailable = false;
		};

		TArray<FTempCampaignRef> Sorted;
		Sorted.Reserve(RowNames.Num());

		for (const FName& RN : RowNames)
		{
			const FS_Campaign* Row = CampaignDataTable->FindRow<FS_Campaign>(RN, TEXT("EnsureCampaignSaveLoaded"));
			if (!Row) continue;

			FTempCampaignRef Ref;
			Ref.Index0 = Row->Index;
			Ref.RowName = RN;
			Ref.Name = Row->Name;
			Ref.bAvailable = Row->bAvailable;
			Sorted.Add(Ref);
		}

		Sorted.Sort([](const FTempCampaignRef& A, const FTempCampaignRef& B)
			{
				return A.Index0 < B.Index0;
			});

		UiIndex = FMath::Clamp(UiIndex, 0, Sorted.Num() - 1);

		if (Sorted.IsValidIndex(UiIndex))
		{
			SelectedCampaignRowName = Sorted[UiIndex].RowName;
			SelectedCampaignDisplayName = Sorted[UiIndex].Name;
			SelectedCampaignIndex = Sorted[UiIndex].Index0 + 1;
		}
	}
	else
	{
		if (CampaignData.Num() > 0)
		{
			UiIndex = FMath::Clamp(UiIndex, 0, CampaignData.Num() - 1);
			SelectedCampaignDisplayName = CampaignData[UiIndex].Name;
			SelectedCampaignIndex = UiIndex + 1;
		}
	}

	if (SelectedCampaignIndex < 1)
	{
		//ShowCampaignScreen();
		return;
	}

	// ---- Load/Create the campaign save ----
	LoadOrCreateSelectedCampaignSave();

	// If load failed, do notxproceed to Operations (avoid crash)
	if (!CampaignSave)
	{
		UE_LOG(LogTemp, Error, TEXT("EnsureCampaignSaveLoaded: Failed to load/create CampaignSave"));
		//ShowCampaignScreen();
		return;
	}

	// ---------------------------------------------------------
	// NEW: Inject the loaded campaign save into the TimerSubsystem
	// ---------------------------------------------------------
	if (UTimerSubsystem* Timer = GetSubsystem<UTimerSubsystem>())
	{
		Timer->SetCampaignSave(CampaignSave);
	}
}

AMusicController* USSWGameInstance::GetMusicController()
{
	if (MusicController && IsValid(MusicController))
	{
		return MusicController;
	}

	// Try to find an existing one in the world
	if (UWorld* World = GetWorld())
	{
		if (TActorIterator<AMusicController> It(World); It)
		{
			MusicController = *It;
			return MusicController;
		}
	}

	// Optional: spawn if you have a class to spawn
	// If you dont have one, leave it null and just guard calls.
	return nullptr;
}

FString USSWGameInstance::GetCampaignTPlusString() const
{
	const UTimerSubsystem* Timer = UGameInstance::GetSubsystem<UTimerSubsystem>();
	if (CampaignSave)
	{
		// Uses CampaignSave anchor + UniverseTimeSeconds
		return CampaignSave->GetTPlusDisplay(Timer->UniverseTimeSeconds);
	}

	// notxloaded yet
	return TEXT("T+ --/--:--:--");
}

FString USSWGameInstance::GetCampaignAndUniverseTimeLine() const
{
	const UTimerSubsystem* Timer = GetSubsystem<UTimerSubsystem>();

	const FString UniverseStr = Timer
		? Timer->GetUniverseDateTimeString()
		: TEXT("--");

	const FString TPlusStr = GetCampaignTPlusString(); // your existing method, still fine

	return FString::Printf(
		TEXT("UNIVERSE: %s   |   T+ %s"),
		*UniverseStr,
		*TPlusStr
	);
}

void USSWGameInstance::HandleUniverseMinuteAutosave(uint64 UniverseSecondsNow)
{
	if (IsTrainingTestSession())
		return;

	SaveUniverse();
	if (CampaignSave)
		SaveCampaign();
}

FString USSWGameInstance::GetUniverseSlotName() const
{
    return UniverseSaveSlotName.IsEmpty() ? TEXT("Universe_Main") : UniverseSaveSlotName;
}

void USSWGameInstance::LoadOrCreateUniverse(bool bNewPilot)
{
	constexpr int32 UserIndex = 0;
    const auto* Players = GetSubsystem<UStarshatterPlayerSubsystem>();
    const FString PilotSlot = Players ? TEXT("Universe_") + Players->GetSlotName() : FString();
    const FString Slot = !PilotSlot.IsEmpty() &&
        (bNewPilot || UGameplayStatics::DoesSaveGameExist(PilotSlot, UserIndex))
        ? PilotSlot : TEXT("Universe_Main");

	UUniverseSaveGame* LoadedSave = nullptr;

	if (UGameplayStatics::DoesSaveGameExist(Slot, UserIndex))
	{
		if (USaveGame* Raw = UGameplayStatics::LoadGameFromSlot(Slot, UserIndex))
		{
			LoadedSave = Cast<UUniverseSaveGame>(Raw);
		}
	}

	CachedUniverseSave = LoadedSave;

	if (!CachedUniverseSave)
	{
		CachedUniverseSave = Cast<UUniverseSaveGame>(
			UGameplayStatics::CreateSaveGameObject(UUniverseSaveGame::StaticClass())
		);

		if (!CachedUniverseSave)
		{
			UE_LOG(LogTemp, Error, TEXT("LoadOrCreateUniverse: Failed to create UUniverseSaveGame"));
			return;
		}

		CachedUniverseSave->UniverseId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
		CachedUniverseSave->UniverseSeed = FPlatformTime::Cycles64();

		const FDateTime BaseDate(2228, 1, 1);
		CachedUniverseSave->UniverseBaseUnixSeconds = BaseDate.ToUnixTimestamp();
        CachedUniverseSave->bTrackGmt = bNewPilot;
        CachedUniverseSave->UniverseTimeSeconds = bNewPilot
            ? UTimerSubsystem::GetGmtUniverseSeconds(BaseDate.ToUnixTimestamp()) : 0;

		UGameplayStatics::SaveGameToSlot(CachedUniverseSave, Slot, UserIndex);
	}
	else if (CachedUniverseSave->UniverseBaseUnixSeconds <= 0)
	{
		const FDateTime BaseDate(2228, 1, 1);
		CachedUniverseSave->UniverseBaseUnixSeconds = BaseDate.ToUnixTimestamp();
		UGameplayStatics::SaveGameToSlot(CachedUniverseSave, Slot, UserIndex);
	}

	UE_LOG(LogTemp, Log, TEXT("Universe loaded: Id=%s Seed=%llu Base=%lld Time=%llu"),
		*CachedUniverseSave->UniverseId,
		(unsigned long long)CachedUniverseSave->UniverseSeed,
		(long long)CachedUniverseSave->UniverseBaseUnixSeconds,
		(unsigned long long)CachedUniverseSave->UniverseTimeSeconds);

	UTimerSubsystem* Timer = GetSubsystem<UTimerSubsystem>();
	if (!Timer)
	{
		UE_LOG(LogTemp, Error, TEXT("LoadOrCreateUniverse: TimerSubsystem is NULL"));
		return;
	}

	UniverseId = CachedUniverseSave->UniverseId;
	UniverseSeed = CachedUniverseSave->UniverseSeed;

	Timer->UniverseBaseUnixSeconds = CachedUniverseSave->UniverseBaseUnixSeconds;
    Timer->bTrackUniverseGmt = CachedUniverseSave->bTrackGmt;
    Timer->UniverseTimeSeconds = static_cast<uint64>(CachedUniverseSave->UniverseTimeSeconds);
    if (Timer->bTrackUniverseGmt)
        Timer->UniverseTimeSeconds = FMath::Max(Timer->UniverseTimeSeconds,
            UTimerSubsystem::GetGmtUniverseSeconds(Timer->UniverseBaseUnixSeconds));

	SetUniverseSaveContext(Slot, UserIndex, CachedUniverseSave);
    if (auto* Environment = GetSubsystem<UStarshatterEnvironmentSubsystem>())
        Environment->SetSimulationClockMs(static_cast<int64>(Timer->GetUniverseTimeSeconds()) * 1000LL);
}



