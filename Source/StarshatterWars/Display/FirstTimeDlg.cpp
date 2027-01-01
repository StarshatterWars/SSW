/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (c) 2025Ã¯Â¿Â½2026.

    DIALOG:      FirstTimeDlg
    FILE:        FirstTimeDlg.cpp
    AUTHOR:      Carlos Bott

    OVERVIEW
    ========
    First-time player setup dialog.

    Authoritative-only implementation:
      - Reads/writes FS_PlayerGameInfo via UStarshatterPlayerSubsystem
      - Saves via UStarshatterPlayerSubsystem::SavePlayer(true)
      - Initializes the runtime pilot after the first successful save
*/

#include "FirstTimeDlg.h"
#include "OpeningCareerTransit.h"
#include "PilotAppearanceDlg.h"
#include "StarshatterAssetRegistrySubsystem.h"
#include "OrionPilotAppearance.h"
#include "Components/Slider.h"
#include "Components/Viewport.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Widgets/SNullWidget.h"
#include "FactionInsignia.h"
#include "PlayerCharacter.h"
#include "Campaign.h"
#include "SSWGameInstance.h"
#include "StarshatterGameDataSubsystem.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "StarSystem.h"

// UMG:
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/NativeWidgetHost.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "TimerSubsystem.h"
#include "Components/EditableTextBox.h"
#include "Components/ComboBoxString.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Border.h"
#include "Components/SizeBox.h"
#include "Components/ScrollBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/Image.h"
#include "Components/ButtonSlot.h"
#include "MissionUIStyle.h"
#include "Engine/Texture2D.h"
#include "Kismet/KismetSystemLibrary.h"

// UE:
#include "Engine/GameInstance.h"
#include "Engine/World.h"

// Subsystem:
#include "StarshatterPlayerSubsystem.h"

// Router:
#include "MenuScreen.h"
#include "MenuDlg.h"
// #include "PlayerDlg.h" // only if you want to directly refresh PlayerDlg here

DEFINE_LOG_CATEGORY_STATIC(LogFirstTimeDlg, Log, All);

UFirstTimeDlg::UFirstTimeDlg(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    SetIsFocusable(true);
}

void UFirstTimeDlg::NativeConstruct()
{
    Super::NativeConstruct();

    PopulateDefaultsIfNeeded();
    RefreshPilotPreview();

    if (AcceptBtn)
    {
        AcceptBtn->OnClicked.RemoveAll(this);
        AcceptBtn->OnClicked.AddDynamic(this, &UFirstTimeDlg::OnAcceptClicked);
    }
    else
    {
        UE_LOG(LogFirstTimeDlg, Error, TEXT("AcceptBtn is NULL (BindWidget name mismatch / IsVariable off)."));
    }

    if (CancelBtn)
    {
        CancelBtn->OnClicked.RemoveAll(this);
        CancelBtn->OnClicked.AddDynamic(this, &UFirstTimeDlg::OnCancelClicked);
    }
}

UStarshatterPlayerSubsystem* UFirstTimeDlg::GetPlayerSubsystem() const
{
    UWorld* World = GetWorld();
    if (!World)
        return nullptr;

    UGameInstance* GI = World->GetGameInstance();
    if (!GI)
        return nullptr;

    return GI->GetSubsystem<UStarshatterPlayerSubsystem>();
}

void UFirstTimeDlg::PopulateDefaultsIfNeeded()
{
    if (CallsignEdit)
    {
        const auto* Game = Cast<USSWGameInstance>(GetGameInstance());
        const FString PlatformName = Game ? Game->GetPlatformPilotName().TrimStartAndEnd() : FString();
        CallsignEdit->SetIsReadOnly(!PlatformName.IsEmpty());
        if (!PlatformName.IsEmpty())
            CallsignEdit->SetText(FText::FromString(PlatformName));
        else
            CallsignEdit->SetHintText(INVTEXT("Player callsign"));
    }

    PopulateEmpireOptionsIfNeeded();
}

void UFirstTimeDlg::PopulateEmpireOptionsIfNeeded()
{
    if (!EmpireCombo)
    {
        UE_LOG(LogFirstTimeDlg, Warning, TEXT("EmpireCombo is NULL (BindWidget mismatch)."));
        return;
    }

    if (EmpireCombo->GetOptionCount() == 0)
    {
        EmpireCombo->ClearOptions();
        EmpireCombo->AddOption(TEXT("Terellian Alliance"));
        EmpireCombo->AddOption(TEXT("Marakan Hegemony"));
        EmpireCombo->AddOption(TEXT("Dantari Separatists"));

    }

    if (EmpireCombo->GetSelectedIndex() < 0)
        EmpireCombo->SetSelectedIndex(0);
}

EEMPIRE_NAME UFirstTimeDlg::EmpireFromComboIndex(int32 Index) const
{
    switch (Index)
    {
    default:
    case 0: return EEMPIRE_NAME::Terellian;
    case 1: return EEMPIRE_NAME::Marakan;
    case 2: return EEMPIRE_NAME::Dantari;

    }
}

void UFirstTimeDlg::EnsureMinimalFirstRunDefaults(FS_PlayerGameInfo& Info) const
{
    // If you want: guarantee non-empty identity fields on first save.
    // Keep it conservative; your save system can handle empty strings if you prefer.
    if (Info.Name.TrimStartAndEnd().IsEmpty())
        Info.Name = TEXT("NEW PILOT");

    if (Info.Callsign.TrimStartAndEnd().IsEmpty())
        Info.Callsign = TEXT("ROOKIE");
}

void UFirstTimeDlg::ApplyUiToPlayerInfo(FS_PlayerGameInfo& Info) const
{
    // -----------------------------
    // Identity
    // -----------------------------
    if (NameEdit && LastNameEdit)
    {
        Info.PilotFirstName = NameEdit->GetText().ToString().TrimStartAndEnd();
        Info.PilotLastName = LastNameEdit->GetText().ToString().TrimStartAndEnd();
        Info.Name = (Info.PilotFirstName + TEXT(" ") + Info.PilotLastName).TrimStartAndEnd();
    }
    Info.PilotSex = FemaleChoice && FemaleChoice->IsChecked() ? FName(TEXT("F")) : FName(TEXT("M"));
    Info.PilotBodyPreset = PilotPreset;
    Info.PilotFaceHair = FaceHair;
    Info.PilotBodyHeight = PilotHeightSlider ? PilotHeightSlider->GetValue() : 1.f;
    Info.PilotBodyBuild = PilotBuildSlider ? PilotBuildSlider->GetValue() : 1.f;
    Info.PilotDateOfBirth = SelectedBirthDate;
    if (GraduatingInstitutionCombo)
        Info.PilotGraduatingInstitution = GraduatingInstitutionCombo->GetSelectedIndex() > 0
            ? GraduatingInstitutionCombo->GetSelectedOption() : FString();
    if (NextOfKinEdit)
        Info.PilotNextOfKin = NextOfKinEdit->GetText().ToString().TrimStartAndEnd();

    const auto* Game = Cast<USSWGameInstance>(GetGameInstance());
    const FString PlatformName = Game ? Game->GetPlatformPilotName().TrimStartAndEnd() : FString();
    Info.bCallsignFromPlatform = !PlatformName.IsEmpty();
    if (Info.bCallsignFromPlatform)
        Info.Callsign = PlatformName;
    else if (CallsignEdit)
        Info.Callsign = CallsignEdit->GetText().ToString().TrimStartAndEnd();

    if (HomeSystemCombo && !HomeSystemCombo->GetSelectedOption().IsEmpty())
    {
        Info.HomeSystem = FName(*HomeSystemCombo->GetSelectedOption());
        Info.HomeRegion = Info.HomeSystem == TEXT("Janus") ? FName(TEXT("Janek"))
            : Info.HomeSystem == TEXT("Isham") ? FName(TEXT("Garden")) : NAME_None;
    }

    // -----------------------------
    // Empire (authoritative int32)
    // -----------------------------
    if (EmpireCombo)
    {
        int32 Sel = EmpireCombo->GetSelectedIndex();
        if (Sel < 0) Sel = 0;

        const EEMPIRE_NAME EmpireEnum = EmpireFromComboIndex(Sel);
        Info.Empire = static_cast<int32>(EmpireEnum);
    }

    // First-run default; all flight settings remain changeable in Options.
    Info.FlightModel = 2;
    Info.LandingMode = 1;
    Info.HudMode = 0;
    Info.GunSightMode = true;

    Info.Campaign=0;Info.CampaignRowName=NAME_None;
    Info.Rank = 0;
    Info.bStartedAsEnsign = false;
}

// Keep keyboard activation separate from BaseScreen's legacy Apply/Cancel styling.
void UFirstTimeDlg::HandleAccept()
{
    if (AppearanceEditor)
        return;
    if (AcceptBtn && AcceptBtn->GetIsEnabled())
        AcceptBtn->OnClicked.Broadcast();
}

void UFirstTimeDlg::HandleCancel()
{
    if (AppearanceEditor)
        CloseAppearanceEditor();
    else if (bShowingWelcomeLetter)
        ContinueFromWelcomeLetter();
    else if (CancelBtn && CancelBtn->GetIsEnabled())
        CancelBtn->OnClicked.Broadcast();
}

void UFirstTimeDlg::OnCancelClicked()
{
    UE_LOG(LogFirstTimeDlg, Log, TEXT("First-run setup canceled. Exiting to Windows."));
    UKismetSystemLibrary::QuitGame(this, GetOwningPlayer(), EQuitPreference::Quit, true);
}

void UFirstTimeDlg::OnAcceptClicked()
{
    UE_LOG(LogFirstTimeDlg, Warning, TEXT("UFirstTimeDlg::OnAcceptClicked()"));

    UStarshatterPlayerSubsystem* PlayerSS = GetPlayerSubsystem();
    if (!PlayerSS)
    {
        UE_LOG(LogFirstTimeDlg, Error, TEXT("Player subsystem missing"));
        return;
    }

    const bool bHasName = NameEdit && LastNameEdit &&
        !NameEdit->GetText().ToString().TrimStartAndEnd().IsEmpty() &&
        !LastNameEdit->GetText().ToString().TrimStartAndEnd().IsEmpty();
    const bool bEligibleAge = SelectedBirthDate >= FDateTime(2200, 1, 1) && SelectedBirthDate <= LatestBirthDate;
    if (!bHasName || !bEligibleAge)
    {
        if (NameError)
        {
            NameError->SetText(bHasName ? INVTEXT("Select a date of birth. Applicants must be at least 18.")
                                        : INVTEXT("Enter your given name and surname."));
            NameError->SetVisibility(ESlateVisibility::Visible);
        }
        return;
    }
    if (NameError)
        NameError->SetVisibility(ESlateVisibility::Collapsed);

    const EEMPIRE_NAME RequestedEmpire = EmpireFromComboIndex(EmpireCombo ? EmpireCombo->GetSelectedIndex() : 0);
    if (RequestedEmpire != EEMPIRE_NAME::Terellian)
    {
        FS_PlayerGameInfo Application;
        ApplyUiToPlayerInfo(Application);
        ShowWelcomeLetter(Application);
        return;
    }

    // Make sure subsystem has loaded its authoritative info
    PlayerSS->LoadFromBoot();

    FS_PlayerGameInfo& Info = PlayerSS->GetMutablePlayerInfo();

    ApplyUiToPlayerInfo(Info);
    EnsureMinimalFirstRunDefaults(Info);
    if (!PlayerSS->HadExistingSaveOnLoad())
        OpeningCareerTransit::Begin(Info);

    Info.Campaign = 0;
    Info.CampaignRowName = NAME_None;
    auto* GI = Cast<USSWGameInstance>(GetGameInstance());
    if(GI)GI->ClearCampaignAssignment();

    const bool bOk = PlayerSS->SavePlayer(true);
    PlayerSS->DebugDump(TEXT(" AFTER SavePlayer(true)"));
    if (!bOk)
    {
        UE_LOG(LogFirstTimeDlg, Error, TEXT("SavePlayer(true) failed"));
        return;
    }

    // Bind the new save to the live pilot before campaign prep or simulation.
    PlayerCharacter::Initialize();
    PlayerCharacter::SetWorldContext(GetGameInstance());
    PlayerCharacter::GetCurrentPlayer()->FromPlayerInfo(Info);
    if (GI)
        GI->LoadOrCreateUniverse(true);
    if (GI && GI->RestoreSavedActiveCampaign())
        GI->LoadOrCreateSelectedCampaignSave();

    ShowWelcomeLetter(Info);
}

void UFirstTimeDlg::ShowWelcomeLetter(const FS_PlayerGameInfo& Info)
{
    auto* Frame = WidgetTree ? Cast<USizeBox>(WidgetTree->FindWidget(TEXT("FirstRunFrame"))) : nullptr;
    if (!Frame)
    {
        ContinueFromWelcomeLetter();
        return;
    }

    bShowingWelcomeLetter = true;
    auto* Card = WidgetTree->ConstructWidget<UBorder>();
    Card->SetBrushColor(MissionUIStyle::PanelBG);
    Card->SetPadding(FMargin(32.f));
    auto* Letter = WidgetTree->ConstructWidget<UVerticalBox>();
    Card->SetContent(Letter);

    const bool bMarakan = Info.Empire == static_cast<int32>(EEMPIRE_NAME::Marakan);
    const bool bDantari = Info.Empire == static_cast<int32>(EEMPIRE_NAME::Dantari);
    const bool bDenied = bMarakan || bDantari;
    if (bDenied)
        DeniedApplicationForm = Frame->GetContent();

    const FText School = bMarakan ? INVTEXT("Marakan Flight School")
        : bDantari ? INVTEXT("Dantari Separatists") : INVTEXT("Terellian Alliance Flight School");
    auto* Heading = WidgetTree->ConstructWidget<UTextBlock>();
    Heading->SetText(School);
    Heading->SetFont(MissionUIStyle::GetHeaderFont(24));
    auto* LetterHeader = WidgetTree->ConstructWidget<UHorizontalBox>();
    auto* Emblem = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("FlightSchoolWelcomeEmblem"));
    FactionInsignia::Set(Emblem, bMarakan ? TEXT("Marakan") : bDantari ? TEXT("Dantari") : TEXT("Terellian"), 56.f);
    LetterHeader->AddChildToHorizontalBox(Emblem)->SetPadding(FMargin(0, 0, 14, 0));
    LetterHeader->AddChildToHorizontalBox(Heading)->SetVerticalAlignment(VAlign_Center);
    Letter->AddChildToVerticalBox(LetterHeader)->SetPadding(FMargin(0, 0, 0, 16));

    auto* Text = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("FlightSchoolWelcomeText"));
    const FText Surname = FText::FromString(Info.PilotLastName.IsEmpty() ? Info.Name : Info.PilotLastName);
    if (bDenied)
    {
        const FText Reason = bMarakan
            ? INVTEXT("Marakan flight training is currently closed to new applicants.")
            : INVTEXT("The Separatists recruit from Terellian pilots who have completed all five flight training missions.");
        Text->SetText(FText::Format(INVTEXT("{0},\n\nYour application has been declined. {1}\n\nAdmissions Office"),
            Surname, Reason));
    }
    else
    {
        Text->SetText(FText::Format(INVTEXT("Cadet {0},\n\nYour application to {1} has been accepted. You are registered under the callsign {2}.\n\nYour training begins in the Janus system. Board the shuttle Proteus in Janek orbit for transfer to the training carrier CVL-9 Mentor.\n\nAfter T3, report to Janek Station for T4 and T5. Pass all five basic lessons to qualify for promotion to Ensign.\n\nSelect Report to Archon in Agents to board the Starlifters courier for your first fleet posting aboard CV-2 Archon.\n\nWelcome to flight school.\n\nAdmissions Office"),
            Surname, School, FText::FromString(Info.Callsign)));
    }
    Text->SetFont(MissionUIStyle::GetRowFont(17));
    Text->SetAutoWrapText(true);
    Letter->AddChildToVerticalBox(Text)->SetPadding(FMargin(0, 0, 0, 20));

    auto* ContinueButton = WidgetTree->ConstructWidget<UButton>();
    MissionUIStyle::ApplyActionButtonStyle(ContinueButton, TEXT("Green"));
    auto* ContinueLabel = WidgetTree->ConstructWidget<UTextBlock>();
    ContinueLabel->SetText(bDenied ? INVTEXT("Back to Application") : INVTEXT("Continue"));
    ContinueLabel->SetFont(MissionUIStyle::GetRowFont(16));
    ContinueButton->SetContent(ContinueLabel);
    ContinueButton->OnClicked.AddUniqueDynamic(this, &UFirstTimeDlg::ContinueFromWelcomeLetter);
    Letter->AddChildToVerticalBox(ContinueButton)->SetHorizontalAlignment(HAlign_Right);

    auto* Host = WidgetTree->ConstructWidget<UBorder>();
    Host->SetHorizontalAlignment(HAlign_Center);
    Host->SetVerticalAlignment(VAlign_Center);
    Host->SetBrushColor(FLinearColor(.008f, .014f, .023f));
    auto* CardWidth = WidgetTree->ConstructWidget<USizeBox>();
    CardWidth->SetWidthOverride(660.f);
    CardWidth->SetContent(Card);
    Host->SetContent(CardWidth);
    Frame->SetContent(Host);
    ContinueButton->SetKeyboardFocus();
}

void UFirstTimeDlg::ContinueFromWelcomeLetter()
{
    bShowingWelcomeLetter = false;
    if (DeniedApplicationForm)
    {
        if (auto* Frame = Cast<USizeBox>(WidgetTree->FindWidget(TEXT("FirstRunFrame"))))
            Frame->SetContent(DeniedApplicationForm);
        DeniedApplicationForm = nullptr;
        if (AcceptBtn)
            AcceptBtn->SetKeyboardFocus();
        return;
    }

    if (MenuManager)
    {
        MenuManager->ShowMenuDlg();

        // IMPORTANT: anything that displays player data should refresh FROM SUBSYSTEM/PlayerInfo now.
        if (UMenuDlg* MenuDlg = MenuManager->GetMenuDlg())
        {
            MenuDlg->RefreshFromPlayerState();
            MenuDlg->ApplyMenuGating();
            MenuDlg->SetDialogInputEnabled(true);
        }

        // Apply this EXACT pattern anywhere you show player identity (PlayerDlg, HUD, etc.)
        // if (UPlayerDlg* PlayerDlg = MenuManager->GetPlayerDlg())
        // {
        //     PlayerDlg->RefreshFromPlayerInfo();
        // }
    }
}

TSharedRef<SWidget> UFirstTimeDlg::RebuildWidget()
{
    if (!WidgetTree) WidgetTree=NewObject<UWidgetTree>(this,NAME_None,RF_Transient);
    BuildModernDialog();
    return Super::RebuildWidget();
}

void UFirstTimeDlg::BuildModernDialog()
{
    if (bModernDialogBuilt || !WidgetTree) return;
    auto* Root=WidgetTree->ConstructWidget<UCanvasPanel>();WidgetTree->RootWidget=Root;
    auto* Dim=WidgetTree->ConstructWidget<UBorder>();Dim->SetBrushColor(FLinearColor(0,0,0,0.7f));
    auto* DimSlot=Root->AddChildToCanvas(Dim);DimSlot->SetAnchors(FAnchors(0,0,1,1));DimSlot->SetOffsets(FMargin(0));
    auto* Frame=WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),TEXT("FirstRunFrame"));
    auto* Modal = Root->AddChildToCanvas(Frame);
    Modal->SetAnchors(FAnchors(0.f, 0.f, 1.f, 1.f));
    Modal->SetOffsets(FMargin(0));
    Modal->SetZOrder(1);
    auto* Page = WidgetTree->ConstructWidget<UVerticalBox>();
    Frame->SetContent(Page);
    auto* Split = WidgetTree->ConstructWidget<UHorizontalBox>();
    ApplicationLayout = Split;
    auto* FormWidth = WidgetTree->ConstructWidget<USizeBox>();
    FormWidth->SetWidthOverride(448.f);
    Split->AddChildToHorizontalBox(FormWidth);
    auto* Panel=WidgetTree->ConstructWidget<UBorder>();Panel->SetBrushColor(MissionUIStyle::PanelBG);Panel->SetPadding(FMargin(20));FormWidth->SetContent(Panel);
    auto* Form = WidgetTree->ConstructWidget<UVerticalBox>();
    Panel->SetContent(Form);
    auto* Scroll = WidgetTree->ConstructWidget<UScrollBox>();
    Form->AddChildToVerticalBox(Scroll)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    auto* Column = WidgetTree->ConstructWidget<UVerticalBox>();
    Scroll->AddChild(Column);
    auto Text=[&](const TCHAR* Value,int32 Size,bool Heading=false){auto* T=WidgetTree->ConstructWidget<UTextBlock>();T->SetText(FText::FromString(Value));
        T->SetFont(Heading?MissionUIStyle::GetHeaderFont(Size):MissionUIStyle::GetRowFont(Size));T->SetColorAndOpacity(FSlateColor(FLinearColor(0.92f,0.96f,1)));return T;};
    auto* Header=WidgetTree->ConstructWidget<UBorder>();Header->SetBrushColor(FLinearColor(0.105f,0.113f,0.125f));Header->SetPadding(FMargin(12,10));
    auto* HeaderRow=WidgetTree->ConstructWidget<UHorizontalBox>();
    FactionLogo=WidgetTree->ConstructWidget<UImage>();FactionInsignia::Set(FactionLogo,TEXT("Terellian"),42.f);
    HeaderRow->AddChildToHorizontalBox(FactionLogo)->SetPadding(FMargin(0,0,12,0));
    auto* HeaderText = WidgetTree->ConstructWidget<UVerticalBox>();
    HeaderRow->AddChildToHorizontalBox(HeaderText)->SetVerticalAlignment(VAlign_Center);
    HeaderText->AddChildToVerticalBox(Text(TEXT("FLIGHT SCHOOL APPLICATION"),22,true));
    Header->SetContent(HeaderRow);
    Page->AddChildToVerticalBox(Header);
    auto* School = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("FlightSchoolAffiliation"));
    School->SetFont(MissionUIStyle::GetHeaderFont(16));
    School->SetColorAndOpacity(FLinearColor(.55f, .8f, .94f));
    School->SetText(INVTEXT("TERELLIAN ALLIANCE FLIGHT SCHOOL"));
    HeaderText->AddChildToVerticalBox(School)->SetPadding(FMargin(0, 4, 0, 0));
    Page->AddChildToVerticalBox(Split)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    auto* Intro = Text(TEXT("Enter your details for admission to flight training."), 16);
    Intro->SetAutoWrapText(true);
    Column->AddChildToVerticalBox(Intro)->SetPadding(FMargin(0, 0, 0, 12));
    auto Row=[&](const TCHAR* Label,UWidget* Input){auto* H=WidgetTree->ConstructWidget<UHorizontalBox>();
        auto* LabelBox=WidgetTree->ConstructWidget<USizeBox>();LabelBox->SetWidthOverride(140);LabelBox->SetContent(Text(Label,16));
        H->AddChildToHorizontalBox(LabelBox)->SetVerticalAlignment(VAlign_Center);
        auto* InputSlot=H->AddChildToHorizontalBox(Input);InputSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));InputSlot->SetVerticalAlignment(VAlign_Fill);
        auto* Height=WidgetTree->ConstructWidget<USizeBox>();Height->SetHeightOverride(44);Height->SetContent(H);
        Column->AddChildToVerticalBox(Height)->SetPadding(FMargin(0,0,0,10));};
    NameEdit=WidgetTree->ConstructWidget<UEditableTextBox>(UEditableTextBox::StaticClass(),TEXT("ModernNameEdit"));
    CallsignEdit=WidgetTree->ConstructWidget<UEditableTextBox>(UEditableTextBox::StaticClass(),TEXT("ModernCallsignEdit"));
    LastNameEdit = WidgetTree->ConstructWidget<UEditableTextBox>(UEditableTextBox::StaticClass(), TEXT("ModernLastNameEdit"));
    NextOfKinEdit = WidgetTree->ConstructWidget<UEditableTextBox>(UEditableTextBox::StaticClass(), TEXT("PilotNextOfKinEdit"));
    NextOfKinEdit->SetHintText(INVTEXT("Name, optional"));
    for(auto* Edit:{NameEdit.Get(),LastNameEdit.Get(),CallsignEdit.Get(),NextOfKinEdit.Get()}){auto Style=Edit->GetWidgetStyle();Style.SetFont(MissionUIStyle::GetRowFont(16));
        Style.SetForegroundColor(FLinearColor::White);Style.SetBackgroundColor(FLinearColor(0.025f,0.045f,0.065f));Style.SetPadding(FMargin(10,5));Edit->SetWidgetStyle(Style);}
    EmpireCombo=WidgetTree->ConstructWidget<UComboBoxString>();PlayStyleCombo=nullptr;
    EmpireCombo->OnGenerateWidgetEvent.BindDynamic(this,&UFirstTimeDlg::GenerateEmpireOption);
    for(auto* Combo:{EmpireCombo.Get()}){
        auto ComboStyle=Combo->GetWidgetStyle();
        ComboStyle.ComboButtonStyle.ButtonStyle.Normal.TintColor=FSlateColor(FLinearColor(0.025f,0.045f,0.065f));
        ComboStyle.ComboButtonStyle.ButtonStyle.Hovered.TintColor=FSlateColor(FLinearColor(0.08f,0.16f,0.22f));
        ComboStyle.ComboButtonStyle.ButtonStyle.Pressed.TintColor=FSlateColor(FLinearColor(0.08f,0.16f,0.22f));
        Combo->SetWidgetStyle(ComboStyle);}
    EmpireCombo->OnSelectionChanged.AddUniqueDynamic(this,&UFirstTimeDlg::OnEmpireLogoChanged);
    Row(TEXT("Given name"), NameEdit);
    Row(TEXT("Surname"), LastNameEdit);
    Row(TEXT("Callsign"), CallsignEdit);
    Row(TEXT("Affiliation"), EmpireCombo);
    HomeSystemCombo = WidgetTree->ConstructWidget<UComboBoxString>();
    TArray<FString> HomeSystems{TEXT("Janus"), TEXT("Isham")};
    if (const auto* Game = GetGameInstance())
        if (const auto* Environment = Game->GetSubsystem<UStarshatterEnvironmentSubsystem>())
            for (const StarSystem* System : Environment->GetRuntimeStarSystems())
                if (System && System->GetName() && *System->GetName())
                    HomeSystems.AddUnique(UTF8_TO_TCHAR(System->GetName()));
    HomeSystems.Sort();
    for (const FString& System : HomeSystems)
        HomeSystemCombo->AddOption(System);
    HomeSystemCombo->SetSelectedOption(TEXT("Janus"));
    Row(TEXT("Home system"), HomeSystemCombo);
    GraduatingInstitutionCombo = WidgetTree->ConstructWidget<UComboBoxString>(UComboBoxString::StaticClass(), TEXT("PilotGraduatingInstitutionCombo"));
    for (const TCHAR* Institution : {
        TEXT("Not specified"),
        TEXT("Terellian Naval Academy"),
        TEXT("Tal Vesta University"),
        TEXT("Edrin-Rell Aeronautical University (ERAU)"),
        TEXT("Jarnell Aerospace Institute"),
        TEXT("Janek Institute of Flight Sciences"),
        TEXT("Borovan Flight Test Academy"),
        TEXT("Meridian College of Aeronautics"),
        TEXT("Other institution")})
        GraduatingInstitutionCombo->AddOption(Institution);
    GraduatingInstitutionCombo->SetSelectedIndex(0);
    Column->AddChildToVerticalBox(Text(TEXT("University graduated from"), 16))
        ->SetPadding(FMargin(0.f, 0.f, 0.f, 4.f));
    auto* InstitutionField = WidgetTree->ConstructWidget<USizeBox>();
    InstitutionField->SetHeightOverride(44.f);
    InstitutionField->SetContent(GraduatingInstitutionCombo);
    Column->AddChildToVerticalBox(InstitutionField)->SetPadding(FMargin(0.f, 0.f, 0.f, 10.f));
    Row(TEXT("Next of kin"), NextOfKinEdit);
    NameError = Text(TEXT("Enter your given name and surname."), 14);
    NameError->SetColorAndOpacity(FLinearColor(1.f, .55f, .45f));
    NameError->SetVisibility(ESlateVisibility::Collapsed);
    Column->AddChildToVerticalBox(NameError);
    BuildBirthCalendar(*Column);
    auto* Preview = WidgetTree->ConstructWidget<UBorder>();
    Preview->SetBrushColor(FLinearColor(.02f, .035f, .052f));
    Preview->SetPadding(FMargin(32.f));
    Split->AddChildToHorizontalBox(Preview)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    auto* CharacterPanel = WidgetTree->ConstructWidget<UVerticalBox>();
    Preview->SetContent(CharacterPanel);
    AppearancePanel = Preview;
    CharacterPanel->AddChildToVerticalBox(Text(TEXT("BODY PREVIEW"), 22, true));
    auto* PreviewSpace = WidgetTree->ConstructWidget<UBorder>();
    PreviewSpace->SetBrushColor(FLinearColor(.008f, .014f, .023f));
    auto* PreviewSlot = CharacterPanel->AddChildToVerticalBox(PreviewSpace);
    PreviewSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    PreviewSlot->SetPadding(FMargin(0, 12));
    PilotPreview = WidgetTree->ConstructWidget<UViewport>();
    PilotPreview->SetBackgroundColor(FLinearColor(.008f, .014f, .023f));
    PilotPreview->SetVisibility(ESlateVisibility::HitTestInvisible);
    auto* PreviewInput = WidgetTree->ConstructWidget<UNativeWidgetHost>();
    const TWeakObjectPtr<UFirstTimeDlg> Dialog(this);
    PreviewInput->SetContent(UPilotAppearanceDlg::WrapPreview(SNullWidget::NullWidget,
        [Dialog]()
        {
            const auto* Self = Dialog.Get();
            return Self && Self->AppearanceEditor && Self->PilotPreviewActor.IsValid();
        },
        [Dialog]()
        {
            const auto* Self = Dialog.Get();
            return Self && !Self->bPilotFaceCloseUp;
        },
        [Dialog](FVector2D Delta, bool bOrbit)
        {
            if (auto* Self = Dialog.Get())
            {
                if (bOrbit)
                {
                    Self->PilotRotationSlider->SetValue(FMath::UnwindDegrees(
                        Self->PilotRotationSlider->GetValue() - static_cast<float>(Delta.X) * .45f));
                }
                else if (!Self->bPilotFaceCloseUp)
                {
                    constexpr double ShapePerUnit = .0004;
                    Self->PilotBuildSlider->SetValue(FMath::Clamp(
                        static_cast<float>(Self->PilotBuildSlider->GetValue() + Delta.X * ShapePerUnit), .96f, 1.04f));
                    Self->PilotHeightSlider->SetValue(FMath::Clamp(
                        static_cast<float>(Self->PilotHeightSlider->GetValue() - Delta.Y * ShapePerUnit), .96f, 1.04f));
                }
                Self->UpdatePilotPreviewTransform();
            }
        },
        [Dialog](float Wheel)
        {
            if (auto* Self = Dialog.Get())
            {
                Self->PilotPreviewZoom = FMath::Clamp(Self->PilotPreviewZoom - Wheel * .08f, .75f, 1.45f);
                Self->SetPilotPreviewFraming();
            }
        }));
    // Keep the viewport in UMG's tree so it survives a menu rebuild.
    auto* PreviewLayers = WidgetTree->ConstructWidget<UOverlay>();
    for (UWidget* Layer : {static_cast<UWidget*>(PilotPreview.Get()), static_cast<UWidget*>(PreviewInput)})
    {
        auto* SlotInPreview = PreviewLayers->AddChildToOverlay(Layer);
        SlotInPreview->SetHorizontalAlignment(HAlign_Fill);
        SlotInPreview->SetVerticalAlignment(VAlign_Fill);
    }
    PreviewSpace->SetContent(PreviewLayers);

    auto* BodyControls = WidgetTree->ConstructWidget<UHorizontalBox>();
    CharacterPanel->AddChildToVerticalBox(BodyControls);
    MaleChoice = WidgetTree->ConstructWidget<UCheckBox>();
    FemaleChoice = WidgetTree->ConstructWidget<UCheckBox>();
    MaleChoice->SetContent(Text(TEXT("M"), 16));
    FemaleChoice->SetContent(Text(TEXT("F"), 16));
    MaleChoice->SetIsChecked(true);
    MaleChoice->OnCheckStateChanged.AddUniqueDynamic(this, &UFirstTimeDlg::OnMaleChecked);
    FemaleChoice->OnCheckStateChanged.AddUniqueDynamic(this, &UFirstTimeDlg::OnFemaleChecked);
    for (auto* Choice : { MaleChoice.Get(), FemaleChoice.Get() })
        BodyControls->AddChildToHorizontalBox(Choice)->SetPadding(FMargin(0, 0, 16, 0));
    auto AddPreviewButton = [&](UHorizontalBox& ButtonRow, const TCHAR* IconPath, const FText& Tooltip, const TCHAR* Color)
    {
        auto* Button = WidgetTree->ConstructWidget<UButton>();
        MissionUIStyle::ApplyActionButtonStyle(Button, Color);
        MissionUIStyle::SetToolTip(Button, Tooltip);
        auto* Icon = WidgetTree->ConstructWidget<UImage>();
        MissionUIStyle::SetActionIcon(Icon, IconPath, FLinearColor::White);
        Icon->SetVisibility(ESlateVisibility::HitTestInvisible);
        auto* IconSize = WidgetTree->ConstructWidget<USizeBox>();
        IconSize->SetWidthOverride(24.f);
        IconSize->SetHeightOverride(24.f);
        IconSize->SetContent(Icon);
        auto* IconSlot = CastChecked<UButtonSlot>(Button->AddChild(IconSize));
        IconSlot->SetPadding(FMargin(12.f, 7.f));
        IconSlot->SetHorizontalAlignment(HAlign_Center);
        IconSlot->SetVerticalAlignment(VAlign_Center);
        ButtonRow.AddChildToHorizontalBox(Button)->SetPadding(FMargin(0, 0, 12, 0));
        return Button;
    };
    AddPreviewButton(*BodyControls, TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Arrow_L_256x256.T_Arrow_L_256x256"),
        INVTEXT("Previous body preset"), TEXT("Blue"))->OnClicked.AddDynamic(this, &UFirstTimeDlg::PreviousPilotPreset);
    AddPreviewButton(*BodyControls, TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Arrow_R_256x256.T_Arrow_R_256x256"),
        INVTEXT("Next body preset"), TEXT("Blue"))->OnClicked.AddDynamic(this, &UFirstTimeDlg::NextPilotPreset);
    AddPreviewButton(*BodyControls, TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Refresh_Back_256x256.T_Refresh_Back_256x256"),
        INVTEXT("Reset body shape"), TEXT("Blue"))->OnClicked.AddDynamic(this, &UFirstTimeDlg::ResetPilotShape);
    OpenAppearanceButton = AddPreviewButton(*BodyControls, TEXT("/Game/SciFiUIComponents/Textures/Icons3/T_Icon_Character.T_Icon_Character"),
        INVTEXT("Open full-screen appearance editor"), TEXT("Cyan"));
    OpenAppearanceButton->OnClicked.AddDynamic(this, &UFirstTimeDlg::OpenAppearanceEditor);
    PilotPresetLabel = Text(TEXT(""), 16);
    BodyControls->AddChildToHorizontalBox(PilotPresetLabel)->SetVerticalAlignment(VAlign_Center);
    PilotPresetPicker = WidgetTree->ConstructWidget<UComboBoxString>();
    PilotPresetPicker->SetMaxListHeight(420.f);
    PilotPresetPicker->SetToolTipText(INVTEXT("Choose a body preset for the sex selected on the application"));
    PilotPresetPicker->OnSelectionChanged.AddDynamic(this, &UFirstTimeDlg::OnPilotPresetSelected);
    PilotPresetPicker->SetVisibility(ESlateVisibility::Collapsed);
    CharacterPanel->AddChildToVerticalBox(PilotPresetPicker)->SetPadding(FMargin(0, 8, 0, 0));

    auto AddSlider = [&](UVerticalBox* Container, const TCHAR* Label, float Min, float Max, float Initial)
    {
        auto* RowBox = WidgetTree->ConstructWidget<UHorizontalBox>();
        Container->AddChildToVerticalBox(RowBox)->SetPadding(FMargin(0, 6, 0, 0));
        auto* LabelBox = WidgetTree->ConstructWidget<USizeBox>();
        LabelBox->SetWidthOverride(145.f);
        LabelBox->SetContent(Text(Label, 15));
        RowBox->AddChildToHorizontalBox(LabelBox)->SetVerticalAlignment(VAlign_Center);
        auto* Slider = WidgetTree->ConstructWidget<USlider>();
        Slider->SetMinValue(Min);
        Slider->SetMaxValue(Max);
        Slider->SetValue(Initial);
        RowBox->AddChildToHorizontalBox(Slider)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        return Slider;
    };
    PilotHeightSlider = AddSlider(CharacterPanel, TEXT("Height"), .96f, 1.04f, 1.f);
    PilotBuildSlider = AddSlider(CharacterPanel, TEXT("Build"), .96f, 1.04f, 1.f);
    PilotRotationSlider = AddSlider(CharacterPanel, TEXT("Rotate"), -180.f, 180.f, 0.f);
    PilotHeightSlider->OnValueChanged.AddDynamic(this, &UFirstTimeDlg::AdjustPilotHeight);
    PilotBuildSlider->OnValueChanged.AddDynamic(this, &UFirstTimeDlg::AdjustPilotBuild);
    PilotRotationSlider->OnValueChanged.AddDynamic(this, &UFirstTimeDlg::RotatePilotPreview);

    FaceHairControls = WidgetTree->ConstructWidget<UVerticalBox>();
    CharacterPanel->AddChildToVerticalBox(FaceHairControls)->SetPadding(FMargin(0, 14.f, 0, 0));
    FaceHairControls->SetVisibility(ESlateVisibility::Collapsed);
    auto* Framing = WidgetTree->ConstructWidget<UHorizontalBox>();
    FaceHairControls->AddChildToVerticalBox(Framing);
    auto* FaceFocus = AddPreviewButton(*Framing, TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Loupe_Plus_256x256.T_Loupe_Plus_256x256"),
        INVTEXT("Face close-up"), TEXT("Blue"));
    FaceFocus->OnClicked.AddDynamic(this, &UFirstTimeDlg::FocusPilotFace);
    auto* BodyFocus = AddPreviewButton(*Framing, TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Loupe_Minus_256x256.T_Loupe_Minus_256x256"),
        INVTEXT("Full body"), TEXT("Blue"));
    BodyFocus->OnClicked.AddDynamic(this, &UFirstTimeDlg::FocusPilotBody);

    FaceHairControls->AddChildToVerticalBox(Text(
        TEXT("Drag in full-body view to adjust build and height. Right-drag to rotate. Scroll to zoom."), 14));

    FaceHairControls->AddChildToVerticalBox(Text(TEXT("FACE"), 16, true))->SetPadding(FMargin(0, 8.f, 0, 0));
    AddSlider(FaceHairControls, TEXT("Iris hue"), 0.f, 1.f, .5f)->OnValueChanged.AddDynamic(this, &UFirstTimeDlg::AdjustIrisHue);
    AddSlider(FaceHairControls, TEXT("Skin detail"), 0.f, 1.f, .5f)->OnValueChanged.AddDynamic(this, &UFirstTimeDlg::AdjustSkinDetail);

    FaceHairControls->AddChildToVerticalBox(Text(TEXT("UNIFORM HAIR"), 16, true))->SetPadding(FMargin(0, 8.f, 0, 0));
    auto* Shaved = WidgetTree->ConstructWidget<UCheckBox>();
    Shaved->SetContent(Text(TEXT("Shaved"), 15));
    Shaved->OnCheckStateChanged.AddDynamic(this, &UFirstTimeDlg::SetPilotShaved);
    FaceHairControls->AddChildToVerticalBox(Shaved);
    AddSlider(FaceHairControls, TEXT("Hair darkness"), 0.f, 1.f, .5f)->OnValueChanged.AddDynamic(this, &UFirstTimeDlg::AdjustHairMelanin);
    AddSlider(FaceHairControls, TEXT("Hair warmth"), 0.f, 1.f, .5f)->OnValueChanged.AddDynamic(this, &UFirstTimeDlg::AdjustHairRedness);

    auto* Actions=WidgetTree->ConstructWidget<UHorizontalBox>();
    auto Action=[&](TObjectPtr<UButton>& Button,const TCHAR* Color,const TCHAR* Icon,const TCHAR* Tooltip){
        auto* Box=WidgetTree->ConstructWidget<USizeBox>();Box->SetWidthOverride(72);Box->SetHeightOverride(48);
        Button=WidgetTree->ConstructWidget<UButton>();MissionUIStyle::ApplyActionButtonStyle(Button,Color);MissionUIStyle::SetToolTip(Button, FText::FromString(Tooltip));
        auto* Image=WidgetTree->ConstructWidget<UImage>();
        if (auto* Texture=LoadObject<UTexture2D>(nullptr,Icon)) Image->SetBrushFromTexture(Texture,true);
        Image->SetColorAndOpacity(FLinearColor::White);
        Image->SetVisibility(ESlateVisibility::HitTestInvisible);
        auto* IconSize=WidgetTree->ConstructWidget<USizeBox>();IconSize->SetWidthOverride(24);IconSize->SetHeightOverride(24);IconSize->SetContent(Image);
        if(auto* IconSlot=Cast<UButtonSlot>(Button->AddChild(IconSize))){IconSlot->SetPadding(FMargin(9,5));IconSlot->SetHorizontalAlignment(HAlign_Center);IconSlot->SetVerticalAlignment(VAlign_Center);}
        Box->SetContent(Button);
        Actions->AddChildToHorizontalBox(Box)->SetPadding(FMargin(6,0));};
    Action(CancelBtn,TEXT("Red"),TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_OnOff_256x256.T_OnOff_256x256"),TEXT("Exit to Windows"));
    Action(AcceptBtn,TEXT("Green"),TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Arrow_R_256x256.T_Arrow_R_256x256"),TEXT("Submit Application"));
    auto* ActionSlot = Form->AddChildToVerticalBox(Actions);
    ActionSlot->SetPadding(FMargin(0.f, 8.f, 0.f, 0.f));
    ActionSlot->SetHorizontalAlignment(HAlign_Right);
    bModernDialogBuilt=true;
}

void UFirstTimeDlg::BuildBirthCalendar(UVerticalBox& Parent)
{
    FDateTime ApplicationDate(2228, 1, 1);
    if (const UGameInstance* Game = GetGameInstance())
        if (const auto* Clock = Game->GetSubsystem<UTimerSubsystem>())
        {
            const FDateTime Now = Clock->GetUniverseDateTime();
            if (Now >= ApplicationDate && Now.GetYear() < 2300)
                ApplicationDate = Now;
        }

    const int32 LatestYear = ApplicationDate.GetYear() - 18;
    const int32 Month = ApplicationDate.GetMonth();
    const int32 Day = FMath::Min(ApplicationDate.GetDay(), FDateTime::DaysInMonth(LatestYear, Month));
    LatestBirthDate = FDateTime(LatestYear, Month, Day);

    BirthDateLabel = WidgetTree->ConstructWidget<UTextBlock>();
    BirthDateLabel->SetFont(MissionUIStyle::GetRowFont(14));
    BirthDateLabel->SetText(INVTEXT("DATE OF BIRTH"));
    Parent.AddChildToVerticalBox(BirthDateLabel)->SetPadding(FMargin(0, 4, 0, 5));

    auto* Selectors = WidgetTree->ConstructWidget<UHorizontalBox>();
    BirthMonth = WidgetTree->ConstructWidget<UComboBoxString>();
    BirthYear = WidgetTree->ConstructWidget<UComboBoxString>();
    static const TCHAR* Months[] = { TEXT("Jan"), TEXT("Feb"), TEXT("Mar"), TEXT("Apr"), TEXT("May"), TEXT("Jun"),
                                     TEXT("Jul"), TEXT("Aug"), TEXT("Sep"), TEXT("Oct"), TEXT("Nov"), TEXT("Dec") };
    for (const TCHAR* MonthLabel : Months)
        BirthMonth->AddOption(MonthLabel);
    for (int32 Year = 2200; Year <= LatestBirthDate.GetYear(); ++Year)
        BirthYear->AddOption(FString::FromInt(Year));
    BirthMonth->SetSelectedIndex(0);
    BirthYear->SetSelectedOption(FString::FromInt(LatestBirthDate.GetYear()));
    Selectors->AddChildToHorizontalBox(BirthMonth)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    Selectors->AddChildToHorizontalBox(BirthYear)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    Parent.AddChildToVerticalBox(Selectors)->SetPadding(FMargin(0, 0, 0, 5));

    BirthCalendar = WidgetTree->ConstructWidget<UNativeWidgetHost>();
    Parent.AddChildToVerticalBox(BirthCalendar);
    BirthMonth->OnSelectionChanged.AddUniqueDynamic(this, &UFirstTimeDlg::OnBirthMonthOrYearChanged);
    BirthYear->OnSelectionChanged.AddUniqueDynamic(this, &UFirstTimeDlg::OnBirthMonthOrYearChanged);
    RefreshBirthCalendar();
}

void UFirstTimeDlg::OnBirthMonthOrYearChanged(FString, ESelectInfo::Type)
{
    RefreshBirthCalendar();
}

void UFirstTimeDlg::RefreshBirthCalendar()
{
    const int32 Year = FCString::Atoi(*BirthYear->GetSelectedOption());
    const int32 Month = BirthMonth->GetSelectedIndex() + 1;
    if (Year < 2200 || Year > LatestBirthDate.GetYear() || Month < 1 || Month > 12)
        return;

    auto Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(1));
    static const TCHAR* Days[] = { TEXT("Sun"), TEXT("Mon"), TEXT("Tue"), TEXT("Wed"),
                                   TEXT("Thu"), TEXT("Fri"), TEXT("Sat") };
    for (int32 Column = 0; Column < 7; ++Column)
        Grid->AddSlot(Column, 0)[SNew(STextBlock).Text(FText::FromString(Days[Column])).Font(MissionUIStyle::GetRowFont(12))];

    const int32 Offset = (static_cast<int32>(FDateTime(Year, Month, 1).GetDayOfWeek()) + 1) % 7;
    const TWeakObjectPtr<UFirstTimeDlg> Self(this);
    for (int32 Day = 1; Day <= FDateTime::DaysInMonth(Year, Month); ++Day)
    {
        const int32 Cell = Offset + Day - 1;
        const FDateTime Date(Year, Month, Day);
        Grid->AddSlot(Cell % 7, 1 + Cell / 7)
        [
            SNew(SButton).IsEnabled(Date <= LatestBirthDate)
            .Text(FText::AsNumber(Day))
            .OnClicked_Lambda([Self, Date]()
            {
                if (auto* Owner = Self.Get())
                {
                    Owner->SelectedBirthDate = Date;
                    Owner->BirthDateLabel->SetText(FText::Format(INVTEXT("DATE OF BIRTH  {0}"),
                        FText::FromString(Date.ToString(TEXT("%Y-%m-%d")))));
                }
                return FReply::Handled();
            })
        ];
    }
    BirthCalendar->SetContent(Grid);
}

void UFirstTimeDlg::OpenAppearanceEditor()
{
    auto* PC = GetOwningPlayer();
    auto* Registry = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterAssetRegistrySubsystem>() : nullptr;
    auto* Root = Cast<UCanvasPanel>(WidgetTree->RootWidget);
    if (AppearanceEditor || !PC || !Registry || !Root || !AppearancePanel || !ApplicationLayout)
        return;

    const TSubclassOf<UUserWidget> Class = Registry->GetWidgetClass(TEXT("UI.PilotAppearanceDlgClass"), true);
    if (!Class || !Class->IsChildOf(UPilotAppearanceDlg::StaticClass()))
        return;
    AppearanceEditor = CreateWidget<UPilotAppearanceDlg>(PC, Class);
    if (!AppearanceEditor)
        return;
    AppearanceEditor->OnDone.BindUObject(this, &UFirstTimeDlg::CloseAppearanceEditor);
    AppearancePanel->RemoveFromParent();
    OpenAppearanceButton->SetVisibility(ESlateVisibility::Collapsed);
    MaleChoice->SetVisibility(ESlateVisibility::Collapsed);
    FemaleChoice->SetVisibility(ESlateVisibility::Collapsed);
    PilotPresetPicker->SetVisibility(ESlateVisibility::Visible);
    FaceHairControls->SetVisibility(ESlateVisibility::Visible);
    FocusPilotFace();
    AppearanceEditor->SetAppearancePanel(AppearancePanel);
    if (UWidget* Page = ApplicationLayout->GetParent())
        Page->SetVisibility(ESlateVisibility::Collapsed);
    auto* EditorSlot = Root->AddChildToCanvas(AppearanceEditor);
    EditorSlot->SetAnchors(FAnchors(0.f, 0.f, 1.f, 1.f));
    EditorSlot->SetOffsets(FMargin(0.f));
    EditorSlot->SetZOrder(2);
    AppearanceEditor->SetKeyboardFocus();
}

void UFirstTimeDlg::CloseAppearanceEditor()
{
    if (!AppearanceEditor)
        return;
    AppearanceEditor->SetAppearancePanel(nullptr);
    AppearanceEditor->RemoveFromParent();
    AppearanceEditor = nullptr;
    ApplicationLayout->AddChildToHorizontalBox(AppearancePanel)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    if (UWidget* Page = ApplicationLayout->GetParent())
        Page->SetVisibility(ESlateVisibility::Visible);
    OpenAppearanceButton->SetVisibility(ESlateVisibility::Visible);
    MaleChoice->SetVisibility(ESlateVisibility::Visible);
    FemaleChoice->SetVisibility(ESlateVisibility::Visible);
    PilotPresetPicker->SetVisibility(ESlateVisibility::Collapsed);
    FaceHairControls->SetVisibility(ESlateVisibility::Collapsed);
    FocusPilotBody();
    OpenAppearanceButton->SetKeyboardFocus();
}

namespace
{
    // A small dressing bay in the portrait world only. One batch per finish.
    void BuildPilotBay(UViewport& View)
    {
        auto* Cube = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
        auto* Material = LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
        if (!Cube || !Material) return;
        AActor* Bay = View.Spawn(AActor::StaticClass());
        if (!Bay) return;
        const FLinearColor Finish[] = {{.018f,.033f,.059f},{.074f,.132f,.192f},{.16f,.23f,.31f},{.42f,1.4f,2.6f}};
        UInstancedStaticMeshComponent* Panels[4]{};
        for (int32 Index=0; Index<4; ++Index)
        {
            auto* Batch=NewObject<UInstancedStaticMeshComponent>(Bay);
            Bay->AddInstanceComponent(Batch);
            if (!Index) Bay->SetRootComponent(Batch);
            else Batch->SetupAttachment(Bay->GetRootComponent());
            Batch->SetStaticMesh(Cube);
            Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Batch->SetCanEverAffectNavigation(false);
            Batch->SetCastShadow(false);
            auto* Tint=UMaterialInstanceDynamic::Create(Material,Batch);
            Tint->SetVectorParameterValue(TEXT("Color"),Finish[Index]);
            Batch->SetMaterial(0,Tint);
            Batch->RegisterComponent();
            Panels[Index]=Batch;
        }
        auto Panel=[&](int32 Index, FVector Center, FVector Size)
        {
            Panels[Index]->AddInstance(FTransform(FQuat::Identity,Center,Size*.01));
        };
        Panel(0,{-140,0,155},{8,1600,660});
        Panel(0,{0,0,-4},{800,1600,6});
        for (int32 I=-5; I<=5; ++I)
        {
            const double Y=116.*I;
            Panel(1,{-132,Y,220},{6,114,438});
            Panel(2,{-128,Y,32},{3,114,3});
            Panel(0,{0,Y,-1},{258,115,2});
        }
        for (double Sign : {-1.,1.})
        {
            Panel(0,{-121,Sign*126,220},{14,17,440});
            Panel(3,{-113,Sign*126,140},{2,3,214});
            Panel(2,{-124,Sign*210,220},{9,6,440});
            Panel(3,{0,Sign*86,.15},{238,1,.25});
        }
        auto* Key=NewObject<UPointLightComponent>(Bay);
        Bay->AddInstanceComponent(Key);
        Key->SetupAttachment(Bay->GetRootComponent());
        Key->SetRelativeLocation(FVector(125,-80,205));
        Key->SetCastShadows(false);
        Key->SetIntensity(850.f);
        Key->SetAttenuationRadius(680.f);
        Key->RegisterComponent();
        auto* Rim=NewObject<UPointLightComponent>(Bay);
        Bay->AddInstanceComponent(Rim);
        Rim->SetupAttachment(Bay->GetRootComponent());
        Rim->SetRelativeLocation(FVector(-40,120,190));
        Rim->SetLightColor(FLinearColor(.44f,.69f,1.f));
        Rim->SetCastShadows(false);
        Rim->SetIntensity(360.f);
        Rim->SetAttenuationRadius(480.f);
        Rim->RegisterComponent();
    }
}

void UFirstTimeDlg::RefreshPilotPreview()
{
    const bool bFemale = FemaleChoice && FemaleChoice->IsChecked();
    const auto Presets = OrionPilotAppearance::BodyPresets(bFemale);
    const int32 Count = Presets.Num();
    PilotPresetIndex = (PilotPresetIndex + Count) % Count;
    PilotPreset = Presets[PilotPresetIndex];
    if (PilotPresetPicker)
    {
        const TGuardValue<bool> Refreshing(bRefreshingPilotPresetPicker, true);
        if (PilotPresetPicker->GetOptionCount() != Count || PilotPresetPicker->GetOptionAtIndex(0) != Presets[0].ToString())
        {
            PilotPresetPicker->ClearOptions();
            for (FName Preset : Presets)
                PilotPresetPicker->AddOption(Preset.IsNone() ? INVTEXT("Original Orion pilot").ToString() : Preset.ToString());
        }
        PilotPresetPicker->SetSelectedIndex(PilotPresetIndex);
    }
    if (PilotPresetLabel)
        PilotPresetLabel->SetText(FText::Format(INVTEXT("{0} ({1} of {2})"),
            PilotPreset.IsNone() ? INVTEXT("Original Orion pilot") : FText::FromName(PilotPreset),
            FText::AsNumber(PilotPresetIndex + 1), FText::AsNumber(Count)));

    if (!PilotPreview || !FApp::CanEverRender() || !PilotPreview->GetViewportWorld())
        return;
    auto* PreviewClass = OrionPilotAppearance::BaseBodyClass(PilotPreset).TryLoadClass<AActor>();
    if (!PreviewClass)
        return;
    AActor* Previous = PilotPreviewActor.Get();
    AActor* NextPilot = PilotPreview->Spawn(PreviewClass);
    if (!NextPilot) return;
    if (!Previous || Previous->GetWorld()!=NextPilot->GetWorld())
        BuildPilotBay(*PilotPreview);
    else Previous->Destroy();
    PilotPreviewActor = NextPilot;
    UE_LOG(LogFirstTimeDlg, Display, TEXT("Pilot preview spawned %s"), *NextPilot->GetName());
    if (AActor* Actor = PilotPreviewActor.Get())
    {
        Actor->SetActorEnableCollision(false);
        PilotPreview->SetLightIntensity(1.2f);
        PilotPreview->SetSkyIntensity(1.f);
        SetPilotPreviewFraming();
        UpdatePilotPreviewTransform();
    }
}

void UFirstTimeDlg::UpdatePilotPreviewTransform()
{
    if (AActor* Actor = PilotPreviewActor.Get())
    {
        Actor->SetActorScale3D(OrionPilotAppearance::Scale(PilotHeightSlider->GetValue(), PilotBuildSlider->GetValue()));
        Actor->SetActorRotation(FRotator(0, PilotRotationSlider->GetValue() - 90.f, 0));
        OrionPilotAppearance::ApplyFaceHair(*Actor, FaceHair);
        SetPilotPreviewFraming();
    }
}

void UFirstTimeDlg::SetPilotPreviewFraming()
{
    if (!PilotPreview)
        return;

    const double Height = PilotHeightSlider ? PilotHeightSlider->GetValue() : 1.0;
    PilotPreview->SetViewLocation(bPilotFaceCloseUp ?
        FVector(78 * PilotPreviewZoom, 0, 162 * Height) : FVector(265 * PilotPreviewZoom, 0, 104));
    PilotPreview->SetViewRotation(bPilotFaceCloseUp ? FRotator(0, 180, 0) : FRotator(-2, 180, 0));
}

void UFirstTimeDlg::FocusPilotFace()
{
    bPilotFaceCloseUp = true;
    PilotPreviewZoom = 1.f;
    SetPilotPreviewFraming();
}

void UFirstTimeDlg::FocusPilotBody()
{
    bPilotFaceCloseUp = false;
    PilotPreviewZoom = 1.f;
    SetPilotPreviewFraming();
}
void UFirstTimeDlg::AdjustIrisHue(float Value) { FaceHair.IrisHue = Value; UpdatePilotPreviewTransform(); }
void UFirstTimeDlg::AdjustSkinDetail(float Value) { FaceHair.SkinDetail = Value; UpdatePilotPreviewTransform(); }
void UFirstTimeDlg::AdjustHairMelanin(float Value) { FaceHair.HairMelanin = Value; UpdatePilotPreviewTransform(); }
void UFirstTimeDlg::AdjustHairRedness(float Value) { FaceHair.HairRedness = Value; UpdatePilotPreviewTransform(); }
void UFirstTimeDlg::SetPilotShaved(bool bShaved) { FaceHair.bShaved = bShaved; UpdatePilotPreviewTransform(); }

void UFirstTimeDlg::PreviousPilotPreset() { --PilotPresetIndex; RefreshPilotPreview(); }
void UFirstTimeDlg::NextPilotPreset() { ++PilotPresetIndex; RefreshPilotPreview(); }

void UFirstTimeDlg::OnPilotPresetSelected(FString Selection, ESelectInfo::Type)
{
    if (bRefreshingPilotPresetPicker || Selection.IsEmpty())
        return;
    const int32 Index = PilotPresetPicker->FindOptionIndex(Selection);
    if (Index != INDEX_NONE && Index != PilotPresetIndex)
    {
        PilotPresetIndex = Index;
        RefreshPilotPreview();
    }
}
void UFirstTimeDlg::RotatePilotPreview(float) { UpdatePilotPreviewTransform(); }
void UFirstTimeDlg::AdjustPilotHeight(float) { UpdatePilotPreviewTransform(); }
void UFirstTimeDlg::AdjustPilotBuild(float) { UpdatePilotPreviewTransform(); }

void UFirstTimeDlg::ResetPilotShape()
{
    PilotHeightSlider->SetValue(1.f);
    PilotBuildSlider->SetValue(1.f);
    PilotRotationSlider->SetValue(0.f);
    UpdatePilotPreviewTransform();
}

void UFirstTimeDlg::OnMaleChecked(bool bChecked)
{
    if (bChecked)
    {
        FemaleChoice->SetIsChecked(false);
        PilotPresetIndex = 0;
        RefreshPilotPreview();
    }
    else if (!FemaleChoice->IsChecked())
        MaleChoice->SetIsChecked(true);
}

void UFirstTimeDlg::OnFemaleChecked(bool bChecked)
{
    if (bChecked)
    {
        MaleChoice->SetIsChecked(false);
        PilotPresetIndex = 0;
        RefreshPilotPreview();
    }
    else if (!MaleChoice->IsChecked())
        FemaleChoice->SetIsChecked(true);
}

void UFirstTimeDlg::OnEmpireLogoChanged(FString SelectedItem,ESelectInfo::Type)
{
    FactionInsignia::Set(FactionLogo, SelectedItem, 42.f);
    if (auto* School = Cast<UTextBlock>(WidgetTree ? WidgetTree->FindWidget(TEXT("FlightSchoolAffiliation")) : nullptr))
        School->SetText(SelectedItem.Contains(TEXT("Marakan"), ESearchCase::IgnoreCase)
            ? INVTEXT("MARAKAN FLIGHT SCHOOL") : INVTEXT("TERELLIAN ALLIANCE FLIGHT SCHOOL"));
}

UWidget* UFirstTimeDlg::GenerateEmpireOption(FString Item)
{
    if(!WidgetTree) return nullptr;
    if (const auto* Existing=EmpireOptionWidgets.Find(Item)) return Existing->Get();
    auto* Label=WidgetTree->ConstructWidget<UTextBlock>();
    EmpireOptionWidgets.Add(Item,Label);
    Label->SetText(FText::FromString(Item)); Label->SetFont(MissionUIStyle::GetRowFont(15));
    Label->SetColorAndOpacity(FSlateColor(FLinearColor::White)); return Label;
}
