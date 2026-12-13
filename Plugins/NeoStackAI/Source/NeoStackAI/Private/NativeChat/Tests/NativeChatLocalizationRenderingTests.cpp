// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatLocalization.h"
#include "NativeChat/NativeChatPreferencesSettings.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "NativeChat/NativeChatAccountSettings.h"
#include "NativeChat/NativeChatAgentSetupSettings.h"
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "NativeChat/NativeChatOnboarding.h"
#include "NativeChat/NativeChatPreview.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SToolTip.h"
#include "Internationalization/TextLocalizationManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ImageUtils.h"
#include "ImageCore.h"

namespace NeoStackNativeChat
{
namespace
{
const TCHAR* Surfaces[] = {TEXT("Preferences"), TEXT("Account"), TEXT("Connections"), TEXT("Agents"), TEXT("Onboarding"), TEXT("Chat")};
FString LongestCulture()
{
    FString Result = TEXT("en"); int64 Longest = 0;
    for (const auto& Culture : ReleasedCultures())
    {
        FTextLocalizationResource Resource;
        if (!Resource.LoadFromFile(NativeLocalizationPath() / Culture / TEXT("NeoStackAI.locres"), 0)) continue;
        int64 Length = 0;
        for (const auto& Entry : Resource.Entries) Length += Entry.Value.LocalizedString->Len();
        if (Length > Longest) { Longest = Length; Result = Culture; }
    }
    return Result;
}
class FLocalizationRender final : public IAutomationLatentCommand
{
public:
    FLocalizationRender(FAutomationTestBase* InTest, FString InCulture, int32 InSurface, float InWidth, float InScale)
        : Test(InTest), Culture(MoveTemp(InCulture)), Surface(InSurface), Width(InWidth), Scale(InScale)
    {
        Previous = GetNativeLanguageOverride();
        PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
        FText Error;
        if (!ApplyNativeLanguage(Culture, Error)) { Test->AddError(Error.ToString()); bFailed = true; return; }
        Catalog.LoadFromFile(NativeLocalizationPath() / Culture / TEXT("NeoStackAI.locres"), 0);
        FTextLocalizationManager::Get().WaitForAsyncTasks();
        FParse::Value(FCommandLine::Get(), TEXT("NativeLocalizationEvidence="), Output);
        if (Output.IsEmpty()) Output = FPaths::ProjectSavedDir() / TEXT("Automation/NativeLocalization");
        const FString Owned = Output / FGuid::NewGuid().ToString(EGuidFormats::Digits);
        switch (Surface)
        {
        case 0:
            Writes = FNativePreferenceWrites::Create({Owned / TEXT("native.ini"), Owned / TEXT("report.ini"), TEXT("fixture")}, {});
            Page = BuildNativePreferencesSettingsForTest(Writes.ToSharedRef(), Owned / TEXT("native.ini")); break;
        case 1: Page = BuildNativeAccountSettings(); break;
        case 2:
        {
            Jobs.Start(1, 4);
            FNativeClientConnectionsFixture Fixture; Fixture.Jobs = &Jobs;
            Fixture.Input.Key.Environment = NeoStackClientReadiness::EEnvironment::Windows;
            Fixture.Input.Key.CanonicalProject = TEXT("C:/NativeLocalizationFixture");
            Fixture.FileExists = [](const FString&) { return false; };
            Page = BuildNativeClientConnectionsForTest(MoveTemp(Fixture)); break;
        }
        case 3:
        {
            FNativeAgentSetupSnapshot Agent;
            Agent.Id = Agent.AgentName = Agent.RegistryId = TEXT("claude-acp"); Agent.Name = TEXT("Claude");
            Agent.bEnabled = true;
            Page = BuildNativeAgentSetupSettingsForTest({Agent}); break;
        }
        case 4:
        {
            NeoStackClientReadiness::FKey Key;
            Key.Environment = NeoStackClientReadiness::EEnvironment::Windows;
            Key.CanonicalProject = TEXT("C:/NativeLocalizationFixture");
            Journey = CreateNativeOnboardingJourney(Key);
            FNativeOnboardingActions Actions;
            Actions.ContentWidth = Width;
            Actions.InstallationsForTest.Emplace(); Actions.VerificationForTest.Emplace();
            Page = BuildNativeOnboarding(Journey.ToSharedRef(), MoveTemp(Actions)); break;
        }
        default: Page = CreateDemoForTest(); break;
        }
        Root = SNew(SDPIScaler).DPIScale(Scale)[Page.ToSharedRef()];
        Window = SNew(SWindow).Title(FText::AsCultureInvariant(TEXT("Native localization acceptance")))
            .ClientSize(FVector2D(Width * Scale, 900 * Scale)).MinWidth(200).MinHeight(200)[Root.ToSharedRef()];
        FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
        Changed = FPlatformTime::Seconds();
    }
    ~FLocalizationRender() override { Cleanup(); }
    bool Update() override
    {
        if (bFailed) return true;
        const double Now = FPlatformTime::Seconds();
        if (Now - Started > 20) { Test->AddError(TEXT("Localization layout did not settle")); return true; }
        if (Now - Changed < .2) return false;
        const auto Size = Page->GetCachedGeometry().GetLocalSize();
        if (FMath::Abs(Size.X - Width) > 1.f)
        {
            if (++Adjustments > 3) { Test->AddError(TEXT("Requested logical width was not allocated")); return true; }
            Window->Resize(Window->GetClientSizeInScreen() + FVector2D((Width - Size.X) * Scale * Window->GetDPIScaleFactor(), 0));
            Changed = Now; return false;
        }
        int32 Count = 0; Inspect(Page.ToSharedRef(), Count);
        Test->TestTrue(TEXT("Actual localized text blocks were inspected"), Count > 0);
        TArray<FColor> Pixels; FIntVector CaptureSize;
        if (Test->TestTrue(TEXT("Real GPU screenshot"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, CaptureSize) && CaptureSize.X > 0 && CaptureSize.Y > 0 && Pixels.Num() > 0))
        {
            const FString Path = Output / FString::Printf(TEXT("%s-%s-%d-%d.png"), *Culture, Surfaces[Surface], static_cast<int32>(Width), static_cast<int32>(Scale * 100));
            IFileManager::Get().MakeDirectory(*Output, true);
            Test->TestTrue(TEXT("Screenshot saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), CaptureSize.X, CaptureSize.Y)));
        }
        Test->AddInfo(FString::Printf(TEXT("Culture=%s Surface=%s Width=%.0f Scale=%.2f TextBlocks=%d Adapter=%s"), *Culture, Surfaces[Surface], Width, Scale, Count, *GRHIAdapterName));
        return true;
    }
private:
    bool IsCatalogText(const FText& Value) const
    {
        const auto Namespace = FTextInspector::GetNamespace(Value);
        const auto Key = FTextInspector::GetKey(Value);
        return Namespace && Key && Catalog.Entries.Contains(FTextId(**Namespace, **Key));
    }
    void Inspect(const TSharedRef<SWidget>& Widget, int32& Count)
    {
        if (!Widget->GetVisibility().IsVisible()) return;
        if (Widget->GetType() == FName("STextBlock"))
        {
            const auto Text = StaticCastSharedRef<STextBlock>(Widget);
            // User text, identifiers and engine-owned labels are outside this catalog.
            bool bOwned = IsCatalogText(Text->GetText());
            TArray<FHistoricTextFormatData> Formats;
            FTextInspector::GetHistoricFormatData(Text->GetText(), Formats);
            for (const auto& Format : Formats) bOwned |= IsCatalogText(Format.SourceFmt.GetSourceText());
            if (bOwned)
            {
                const auto Actual = Text->GetCachedGeometry().GetLocalSize();
                const auto Desired = Text->GetDesiredSize();
                if (Actual.X > 0 && Actual.Y > 0)
                {
                    ++Count;
                    // The compact status strip deliberately ellipsizes, with
                    // its complete live FText also exposed as the tooltip.
                    const bool bStatusStrip = Text->GetTag() == FName("NativeChat.Status");
                    if (bStatusStrip)
                    {
                        const auto Tip = Text->GetToolTip();
                        if (Tip && Tip->AsWidget()->GetType() == FName("SToolTip"))
                            Test->TestEqual(TEXT("Ellipsized status retains the complete localized tooltip"),
                                StaticCastSharedRef<SToolTip>(Tip->AsWidget())->GetTextTooltip().ToString(), Text->GetText().ToString());
                        else Test->AddError(TEXT("Compact status has no complete text tooltip"));
                    }
                    if ((!bStatusStrip && Desired.X > Actual.X + 1.5f) || Desired.Y > Actual.Y + 1.5f)
                        Test->AddError(FString::Printf(TEXT("Clipped text '%s': desired %.1fx%.1f, allotted %.1fx%.1f"), *Text->GetText().ToString(), Desired.X, Desired.Y, Actual.X, Actual.Y));
                }
            }
        }
        for (int32 I = 0; I < Widget->GetChildren()->Num(); ++I) Inspect(Widget->GetChildren()->GetChildAt(I), Count);
    }
    void Cleanup()
    {
        if (Window) Window->SetContent(SNullWidget::NullWidget);
        if (Page)
        {
            switch (Surface)
            {
            case 0: ShutdownNativePreferencesSettings(Page.ToSharedRef()); break;
            case 2: ShutdownNativeClientConnectionsForTest(Page.ToSharedRef()); break;
            case 3: ShutdownNativeAgentSetupForTest(Page.ToSharedRef()); break;
            case 4: ShutdownNativeOnboarding(Page.ToSharedRef()); break;
            case 5: ShutdownForTest(Page.ToSharedRef()); break;
            }
        }
        Root.Reset(); Page.Reset(); Journey.Reset();
        if (Writes) Writes->Shutdown(); Writes.Reset(); Jobs.Shutdown();
        if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); Window.Reset();
        FText Error; ApplyNativeLanguage(Previous, Error);
        if (const auto Focus = PreviousFocus.Pin())
            if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
    }
    FAutomationTestBase* Test;
    FString Culture, Previous, Output;
    int32 Surface, Adjustments = 0;
    float Width, Scale;
    double Started = FPlatformTime::Seconds(), Changed = 0;
    bool bFailed = false;
    TSharedPtr<SWindow> Window;
    TSharedPtr<SDPIScaler> Root;
    TSharedPtr<SWidget> Page;
    TWeakPtr<SWidget> PreviousFocus;
    TSharedPtr<FNativePreferenceWrites> Writes;
    TSharedPtr<FNativeOnboardingJourney> Journey;
    FNativeChatBackgroundJobs Jobs;
    FTextLocalizationResource Catalog;
};
}
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNativeLocalizationRenderingTest, "NeoStack.NativeChat.Localization.Rendering",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
void FNativeLocalizationRenderingTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
    for (const FString Culture : {FString(TEXT("en")), FString(TEXT("ja")), FString(TEXT("longest"))})
        for (int32 Surface = 0; Surface < UE_ARRAY_COUNT(Surfaces); ++Surface)
            for (int32 Width : {320, 1024})
                for (int32 Scale : {100, 125})
                {
                    Names.Add(FString::Printf(TEXT("%s.%s.%d.%d"), *Culture, Surfaces[Surface], Width, Scale));
                    Commands.Add(FString::Printf(TEXT("%s|%d|%d|%d"), *Culture, Surface, Width, Scale));
                }
    // Verify Chinese and Korean glyph fallback with an English editor culture.
    for (const FString Culture : {FString(TEXT("zh-Hans")), FString(TEXT("ko"))})
        for (int32 Surface : {0, 4})
        {
            Names.Add(FString::Printf(TEXT("%s.%s.320.125"), *Culture, Surfaces[Surface]));
            Commands.Add(FString::Printf(TEXT("%s|%d|320|125"), *Culture, Surface));
        }
}
bool FNativeLocalizationRenderingTest::RunTest(const FString& Parameters)
{
    if (!RequireNativeChatRendering(*this)) return false;
    TArray<FString> Parts; Parameters.ParseIntoArray(Parts, TEXT("|"));
    if (Parts.Num() != 4) { AddError(TEXT("Invalid localization rendering case")); return false; }
    const FString Culture = Parts[0] == TEXT("longest") ? LongestCulture() : Parts[0];
    if (Parts[0] == TEXT("longest") && ReleasedCultures().IsEmpty()) { AddError(TEXT("No translated culture has been released")); return false; }
    ADD_LATENT_AUTOMATION_COMMAND(FLocalizationRender(this, Culture, FCString::Atoi(*Parts[1]), FCString::Atof(*Parts[2]), FCString::Atof(*Parts[3]) / 100.f));
    return true;
}
}
#endif
