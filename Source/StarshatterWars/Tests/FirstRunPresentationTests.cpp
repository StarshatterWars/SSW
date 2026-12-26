#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ScopedTestWorldContext.h"
#include "Misc/ScopeExit.h"
#include "FirstTimeDlg.h"
#include "PlayerSaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "Components/CheckBox.h"
#include "MenuDlg.h"
#include "MenuScreen.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Blueprint/WidgetTree.h"
#include "Components/SizeBox.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/VerticalBox.h"
#include "Components/TextBlock.h"
#include "Components/Overlay.h"
#include "Components/NativeWidgetHost.h"
#include "Components/EditableTextBox.h"
#include "Components/ComboBoxString.h"
#include "Components/Image.h"
#include "Components/Button.h"
#include "Components/CanvasPanelSlot.h"
#include "Engine/Texture2D.h"
#include "Slate/WidgetRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "OrionPilotAppearance.h"
#include "Misc/FileHelper.h"
#include "ImageUtils.h"
#include "RenderingThread.h"
#include "AssetCompilingManager.h"
#include "ShaderCompiler.h"
#include "ContentStreaming.h"
#include "FormattingUtils.h"
#include "Internationalization/Regex.h"
#include "HAL/FileManager.h"
#include "RHI.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFirstRunPresentationTest,"Starshatter.Menu.FirstRunAndCircularLogo",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFirstRunPresentationTest::RunTest(const FString& Parameters)
{
    auto* World=UWorld::CreateWorld(EWorldType::Game,false);
    FScopedSSWTestWorldContext TestWorldContext1(World);World->SetGameInstance(NewObject<UGameInstance>());
    ON_SCOPE_EXIT {World->DestroyWorld(false);};
    UClass* SetupClass=LoadClass<UFirstTimeDlg>(nullptr,TEXT("/Game/Screens/Main/WBP_FirstTimeDlg.WBP_FirstTimeDlg_C"));
    if(!TestNotNull(TEXT("Actual first-run Blueprint loads"),SetupClass))return false;
    auto* Setup=NewObject<UFirstTimeDlg>(World,SetupClass);Setup->Initialize();
    auto* Router=NewObject<UMenuScreen>(World);Setup->SetMenuManager(Router);auto SetupSlate=Setup->TakeWidget();
    TestTrue(TEXT("First-run retains its menu router through Blueprint construction"),Setup->GetMenuManager()==Router);
    TestTrue(TEXT("Callsign is enabled"),Setup->CallsignEdit->GetIsEnabled());
    TestFalse(TEXT("Callsign accepts editing"),Setup->CallsignEdit->GetIsReadOnly());
    TestTrue(TEXT("Visible callsign and stored callsign are the same widget"),Setup->WidgetTree->FindWidget(TEXT("ModernCallsignEdit"))==Setup->CallsignEdit);
    AddInfo(FString::Printf(TEXT("Callsign text binding=%d, change binding=%d"),Setup->CallsignEdit->TextDelegate.IsBound(),Setup->CallsignEdit->OnTextChanged.IsBound()));
    TestTrue(TEXT("Create pilot is bound after Blueprint construction"),Setup->AcceptBtn->OnClicked.IsBound());
    TestTrue(TEXT("Exit is bound after Blueprint construction"),Setup->CancelBtn->OnClicked.IsBound());
    auto* Frame=Cast<USizeBox>(Setup->WidgetTree->FindWidget(TEXT("FirstRunFrame")));
    if (!TestNotNull(TEXT("First-run frame exists"), Frame)) return false;
    const auto* FrameSlot = Cast<UCanvasPanelSlot>(Frame->Slot);
    if (!TestNotNull(TEXT("First-run viewport anchors exist"), FrameSlot)) return false;
    TestTrue(TEXT("First-run fills the viewport"),
        FrameSlot->GetAnchors().Minimum == FVector2D::ZeroVector &&
        FrameSlot->GetAnchors().Maximum == FVector2D(1.0));
    auto* ApplicationPage = Cast<UVerticalBox>(Frame->GetContent());
    if (!TestNotNull(TEXT("Application header and body stack vertically"), ApplicationPage)) return false;
    auto* ApplicationHeader = Cast<UBorder>(ApplicationPage->GetChildAt(0));
    if (!TestNotNull(TEXT("The header comes before the application body"), ApplicationHeader)) return false;
    TestTrue(TEXT("The preview is below the same header as the form"),
        ApplicationPage->GetChildAt(1) == Setup->ApplicationLayout.Get() &&
        Setup->AppearancePanel && Setup->AppearancePanel->GetParent() == Setup->ApplicationLayout.Get());
    TestTrue(TEXT("The body selector displays a choice number"), Setup->PilotPresetLabel &&
        Setup->PilotPresetLabel->GetText().EqualTo(FText::Format(INVTEXT("Kelvin (1 of {0})"),
            FText::AsNumber(OrionPilotAppearance::BodyPresets(false).Num()))));
    for (const bool bFemale : {false, true})
    {
        UCheckBox* Choice = bFemale ? Setup->FemaleChoice.Get() : Setup->MaleChoice.Get();
        Choice->SetIsChecked(true);
        Choice->OnCheckStateChanged.Broadcast(true);
        const auto Presets = OrionPilotAppearance::BodyPresets(bFemale);
        const FName Additional = bFemale ? FName(TEXT("Vivian")) : FName(TEXT("Bruce"));
        TestEqual(TEXT("A new preset is listed only if its assembled body is present"), Presets.Contains(Additional),
            FPackageName::DoesPackageExist(OrionPilotAppearance::BaseBodyClass(Additional).GetLongPackageName()));
        TestEqual(TEXT("The sculptor selector contains every preset for this group"), Setup->PilotPresetPicker->GetOptionCount(), Presets.Num());
        TestEqual(TEXT("The sculptor selector excludes the other group"), Setup->PilotPresetPicker->FindOptionIndex(bFemale ? TEXT("Kelvin") : TEXT("Asha")), INDEX_NONE);
        for (const FName Preset : Presets)
        {
            TestEqual(TEXT("The sculptor cycles through each MetaHuman"), Setup->PilotPreset, Preset);
            TestTrue(FString::Printf(TEXT("Character sculptor preset '%s' has an installed MetaHuman"),
                Preset.IsNone() ? TEXT("Original Orion pilot") : *Preset.ToString()),
                FPackageName::DoesPackageExist(OrionPilotAppearance::BaseBodyClass(Preset).GetLongPackageName()));
            Setup->NextPilotPreset();
        }
        TestEqual(TEXT("The sculptor wraps back to its first MetaHuman"), Setup->PilotPreset, Presets[0]);
    }
    Setup->MaleChoice->SetIsChecked(true);
    Setup->MaleChoice->OnCheckStateChanged.Broadcast(true);
    const auto* AppearanceButton = Setup->OpenAppearanceButton.Get();
    const auto* AppearanceIconBox = AppearanceButton ? Cast<USizeBox>(AppearanceButton->GetContent()) : nullptr;
    const auto* AppearanceIcon = AppearanceIconBox ? Cast<UImage>(AppearanceIconBox->GetContent()) : nullptr;
    TestTrue(TEXT("The full-screen appearance action has an icon and tooltip"),
        AppearanceIcon && AppearanceIcon->GetBrush().GetResourceObject() && !AppearanceButton->GetToolTipText().IsEmpty());
    TestTrue(TEXT("The appearance action uses the standard cyan button"), AppearanceButton &&
        AppearanceButton->GetStyle().Normal.GetResourceObject() &&
        AppearanceButton->GetStyle().Normal.GetResourceObject()->GetName() == TEXT("T_Btn01Cyan_n"));
    TestNotNull(TEXT("Pilot name input"),Setup->NameEdit.Get());TestNotNull(TEXT("Callsign input"),Setup->CallsignEdit.Get());
    TestEqual(TEXT("All three factions can receive an application"),Setup->EmpireCombo->GetOptionCount(),3);
    auto* GeneratedOption=Setup->GenerateEmpireOption(TEXT("Terellian Alliance"));
    TestTrue(TEXT("Combo labels are retained by the first-run panel"),Setup->EmpireOptionWidgets.FindRef(TEXT("Terellian Alliance"))==GeneratedOption);
    TestTrue(TEXT("Repeated selection reuses the retained label"),Setup->GenerateEmpireOption(TEXT("Terellian Alliance"))==GeneratedOption);
    TestTrue(TEXT("Dantari applicants can request a decision"),Setup->EmpireCombo->FindOptionIndex(TEXT("Dantari Separatists")) != INDEX_NONE);
    TestNull(TEXT("Flight model is no longer a first-run choice"),Setup->PlayStyleCombo.Get());
    FS_PlayerGameInfo Defaults;Defaults.FlightModel=0;Setup->ApplyUiToPlayerInfo(Defaults);
    TestEqual(TEXT("New pilots start with Arcade flight"),Defaults.FlightModel,2);
    TestEqual(TEXT("New pilots have no campaign assignment"),Defaults.Campaign,0);
    TestTrue(TEXT("New pilots have no selected campaign row"),Defaults.CampaignRowName.IsNone());
    TArray<UWidget*> Widgets;
    Setup->WidgetTree->GetAllWidgets(Widgets);
    const int32 ComboCount = Widgets.FilterByPredicate([](const UWidget* Widget)
    {
        return Widget->IsA<UComboBoxString>();
    }).Num();
    TestEqual(TEXT("The application and sculptor expose six selectors"), ComboCount, 6);
    TestEqual(TEXT("The sculptor selector contains the selected sex's full roster"), Setup->PilotPresetPicker->GetOptionCount(),
        OrionPilotAppearance::BodyPresets(Setup->FemaleChoice->IsChecked()).Num());
    TestTrue(TEXT("University is optional by default"), Defaults.PilotGraduatingInstitution.IsEmpty());
    TestTrue(TEXT("Next of kin is optional by default"), Defaults.PilotNextOfKin.IsEmpty());
    if (!TestNotNull(TEXT("Graduating institution selector"), Setup->GraduatingInstitutionCombo.Get()) ||
        !TestNotNull(TEXT("Next-of-kin input"), Setup->NextOfKinEdit.Get()))
        return false;
    const FString Academy(TEXT("Edrin-Rell Aeronautical University (ERAU)"));
    Setup->GraduatingInstitutionCombo->SetSelectedOption(Academy);
    Setup->NextOfKinEdit->SetText(INVTEXT("  Dana Venn  "));
    Setup->NameEdit->SetText(INVTEXT("Caloy"));
    Setup->LastNameEdit->SetText(INVTEXT("Venn"));
    Setup->CallsignEdit->SetText(INVTEXT("Caloy"));
    Setup->FemaleChoice->SetIsChecked(true);
    Setup->OnFemaleChecked(true);
    Setup->SelectedBirthDate = FDateTime(2204, 2, 29);
    FS_PlayerGameInfo Identity;
    Setup->ApplyUiToPlayerInfo(Identity);
    TestEqual(TEXT("Pilot display name joins both fields"), Identity.Name, FString(TEXT("Caloy Venn")));
    TestEqual(TEXT("Pilot sex stores the selected value"), Identity.PilotSex, FName(TEXT("F")));
    TestTrue(TEXT("Pilot date preserves a leap day"), Identity.PilotDateOfBirth == FDateTime(2204, 2, 29));
    TestEqual(TEXT("The application records the selected school"), Identity.PilotGraduatingInstitution, Academy);
    TestEqual(TEXT("The application records next of kin without surrounding whitespace"), Identity.PilotNextOfKin, FString(TEXT("Dana Venn")));
    auto* Save = NewObject<UPlayerSaveGame>();
    Save->PlayerInfo = Identity;
    TArray<uint8> SavedBytes;
    if (!TestTrue(TEXT("Extended personnel record serializes"), UGameplayStatics::SaveGameToMemory(Save, SavedBytes)))
        return false;
    const auto* Reloaded = Cast<UPlayerSaveGame>(UGameplayStatics::LoadGameFromMemory(SavedBytes));
    if (!TestNotNull(TEXT("Extended personnel record reloads"), Reloaded))
        return false;
    TestEqual(TEXT("The saved pilot retains the selected school"), Reloaded->PlayerInfo.PilotGraduatingInstitution, Academy);
    TestEqual(TEXT("The saved pilot retains next of kin"), Reloaded->PlayerInfo.PilotNextOfKin, FString(TEXT("Dana Venn")));
    TestEqual(TEXT("2200 is not a leap year"), FDateTime::DaysInMonth(2200, 2), 28);
    const auto CheckLetters = [&]
    {
        for (const EEMPIRE_NAME Empire : {EEMPIRE_NAME::Marakan, EEMPIRE_NAME::Dantari})
        {
            Identity.Empire = static_cast<int32>(Empire);
            Setup->ShowWelcomeLetter(Identity);
            const auto* Denial = Cast<UTextBlock>(Setup->WidgetTree->FindWidget(TEXT("FlightSchoolWelcomeText")));
            TestTrue(TEXT("Unavailable faction sends a personalized denial"),
                Denial && Denial->GetText().ToString().Contains(TEXT("Venn")) &&
                Denial->GetText().ToString().Contains(TEXT("declined")));
            Setup->ContinueFromWelcomeLetter();
        }
        Identity.Empire = static_cast<int32>(EEMPIRE_NAME::Terellian);
        Setup->ShowWelcomeLetter(Identity);
        const auto* Welcome = Cast<UTextBlock>(Setup->WidgetTree->FindWidget(TEXT("FlightSchoolWelcomeText")));
        TestTrue(TEXT("Terellian acceptance gives Borova reporting orders and the Janus training destination"),
            Welcome && Welcome->GetText().ToString().Contains(TEXT("Cadet Venn")) &&
            Welcome->GetText().ToString().Contains(TEXT("Proteus in Borova orbit for transfer aboard Archon")) &&
            Welcome->GetText().ToString().Contains(TEXT("training begins in the Janus system")));
    };
    auto* Menu=NewObject<UMenuDlg>(World);Menu->Initialize();auto MenuSlate=Menu->TakeWidget();
    auto* Logo=Cast<UImage>(Menu->WidgetTree->FindWidget(TEXT("SSWMenu_CircularLogo")));
    if(!TestNotNull(TEXT("Main menu circular logo widget exists"),Logo))return false;
    TestTrue(TEXT("Circular asset is actually assigned"),Logo->GetBrush().GetResourceObject() && Logo->GetBrush().GetResourceObject()->GetPathName()==TEXT("/Game/UI/Materials/M_UISSWCircularLogo.M_UISSWCircularLogo"));
    auto* Options=Cast<UButton>(Menu->WidgetTree->FindWidget(TEXT("BtnOptions")));
    TestTrue(TEXT("Options is absent from main menu"),!Options || Options->GetVisibility()==ESlateVisibility::Collapsed || !Options->GetParent());
    TArray<UWidget*> MenuWidgets;
    Menu->WidgetTree->GetAllWidgets(MenuWidgets);
    int32 VisibleActions = 0;
    for (const UWidget* Widget : MenuWidgets)
    {
        if (Widget && Widget->IsA<UButton>() && Widget->IsVisible()) ++VisibleActions;
        if (const auto* Text = Cast<UTextBlock>(Widget))
            TestFalse(TEXT("No permanent Play caption"), Text->GetText().ToString().Equals(TEXT("PLAY GAME"), ESearchCase::IgnoreCase));
    }
    TestEqual(TEXT("Only Play and Exit appear on the main menu"), VisibleActions, 2);
    double PlayBottom = 0.;
    for (const TCHAR* Name : {TEXT("BtnStart"), TEXT("BtnQuit")})
    {
        auto* Button = Cast<UButton>(Menu->WidgetTree->FindWidget(Name));
        if (!TestNotNull(Name, Button)) return false;
        TestTrue(TEXT("Action is visible and enabled"), Button->IsVisible() && Button->GetIsEnabled());
        UWidget* Content = Button->GetContent();
        const bool bPlay = Button->GetFName() == FName(TEXT("BtnStart"));
        if (bPlay)
        {
            auto* Layers = Cast<UOverlay>(Content);
            if (!TestNotNull(TEXT("Play has a layered background"), Layers)) return false;
            auto* Fill = Cast<UNativeWidgetHost>(Layers->GetChildAt(0));
            TestTrue(TEXT("Animated fill is behind the icon and does not take input"),
                Fill && Fill->GetVisibility() == ESlateVisibility::HitTestInvisible);
            Content = Layers->GetChildAt(1);
        }
        const auto* IconBox=Cast<USizeBox>(Content);
        const auto* Icon=IconBox?Cast<UImage>(IconBox->GetContent()):nullptr;
        TestTrue(TEXT("Menu actions contain a packaged image resource"),Icon&&Icon->GetBrush().GetResourceObject());
        const auto* Background=Button->GetStyle().Normal.GetResourceObject();
        TestTrue(TEXT("Menu action uses the Sci-Fi UI pack"),Background&&
            Background->GetPathName().StartsWith(TEXT("/Game/SciFiUIComponents/Textures/Button/")));
        TestFalse(TEXT("Icon action has a tooltip label"),Button->GetToolTipText().IsEmpty());
        TestTrue(TEXT("Icon action keeps its existing click route"),Button->OnClicked.IsBound());
        const auto* Slot=Cast<UCanvasPanelSlot>(Button->Slot);
        if(!TestNotNull(TEXT("Icon action has a menu layout slot"),Slot))return false;
        TestTrue(TEXT("Action is centered in the operations column"),
            FMath::IsNearlyEqual(Slot->GetPosition().X + Slot->GetSize().X * .5, 1492.0));
        if (bPlay) PlayBottom = Slot->GetPosition().Y + Slot->GetSize().Y;
        else TestTrue(TEXT("Exit is below Play with a separate hit area"), PlayBottom > 0. && Slot->GetPosition().Y > PlayBottom);
    }
    if (GUsingNullRHI) {
        auto VerifyAsset=[&](UButton* Button,const TCHAR* Path){
            auto* Size=Button?Cast<USizeBox>(Button->GetContent()):nullptr;
            auto* Icon=Size?Cast<UImage>(Size->GetContent()):nullptr;
            TestNotNull(TEXT("Standard icon widget exists"),Icon);
            if(Icon)TestTrue(TEXT("Standard arrow asset assigned"),Icon->GetBrush().GetResourceObject() && Icon->GetBrush().GetResourceObject()->GetPathName()==Path);
        };
        VerifyAsset(Setup->AcceptBtn,TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Arrow_R_256x256.T_Arrow_R_256x256"));
        VerifyAsset(Setup->CancelBtn,TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_OnOff_256x256.T_OnOff_256x256"));
        CheckLetters();
        AddWarning(TEXT("NullRHI: structural and asset assertions passed; pixel captures require an RHI-enabled run."));
        return true;
    }
    FlushAsyncLoading();FAssetCompilingManager::Get().FinishAllCompilation();
    if(GShaderCompilingManager)GShaderCompilingManager->FinishAllCompilation();IStreamingManager::Get().StreamAllResources(0);FlushRenderingCommands();
    const FString Dir=FPaths::ProjectSavedDir()/TEXT("Automation/FirstRunAndLogo");IFileManager::Get().MakeDirectory(*Dir,true);
    FWidgetRenderer Renderer(true,false);
    auto Capture=[&](TSharedRef<SWidget> Widget,const TCHAR* Name){Widget->SlatePrepass();Renderer.DrawWidget(Widget,FVector2D(1920,1080));FlushRenderingCommands();
        auto* Target=Renderer.DrawWidget(Widget,FVector2D(1920,1080));FlushRenderingCommands();TArray<FColor> Pixels;FReadSurfaceDataFlags Flags(RCM_UNorm);Flags.SetLinearToGamma(false);
        if(!Target || !Target->GameThread_GetRenderTargetResource()) {AddError(TEXT("UI capture target unavailable"));return Pixels;}
        if(!Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels,Flags)){AddError(TEXT("UI capture readback failed"));return Pixels;}
        TArray64<uint8> PNG;FImageUtils::PNGCompressImageArray(1920,1080,Pixels,PNG);
        TestTrue(TEXT("UI verification capture saved"),FFileHelper::SaveArrayToFile(PNG,*FPaths::Combine(Dir,FString(Name)+TEXT(".png")))); return Pixels;};
    Capture(SetupSlate,TEXT("FirstRun"));Capture(MenuSlate,TEXT("MainMenu"));
    TestTrue(TEXT("The header spans the full application width"),
        ApplicationHeader->GetCachedGeometry().GetLocalSize().X > 0.0 &&
        FMath::IsNearlyEqual(ApplicationHeader->GetCachedGeometry().GetLocalSize().X,
            Frame->GetCachedGeometry().GetLocalSize().X));
    AddInfo(FString::Printf(TEXT("Circular logo geometry %s at %s, opacity %.3f brush tint %s"),*Logo->GetCachedGeometry().GetLocalSize().ToString(),*Logo->GetCachedGeometry().GetAbsolutePosition().ToString(),Logo->GetRenderOpacity(),*Logo->GetBrush().TintColor.GetSpecifiedColor().ToString()));
    TestTrue(TEXT("Circular logo has visible layout area"),Logo->GetCachedGeometry().GetLocalSize().X>100 && Logo->GetCachedGeometry().GetLocalSize().Y>100);
    Capture(Logo->TakeWidget(),TEXT("LogoOnly"));
    auto* AcceptIcon=Cast<UImage>(CastChecked<USizeBox>(Setup->AcceptBtn->GetContent())->GetContent());
    AddInfo(FString::Printf(TEXT("First-run accept icon geometry %s, opacity %.3f"),*AcceptIcon->GetCachedGeometry().GetLocalSize().ToString(),AcceptIcon->GetRenderOpacity()));
    TestTrue(TEXT("Accept icon is laid out visibly"),AcceptIcon->GetCachedGeometry().GetLocalSize().X>=20);
    auto VerifyIcon=[&](UButton* Button,const TCHAR* Name,const TCHAR* Path){
        auto* Icon=CastChecked<UImage>(CastChecked<USizeBox>(Button->GetContent())->GetContent());
        TestEqual(TEXT("Standard arrow texture assigned"),Icon->GetBrush().GetResourceObject()->GetPathName(),FString(Path));
        const auto Pixels=Capture(Icon->TakeWidget(),Name);
        int32 WhitePixels=0,TransparentPixels=0;
        for(const FColor& Pixel:Pixels){if(Pixel.A>128 && Pixel.R>200 && Pixel.G>200 && Pixel.B>200)++WhitePixels;if(Pixel.A==0)++TransparentPixels;}
        TestTrue(TEXT("White arrow renders actual visible pixels"),WhitePixels>100);
        TestTrue(TEXT("Arrow background remains transparent"),TransparentPixels>100);
    };
    VerifyIcon(Setup->AcceptBtn,TEXT("AcceptIconOnly"),TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Arrow_R_256x256.T_Arrow_R_256x256"));
    VerifyIcon(Setup->CancelBtn,TEXT("CancelIconOnly"),TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_OnOff_256x256.T_OnOff_256x256"));
    CheckLetters();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCampaignTimeFormatTest,"Starshatter.CampaignUI.StandardMissionTimes",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FCampaignTimeFormatTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("An unscheduled mission has zero start offset"), UFormattingUtils::ParseStarshatterTime(FString()), 0);
    TestEqual(TEXT("33 legacy elapsed hours retain the same mission time"),UFormattingUtils::ParseStarshatterTime(TEXT("33:00:00")),UFormattingUtils::ParseStarshatterTime(TEXT("02/09:00:00")));
    TArray<FString> Files;IFileManager::Get().FindFilesRecursive(Files,*(FPaths::ProjectContentDir()/TEXT("GameData/Campaigns")),TEXT("*.json"),true,false);
    const FRegexPattern TimeField(TEXT("\"(?:start|startTime|startAfter)\"\\s*:\\s*\"([^\"]+)\""));
    const FRegexPattern Standard(TEXT("^[0-9]{2}/(?:[01][0-9]|2[0-3]):[0-5][0-9]:[0-5][0-9]$"));int32 Count=0;
    for(const FString& File:Files){FString Source;FFileHelper::LoadFileToString(Source,*File);FRegexMatcher M(TimeField,Source);
        while(M.FindNext()){const FString Value=M.GetCaptureGroup(1);FRegexMatcher Check(Standard,Value);
            TestTrue(*FString::Printf(TEXT("Standard time in %s: %s"),*File,*Value),Check.FindNext());++Count;}}
    TestTrue(TEXT("Campaign mission timestamp inventory is nonempty"),Count>100);
    AddInfo(FString::Printf(TEXT("Validated %d campaign timestamps in %d definition files"),Count,Files.Num()));return true;
}
#endif
