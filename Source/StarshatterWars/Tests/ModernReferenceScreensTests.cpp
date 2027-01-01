#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ScopedTestWorldContext.h"
#include "PlayerDlg.h"
#include "TacRefDlg.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/ComboBoxString.h"
#include "Components/TextBlock.h"
#include "Components/RichTextBlock.h"
#include "Components/EditableTextBox.h"
#include "Components/VerticalBox.h"
#include "Slate/WidgetRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Misc/ScopeExit.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "ImageUtils.h"
#include "RenderingThread.h"
#include "DynamicRHI.h"
#include "AssetCompilingManager.h"
#include "ShaderCompiler.h"
#include "ContentStreaming.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGazetteerJsonTest, "Starshatter.Gazetteer.JsonLore",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGazetteerJsonTest::RunTest(const FString&)
{
    TArray<FString> Titles;
    TMap<FString, FString> Entries;
    TMap<FString,TArray<FString>> Images;
    TMap<FString,int32> Cells;
    UTacRefDlg::LoadGazetteer(Titles, Entries, &Images, &Cells);
    TestEqual(TEXT("Nine individual portraits"),Cells.Num(),9);
    for (const auto& Title : Titles)
    {
        if (Title.StartsWith(TEXT("Figure ")) || Title.StartsWith(TEXT("Major Figures")))
            TestTrue(Title, Images.Contains(Title) && !Images[Title].IsEmpty());
    }
    for (const auto& Pair : Images)
        for (const auto& Path : Pair.Value) TestNotNull(*Path,LoadObject<UTexture2D>(nullptr,*Path));
    if (!TestEqual(TEXT("All lore entries load"), Titles.Num(), 60)) return false;
    TestEqual(TEXT("Every title has a unique entry"), Entries.Num(), Titles.Num());
    TestEqual(TEXT("Field guide remains first"), Titles[0], FString(TEXT("Field Guide — The Blue Drift")));
    TestTrue(TEXT("Rich text survives JSON ingestion"), Entries.FindChecked(Titles[0]).Contains(TEXT("<HUD_Muted>FORCE:INTEL")));
    TestTrue(TEXT("Lore paragraph breaks survive JSON ingestion"), Entries.FindChecked(Titles[0]).Contains(TEXT("\n\n")));
    const FString Vesta(TEXT("World — Vesta (Silessia)"));
    TestTrue(TEXT("Vesta is still in the catalogue"), Entries.Contains(Vesta));
    TestEqual(TEXT("World links still identify the same star system"),
        UTacRefDlg::GetGazetteerSystemName(Vesta), FString(TEXT("Silessia")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModernReferenceScreensTest,"Starshatter.Menu.LogbookAndTacticalReference",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FModernReferenceScreensTest::RunTest(const FString& Parameters)
{
    auto* World=UWorld::CreateWorld(EWorldType::EditorPreview,false);
    FScopedSSWTestWorldContext TestWorldContext1(World);World->SetGameInstance(NewObject<UGameInstance>());
    ON_SCOPE_EXIT {World->DestroyWorld(false);};
    auto* PlayerClass=LoadClass<UPlayerDlg>(nullptr,TEXT("/Game/Screens/Player/WBP_PlayerLogbook.WBP_PlayerLogbook_C"));
    auto* ReferenceClass=LoadClass<UTacRefDlg>(nullptr,TEXT("/Game/Screens/TacRef/WBP_TacRefScreen.WBP_TacRefScreen_C"));
    if(!TestNotNull(TEXT("Original logbook Blueprint loads"),PlayerClass) || !TestNotNull(TEXT("Original reference Blueprint loads"),ReferenceClass)) return false;
    auto* Player=NewObject<UPlayerDlg>(World,PlayerClass);Player->Initialize();
    auto PlayerSlate=Player->TakeWidget();
    TestNotNull(TEXT("Logbook modern shell built"),Player->ModernShell.Get());
    TestTrue(TEXT("Modern root retained by widget tree"),Player->WidgetTree->RootWidget==Player->ModernShell);
    TestNotNull(TEXT("Profile name editor retained"),Player->edt_name.Get());
    TestNotNull(TEXT("Callsign editor retained"),Player->edt_callsign.Get());
    TestTrue(TEXT("New pilots have a visible Awareness score of zero"), Player->AwarenessValue &&
        Player->AwarenessValue->GetText().EqualTo(FText::AsNumber(0)));
    TestEqual(TEXT("All ten chat macro editors retained"),Player->MacroEdits.Num(),10);
    TestEqual(TEXT("Sixteen medal slots retained"),Player->MedalImages.Num(),16);
    auto* PlayerRoot=Player->ModernShell.Get();Player->BuildModernShell();
    TestTrue(TEXT("Repeated layout build does not duplicate logbook"),Player->ModernShell==PlayerRoot);
    Player->edt_name->SetText(FText::FromString(TEXT("TEST PILOT")));
    Player->edt_callsign->SetText(FText::FromString(TEXT("VANGUARD")));
    Player->txt_missions->SetText(FText::FromString(TEXT("12")));

    auto* Reference=NewObject<UTacRefDlg>(World,ReferenceClass);Reference->Initialize();
    auto* Combo=Reference->ShipCombo;auto* Table=Reference->ShipDesignTable.Get();auto* Fighter=Reference->FighterButton;
    auto ReferenceSlate=Reference->TakeWidget();
    TestNotNull(TEXT("Reference modern shell built"),Reference->ModernShell.Get());
    TestTrue(TEXT("Original selection combo reused"),Reference->ShipCombo==Combo);
    TestTrue(TEXT("Authored ship table retained"),Reference->ShipDesignTable==Table);
    TestTrue(TEXT("Original fighter button and delegates retained"),Reference->FighterButton==Fighter && Fighter->OnClicked.IsBound());
    TestNotNull(TEXT("Weapon artwork host available"),Reference->WeaponBeauty);
    if(!TestNotNull(TEXT("Repair manual panel created"),Reference->RepairManualPanel.Get()))return false;
    Reference->HandleRepairManualClicked();
    TestEqual(TEXT("Repair manual opens from the reference tab"),Reference->RepairManualPanel->GetVisibility(),ESlateVisibility::Visible);
    TestEqual(TEXT("Equipment browser hides while the manual is open"),Reference->EquipmentPanel->GetVisibility(),ESlateVisibility::Collapsed);
    Reference->HandleGazetteerClicked();
    TestEqual(TEXT("Gazetteer closes the repair manual"),Reference->RepairManualPanel->GetVisibility(),ESlateVisibility::Collapsed);
    TestEqual(TEXT("Gazetteer has three icon buttons"), Reference->GazetteerSectionButtons.Num(), 3);
    TestEqual(TEXT("Systems are selected first"), Reference->GazetteerSelector->GetSelectedOption(), FString(TEXT("System — Janus")));
    Reference->HandleGazetteerFactions();
    TestEqual(TEXT("Factions and field guide have their own list"), Reference->GazetteerSelector->GetOptionCount(), 21);
    TestTrue(TEXT("Lore without a system hides the map"), Reference->GazetteerMapColumn->GetVisibility() == ESlateVisibility::Collapsed);
    Reference->HandleGazetteerFigures();
    TestEqual(TEXT("Figures have their own list"), Reference->GazetteerSelector->GetOptionCount(), 11);
    Reference->SetGazetteerVisible(false);
    Reference->ActiveCategory=EShipCategory::CapitalShip;
    Reference->bPopulatingReference=true;Reference->PopulateShipDropdown();Reference->bPopulatingReference=false;
    TestEqual(TEXT("Filtered row IDs match dropdown options"),Reference->ShipRowNames.Num(),Reference->ShipCombo->GetOptionCount());
    TestTrue(TEXT("Public capital ship rows available"),Reference->ShipRowNames.Num()>0);
    if(Reference->ShipRowNames.Num()>0)
        if(const auto* Row=Table->FindRow<FShipDesign>(Reference->ShipRowNames[0],TEXT("ModernReference")))
        {
            FString Caption,Stats,Description;Reference->BuildShipTexts(*Row,Caption,Stats,Description);
            Reference->TxtDisplayName->SetText(FText::FromString(Caption));Reference->TxtCaption->SetText(FText::FromString(Caption));
            Reference->TxtStats->SetText(FText::FromString(Stats));Reference->TxtDescription->SetText(FText::FromString(Description));
        }
    auto* ReferenceRoot=Reference->ModernShell.Get();Reference->BuildModernShell();TestTrue(TEXT("Reference layout rebuild is idempotent"),Reference->ModernShell==ReferenceRoot);

    FString CaptureDir;
    if(!GUsingNullRHI && FParse::Value(FCommandLine::Get(),TEXT("ReferenceCaptureDir="),CaptureDir))
    {
        IFileManager::Get().MakeDirectory(*CaptureDir,true);FlushAsyncLoading();FAssetCompilingManager::Get().FinishAllCompilation();
        if(GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();IStreamingManager::Get().StreamAllResources(0);FlushRenderingCommands();
        FWidgetRenderer Renderer(true,false);
        auto Capture=[&](TSharedRef<SWidget> Widget,const TCHAR* Name)
        {
            Widget->SlatePrepass();Renderer.DrawWidget(Widget,FVector2D(1920,1080));FlushRenderingCommands();
            if(GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();FlushRenderingCommands();
            auto* Target=Renderer.DrawWidget(Widget,FVector2D(1920,1080));FlushRenderingCommands();
            TArray<FColor> Pixels;FReadSurfaceDataFlags Flags(RCM_UNorm);Flags.SetLinearToGamma(false);Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels,Flags);
            TArray64<uint8> PNG;FImageUtils::PNGCompressImageArray(1920,1080,Pixels,PNG);
            TestTrue(TEXT("Screen image saved"),FFileHelper::SaveArrayToFile(PNG,*FPaths::Combine(CaptureDir,FString(Name)+TEXT(".png"))));
        };
        Capture(PlayerSlate,TEXT("PlayerLogbook"));Capture(ReferenceSlate,TEXT("TacticalReference"));
    }
    Reference->HandleWeaponModeClicked();TestEqual(TEXT("Weapon mode still selects weapon browser"),Reference->Mode,1);
    TestFalse(TEXT("Empire filter disabled for weapons"),Reference->EmpireCombo->GetIsEnabled());
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && !WITH_EDITOR && !UE_SERVER
#include "Misc/AutomationTest.h"
#include "TacRefDlg.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Components/RichTextBlock.h"
#include "Components/ScrollBox.h"
#include "Components/ComboBoxString.h"
#include "Slate/WidgetRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "RenderingThread.h"
#include "StarshatterEnvironmentSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRegionalSurveyViewerTest,"Starshatter.Menu.PlanetarySurvey",
    EAutomationTestFlags::ClientContext|EAutomationTestFlags::EngineFilter)
bool FRegionalSurveyViewerTest::RunTest(const FString&)
{
    FString Output;
    if (!FParse::Value(FCommandLine::Get(),TEXT("ReferenceCaptureDir="),Output)) return true;
    UWorld* World=nullptr;
    for (const auto& Context:GEngine->GetWorldContexts())
        if (Context.WorldType==EWorldType::Game && Context.World()) World=Context.World();
    if (!World || !World->GetGameInstance()) { AddError(TEXT("No game world")); return false; }
    auto* Environment=World->GetGameInstance()->GetSubsystem<UStarshatterEnvironmentSubsystem>();
    if (!Environment) return false;
    if (!Environment->FindGalaxyByName(TEXT("Janus"))) Environment->LoadGalaxyMap();
    auto* Class=LoadClass<UTacRefDlg>(nullptr,TEXT("/Game/Screens/TacRef/WBP_TacRefScreen.WBP_TacRefScreen_C"));
    if (!Class) return false;
    auto* Ref=CreateWidget<UTacRefDlg>(World,Class);
    if (!Ref) return false;
    auto Widget=Ref->TakeWidget();
    Ref->HandleGazetteerClicked();
    if (!Ref->GazetteerText || !Ref->GazetteerSelector || !Ref->GazetteerScroll) return false;
    const auto Text=Ref->GazetteerText->GetText().ToString();
    TestTrue(TEXT("Selected Janus"),Ref->GazetteerSelector->GetSelectedOption().Contains(TEXT("Janus")));
    TestTrue(TEXT("Janek pressure"),Text.Contains(TEXT("Janek")) && Text.Contains(TEXT("988.5 hPa")));
    TestTrue(TEXT("Local climate"),Text.Contains(TEXT("% RH")) && Text.Contains(TEXT("Solar day")));
    TestTrue(TEXT("Orbital calendar"),Text.Contains(TEXT(" M")) && Text.Contains(TEXT(" D")));
    FFileHelper::SaveStringToFile(Text,*FPaths::Combine(Output,TEXT("Survey.txt")));
    FWidgetRenderer Renderer(true,false);
    for (int32 Pass=0;Pass<5;++Pass)
    {
        if (Pass>=3)
        {
            const FString Name=Pass==3 ? TEXT("Marak") : TEXT("Jarnell");
            for (int32 i=0;i<Ref->GazetteerSelector->GetOptionCount();++i)
                if (UTacRefDlg::GetGazetteerSystemName(Ref->GazetteerSelector->GetOptionAtIndex(i))==Name)
                {
                    Ref->GazetteerSelector->SetSelectedIndex(i);
                    break;
                }
            const FString Page=Ref->GazetteerText->GetText().ToString();
            TestTrue(TEXT("Correct system"),Page.Contains(Name) && Page.Contains(TEXT("Solar day")));
            FFileHelper::SaveStringToFile(Page,*FPaths::Combine(Output,Name+TEXT(".txt")));
            Ref->GazetteerScroll->SetScrollOffset(160.f);
        }
        if (Pass==1) Ref->GazetteerScroll->SetScrollOffset(280.f);
        if (Pass==2) Ref->GazetteerScroll->ScrollToEnd();
        Widget->SlatePrepass();
        Renderer.DrawWidget(Widget,FVector2D(1920,1080));
        FlushRenderingCommands();
        auto* Target=Renderer.DrawWidget(Widget,FVector2D(1920,1080));
        FlushRenderingCommands();
        if (!Target) return false;
        TArray<FColor> Pixels;
        FReadSurfaceDataFlags Flags(RCM_UNorm);
        Flags.SetLinearToGamma(false);
        if (!Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels,Flags)) return false;
        TArray64<uint8> PNG;
        FImageUtils::PNGCompressImageArray(1920,1080,Pixels,PNG);
        TestTrue(TEXT("Viewer image saved"),FFileHelper::SaveArrayToFile(PNG,
            *FPaths::Combine(Output,FString::Printf(TEXT("Survey%d.png"),Pass))));
    }
    return true;
}
#endif
