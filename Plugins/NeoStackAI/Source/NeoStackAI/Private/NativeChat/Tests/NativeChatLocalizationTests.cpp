// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatLocalization.h"
#include "NativeChat/NativeChatAccountSettings.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "NativeChat/NativeChatStudioModel.h"
#include "NativeChat/NativeChatSourceControl.h"
#include "NativeChat/NativeChatToolNavigation.h"
#include "NativeChat/NativeChatForms.h"
#include "NativeChat/NativeChatProviderSettings.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Culture.h"
#include "Internationalization/TextLocalizationManager.h"
#include "Internationalization/TextLocalizationResource.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Internationalization/Regex.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeLocalizationLiteralTest,
    "NeoStack.NativeChat.Localization.NoRawLiterals",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeLocalizationLiteralTest::RunTest(const FString&)
{
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
    if (!TestTrue(TEXT("Plugin source directory is available"), Plugin.IsValid())) return false;
    const FString Private = Plugin->GetBaseDir() / TEXT("Source/NeoStackAI/Private");
    TArray<FString> Files;
    for (const TCHAR* Folder : {TEXT("NativeChat"), TEXT("Notifications")})
        for (const TCHAR* Pattern : {TEXT("*.cpp"), TEXT("*.h")})
            IFileManager::Get().FindFilesRecursive(Files, *(Private / Folder), Pattern, true, false);
    Files.Add(Private / TEXT("NeoStackAIModule.cpp"));
    Files.Add(Private / TEXT("AIDetailPanelExtension.cpp"));
    Files.Add(Private / TEXT("AgentRuntime/CustomAgentDraftEditor.cpp"));
    Files.Add(Private / TEXT("AgentRuntime/ClientReadiness.cpp"));
    const FRegexPattern Pattern(TEXT("FText::FromString\\s*\\(\\s*TEXT\\s*\\(\\s*\"[^\"]*[A-Za-z][^\"]*\""));
    for (const auto& File : Files)
    {
        if (File.Contains(TEXT("/Tests/")) || File.Contains(TEXT("\\Tests\\"))) continue;
        FString Source;
        if (!TestTrue(TEXT("Read UI source: ") + File, FFileHelper::LoadFileToString(Source, *File))) continue;
        FRegexMatcher Match(Pattern, Source);
        if (Match.FindNext()) AddError(TEXT("Ungatherable UI literal: ") + File + TEXT(": ") + Match.GetCaptureGroup(0));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeReleasedCulturesTest,
    "NeoStack.NativeChat.Localization.ReleasedCulturesComplete",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeReleasedCulturesTest::RunTest(const FString&)
{
    FText Error;
    TestTrue(TEXT("Native catalog exists and is complete"), ValidateNativeCulture(TEXT("en"), Error));
    if (!Error.IsEmpty()) AddError(Error.ToString());
    TSet<FString> Seen;
    for (const auto& Culture : ReleasedCultures())
    {
        TestFalse(TEXT("Release list excludes duplicate cultures"), Seen.Contains(Culture)); Seen.Add(Culture);
        TestTrue(*Culture, ValidateNativeCulture(Culture, Error));
        if (!Error.IsEmpty()) AddError(Error.ToString());
    }
    return true;
}

class FOverrideRefreshCheck final : public IAutomationLatentCommand
{
public:
    explicit FOverrideRefreshCheck(FAutomationTestBase* InTest) : Test(InTest)
    {
        Previous = GetNativeLanguageOverride();
        Language = FInternationalization::Get().GetCurrentLanguage()->GetName();
        Locale = FInternationalization::Get().GetCurrentLocale()->GetName();
        Cultures.Add(TEXT("en")); Cultures.Append(ReleasedCultures());
    }
    ~FOverrideRefreshCheck() { FText Error; ApplyNativeLanguage(Previous, Error); }
    bool Update() override
    {
        auto& Manager = FTextLocalizationManager::Get();
        if (Index >= Cultures.Num()) return true;
        const auto& Culture = Cultures[Index];
        if (!bWaiting)
        {
            FText Error;
            if (!Test->TestTrue(TEXT("Apply override"), ApplyNativeLanguage(Culture, Error)))
            { Test->AddError(Error.ToString()); ++Index; return false; }
            Manager.RefreshResources(); Manager.WaitForAsyncTasks();
            bWaiting = true; Started = FPlatformTime::Seconds(); return false;
        }
        // Give UE's game-thread revision callback a real event-loop turn.
        if (FPlatformTime::Seconds() - Started < .1) return false;
        Test->TestEqual(TEXT("Editor language unchanged"), FInternationalization::Get().GetCurrentLanguage()->GetName(), Language);
        Test->TestEqual(TEXT("Editor locale unchanged"), FInternationalization::Get().GetCurrentLocale()->GetName(), Locale);
        FTextLocalizationResource Resource;
        Test->TestTrue(TEXT("Read expected catalog"), Resource.LoadFromFile(NativeLocalizationPath() / Culture / TEXT("NeoStackAI.locres"), 0));
        for (const auto& Pair : Resource.Entries)
        {
            const auto Display = Manager.FindDisplayString(Pair.Key.GetNamespace(), Pair.Key.GetKey());
            if (!Display || *Display != *Pair.Value.LocalizedString)
            { Test->AddError(TEXT("Live override lost after engine resource refresh: ") + Culture); break; }
        }
        FText Error;
        Test->TestFalse(TEXT("Reject unreleased culture"), ApplyNativeLanguage(TEXT("not-a-culture"), Error));
        Test->TestEqual(TEXT("Rejected choice preserves override"), GetNativeLanguageOverride(), Culture);
        ++Index; bWaiting = false; return false;
    }
private:
    FAutomationTestBase* Test;
    FString Previous, Language, Locale;
    TArray<FString> Cultures;
    int32 Index = 0;
    bool bWaiting = false;
    double Started = 0;
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeLanguageIsolationTest,
    "NeoStack.NativeChat.Localization.OverrideSurvivesRefresh",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeLanguageIsolationTest::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FOverrideRefreshCheck(this));
    return true;
}

// A synthetic translation exercises retained product FText without registering
// a culture in the language picker.
class FRetainedLocalizedFormatCheck final : public IAutomationLatentCommand
{
public:
    explicit FRetainedLocalizedFormatCheck(FAutomationTestBase* InTest) : Test(InTest)
    {
        Previous = GetNativeLanguageOverride();
        Language = FInternationalization::Get().GetCurrentLanguage()->GetName();
        Locale = FInternationalization::Get().GetCurrentLocale()->GetName();
    }
    ~FRetainedLocalizedFormatCheck() { FText Error; ApplyNativeLanguage(Previous, Error); }
    bool Update() override
    {
        if (!bPublished)
        {
            FText Error;
            if (!Test->TestTrue(TEXT("Prepare the complete native resource"), ApplyNativeLanguage(TEXT("en"), Error))) return true;
            Held = ParseNativeAccountSummary(TEXT("{\"usage\":{\"usedPercent\":42}}"));
            Test->TestEqual(TEXT("Retained value starts in English"), Held.Usage.ToString(), FString(TEXT("42% used")));
            FNativeStudioModel Model;
            FNativeStudioField Field; Field.Name = TEXT("prompt"); Field.Type = TEXT("string"); Field.bRequired = true;
            Model.Fields.Add(Field); TSharedPtr<FJsonObject> Input;
            Test->TestFalse(TEXT("Empty required Studio input produces owned validation copy"), BuildNativeStudioInput(Model, {}, Input, StudioError));
            SourceControl = DescribeNativeSourceControl({});
            Navigation = BuildNativeToolNavigation({}, 0).Notice;
            FPreparedNativeLanguage Prepared;
            if (!Test->TestTrue(TEXT("Prepare fixture resource"), PrepareNativeLanguage(TEXT("en"), Prepared, Error))) return true;
            FTextLocalizationResource Replacement;
            Replacement.AddEntry(TEXT("NeoStack.NativeChatAccountSettings"), TEXT("PercentUsed"),
                FString(TEXT("{Percent}% used")), FString(TEXT("{Percent}% 使用済み")), 0);
            Replacement.AddEntry(TEXT("NeoStack.NativeChatStudioModel"), TEXT("RequiredField"),
                FString(TEXT("{Field} is required.")), FString(TEXT("{Field}は必須です。")), 0);
            Replacement.AddEntry(TEXT("NeoStack.NativeChatSourceControl"), TEXT("Disabled"),
                FString(TEXT("Source control is not enabled in this editor.")), FString(TEXT("このエディターではソース管理が有効ではありません。")), 0);
            Replacement.AddEntry(TEXT("NeoStack.NativeChatToolNavigation"), TEXT("NavigationNotice1"),
                FString(TEXT("This recorded tool is no longer available.")), FString(TEXT("この記録済みツールは利用できなくなりました。")), 0);
            for (const auto& Pair : Replacement.Entries) Prepared.Resource.Entries.Add(Pair.Key, Pair.Value);
            PublishNativeLanguage(MoveTemp(Prepared));
            Test->TestEqual(TEXT("Already-created formatted FText changes live"), Held.Usage.ToString(), FString(TEXT("42% 使用済み")));
            CheckRetainedModels();
            auto& Manager = FTextLocalizationManager::Get(); Manager.RefreshResources(); Manager.WaitForAsyncTasks();
            Started = FPlatformTime::Seconds(); bPublished = true; return false;
        }
        if (FPlatformTime::Seconds() - Started < .1) return false;
        Test->TestEqual(TEXT("Retained translated format survives asynchronous editor reload"), Held.Usage.ToString(), FString(TEXT("42% 使用済み")));
        CheckRetainedModels();
        Test->TestEqual(TEXT("Editor language stays unchanged"), FInternationalization::Get().GetCurrentLanguage()->GetName(), Language);
        Test->TestEqual(TEXT("Editor locale stays unchanged"), FInternationalization::Get().GetCurrentLocale()->GetName(), Locale);
        return true;
    }
private:
    void CheckRetainedModels()
    {
        Test->TestEqual(TEXT("Studio validation preserves live format identity and original field data"), StudioError.ToString(), FString(TEXT("promptは必須です。")));
        Test->TestEqual(TEXT("Source-control status changes without another provider read"), SourceControl.ToString(), FString(TEXT("このエディターではソース管理が有効ではありません。")));
        Test->TestEqual(TEXT("Retained tool-navigation refusal changes live"), Navigation.ToString(), FString(TEXT("この記録済みツールは利用できなくなりました。")));
    }
    FAutomationTestBase* Test;
    FNativeAccountSummary Held;
    FText StudioError, SourceControl, Navigation;
    FString Previous, Language, Locale;
    double Started = 0;
    bool bPublished = false;
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRetainedLocalizationTest,
    "NeoStack.NativeChat.Localization.LiveFormattedText",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRetainedLocalizationTest::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FRetainedLocalizedFormatCheck(this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeLanguagePersistenceTest,
    "NeoStack.NativeChat.Localization.CheckedPersistence",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeLanguagePersistenceTest::RunTest(const FString&)
{
    const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeLocalization") / (FGuid::NewGuid().ToString() + TEXT(".ini"));
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    FConfigFile Before; Before.SetString(TEXT("Other"), TEXT("Keep"), TEXT("value")); Before.Write(Path);
    FText Error;
    const FString Previous = GetNativeLanguageOverride();
    TestTrue(TEXT("Save isolated English preference"), WriteNativeLanguagePreference(TEXT("en"), Error, Path));
    FConfigFile After; After.Read(Path); FString Value;
    TestTrue(TEXT("Language saved"), After.GetString(TEXT("NeoStack.NativeChat"), TEXT("Language"), Value));
    TestEqual(TEXT("English value"), Value, FString(TEXT("en")));
    After.GetString(TEXT("Other"), TEXT("Keep"), Value); TestEqual(TEXT("Unrelated section retained"), Value, FString(TEXT("value")));
    TestEqual(TEXT("Isolated save does not publish global state"), GetNativeLanguageOverride(), Previous);
    TestFalse(TEXT("Invalid choice rejected"), WriteNativeLanguagePreference(TEXT("not-a-culture"), Error, Path));
    TestTrue(TEXT("Save match-editor preference"), WriteNativeLanguagePreference(FString(), Error, Path));
    IFileManager::Get().Delete(*Path);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRetainedValidationLocalizationTest,
    "NeoStack.NativeChat.Localization.RetainedValidationErrors",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRetainedValidationLocalizationTest::RunTest(const FString&)
{
    const FString Previous = GetNativeLanguageOverride();
    const FString EditorLanguage = FInternationalization::Get().GetCurrentLanguage()->GetName();
    FText ChangeError;
    if (!TestTrue(TEXT("English baseline"), ApplyNativeLanguage(TEXT("en"), ChangeError))) return false;
    FText EndpointError, FormError;
    TestFalse(TEXT("Invalid endpoint is refused"), ValidateProviderEndpoint(TEXT("invalid"), false, EndpointError));
    const FFormModel Form;
    TestFalse(TEXT("Unsupported form is refused"), BuildFormContent(Form, MakeShared<FJsonObject>(), FormError));
    const FString EndpointEnglish = EndpointError.ToString(), FormEnglish = FormError.ToString();
    if (TestTrue(TEXT("Switch to released Japanese"), ApplyNativeLanguage(TEXT("ja"), ChangeError)))
    {
        TestNotEqual(TEXT("Existing endpoint error changes without resubmission"), EndpointError.ToString(), EndpointEnglish);
        TestNotEqual(TEXT("Existing form error changes without resubmission"), FormError.ToString(), FormEnglish);
        TestEqual(TEXT("Editor language is preserved"), FInternationalization::Get().GetCurrentLanguage()->GetName(), EditorLanguage);
        TestTrue(TEXT("Switch back to English"), ApplyNativeLanguage(TEXT("en"), ChangeError));
        TestEqual(TEXT("Endpoint error round-trips"), EndpointError.ToString(), EndpointEnglish);
        TestEqual(TEXT("Form error round-trips"), FormError.ToString(), FormEnglish);
    }
    TestTrue(TEXT("Restore language selection"), ApplyNativeLanguage(Previous, ChangeError));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSavedLanguageRecoveryTest,
    "NeoStack.NativeChat.Localization.SavedLanguageRecovery",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeSavedLanguageRecoveryTest::RunTest(const FString&)
{
    FConfigFile* Config = GConfig ? GConfig->FindConfigFile(GEditorPerProjectIni) : nullptr;
    if (!TestNotNull(TEXT("Editor preference cache is available"), Config)) return false;
    // Change only the in-memory cache and restore its full contents and dirty
    // state. The test must not write a language choice to the user's INI.
    const FConfigFile SavedConfig = *Config;
    const FString Previous = GetNativeLanguageOverride();
    const FString Language = FInternationalization::Get().GetCurrentLanguage()->GetName();
    const FString Locale = FInternationalization::Get().GetCurrentLocale()->GetName();
    ShutdownNativeLocalization();
    Config->SetString(TEXT("NeoStack.NativeChat"), TEXT("Language"), TEXT("not-a-culture"));
    AddExpectedError(TEXT("NeoStack language preference could not be loaded:"), EAutomationExpectedErrorFlags::Contains, 1);
    InitializeNativeLocalization();
    TestTrue(TEXT("Unavailable saved choice falls back to match-editor"), GetNativeLanguageOverride().IsEmpty());
    TestFalse(TEXT("Fallback has a visible explanation"), GetNativeLocalizationNotice().IsEmpty());
    TestEqual(TEXT("Recovery preserves editor language"), FInternationalization::Get().GetCurrentLanguage()->GetName(), Language);
    TestEqual(TEXT("Recovery preserves editor locale"), FInternationalization::Get().GetCurrentLocale()->GetName(), Locale);
    *Config = SavedConfig;
    ShutdownNativeLocalization();
    InitializeNativeLocalization();
    FText Error;
    TestTrue(TEXT("Restore the previous active selection"), ApplyNativeLanguage(Previous, Error));
    TestTrue(TEXT("Successful selection clears recovery notice"), GetNativeLocalizationNotice().IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeLanguageParentTest,
    "NeoStack.NativeChat.Localization.EditorCultureFallback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeLanguageParentTest::RunTest(const FString&)
{
    TestEqual(TEXT("Japanese regional culture uses released parent"), ResolveNativeLanguage(TEXT("ja-JP")), FString(TEXT("ja")));
    TestEqual(TEXT("French regional culture uses released parent"), ResolveNativeLanguage(TEXT("fr-CA")), FString(TEXT("fr")));
    TestEqual(TEXT("English regional culture uses native source"), ResolveNativeLanguage(TEXT("en-GB")), FString(TEXT("en")));
    TestEqual(TEXT("Unreleased editor language uses complete English"), ResolveNativeLanguage(TEXT("ar")), FString(TEXT("en")));
    return true;
}
}
#endif
