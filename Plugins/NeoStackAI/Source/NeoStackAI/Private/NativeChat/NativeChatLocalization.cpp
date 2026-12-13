// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatLocalization.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Culture.h"
#include "Internationalization/TextLocalizationManager.h"
#include "Internationalization/TextLocalizationResource.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeLocalization"
namespace NeoStackNativeChat
{
namespace
{
FString LocalizationOverride;
FString EffectiveCulture;
FString ObservedEditorLanguage;
FText InitializationNotice;
FTextLocalizationResource ActiveResource;
FDelegateHandle RevisionHandle;
bool bApplying = false;

bool Load(const FString& Culture, FTextLocalizationResource& Resource)
{
    return Resource.LoadFromFile(NativeLocalizationPath() / Culture / TEXT("NeoStackAI.locres"), 0);
}

FString MatchedCulture()
{
    return ResolveNativeLanguage(FInternationalization::Get().GetCurrentLanguage()->GetName());
}

void MaintainOverride()
{
    check(IsInGameThread());
    if (bApplying) return;
    const FString EditorLanguage = FInternationalization::Get().GetCurrentLanguage()->GetName();
    if (LocalizationOverride.IsEmpty() && EditorLanguage != ObservedEditorLanguage)
    {
        ObservedEditorLanguage = EditorLanguage;
        FPreparedNativeLanguage Prepared;
        FText Error;
        if (PrepareNativeLanguage(FString(), Prepared, Error))
        {
            EffectiveCulture = MoveTemp(Prepared.EffectiveCulture);
            ActiveResource = MoveTemp(Prepared.Resource);
        }
    }
    if (ActiveResource.IsEmpty()) return;
    auto& Manager = FTextLocalizationManager::Get();
    // UE refreshes all resources asynchronously using the editor's language.
    // Reapply only our catalog, and only if it actually changed. This handles
    // refresh/mount notifications without a ticker or a recursive revision loop.
    for (const auto& Pair : ActiveResource.Entries)
    {
        const auto Current = Manager.FindDisplayString(Pair.Key.GetNamespace(), Pair.Key.GetKey());
        if (!Current || *Current != *Pair.Value.LocalizedString)
        {
            TGuardValue<bool> Guard(bApplying, true);
            Manager.UpdateFromLocalizationResource(ActiveResource);
            return;
        }
    }
}
}

const TArray<FString>& ReleasedCultures()
{
    static const TArray<FString> Cultures = {
        TEXT("ja"), TEXT("zh-Hans"), TEXT("ko"), TEXT("de"),
        TEXT("fr"), TEXT("es"), TEXT("pt-BR")
    };
    return Cultures;
}
bool IsReleasedCulture(const FString& Culture)
{ return Culture.IsEmpty() || Culture == TEXT("en") || ReleasedCultures().Contains(Culture); }
FString ResolveNativeLanguage(const FString& EditorLanguage)
{
    for (const auto& Candidate : FInternationalization::Get().GetPrioritizedCultureNames(EditorLanguage))
        if (!Candidate.IsEmpty() && IsReleasedCulture(Candidate)) return Candidate;
    return TEXT("en");
}
FString NativeLocalizationPath()
{
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
    return Plugin ? Plugin->GetContentDir() / TEXT("Localization/NeoStackAI") : FString();
}
FString GetNativeLanguageOverride() { return LocalizationOverride; }
FText GetNativeLocalizationNotice() { return InitializationNotice; }
FText NativeLanguageDisplayName(const FString& Culture)
{
    if (Culture.IsEmpty()) return LOCTEXT("MatchEditor", "Match Unreal Editor");
    const auto Value = FInternationalization::Get().GetCulture(Culture);
    // Native names are culture metadata, not translatable UI copy.
    return FText::AsCultureInvariant(Value ? Value->GetNativeName() : Culture);
}
static bool ValidateNativeCultureResource(const FString& Culture, const FTextLocalizationResource& Translation, FText& Error)
{
    Error = FText();
    FTextLocalizationResource English;
    if (!Load(TEXT("en"), English) || English.IsEmpty() || Translation.IsEmpty())
    {
        Error = LOCTEXT("MissingCatalog", "Language files are missing. Repair the NeoStack installation and try again.");
        return false;
    }
    TArray<FString> UnchangedTerms;
    if (Culture != TEXT("en"))
    {
        FString Json;
        TSharedPtr<FJsonObject> Terms;
        if (FFileHelper::LoadFileToString(Json, *(NativeLocalizationPath() / TEXT("UnchangedTerms.json")))
            && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Terms) && Terms)
            Terms->TryGetStringArrayField(Culture, UnchangedTerms);
    }
    for (const auto& Pair : English.Entries)
    {
        const auto* Entry = Translation.Entries.Find(Pair.Key);
        if (!Entry || !Entry->LocalizedString || Entry->LocalizedString->IsEmpty()
            || Entry->SourceStringHash != Pair.Value.SourceStringHash)
        {
            Error = LOCTEXT("IncompleteCatalog", "This language is incomplete or out of date. The language was not changed.");
            return false;
        }
        const FString& Source = *Pair.Value.LocalizedString;
        const FString& Translated = *Entry->LocalizedString;
        TArray<FString> SourceArguments, TranslationArguments;
        FText::GetFormatPatternParameters(FTextFormat(FText::AsCultureInvariant(Source)), SourceArguments);
        FText::GetFormatPatternParameters(FTextFormat(FText::AsCultureInvariant(Translated)), TranslationArguments);
        SourceArguments.Sort(); TranslationArguments.Sort();
        bool bHasWords = false, bInArgument = false;
        for (const TCHAR Character : Source)
        {
            if (Character == TEXT('{')) bInArgument = true;
            else if (Character == TEXT('}')) bInArgument = false;
            else if (!bInArgument && ((Character >= TEXT('a') && Character <= TEXT('z')) || (Character >= TEXT('A') && Character <= TEXT('Z')))) bHasWords = true;
        }
        if (SourceArguments != TranslationArguments || Translated.Contains(TEXT("|plural(")) || Translated.Contains(TEXT("|ordinal("))
            || Translated.Contains(TEXT("\ufffd")) || (Culture != TEXT("en") && bHasWords && Source == Translated && !UnchangedTerms.Contains(Source)))
        {
            Error = LOCTEXT("InvalidTranslation", "This language contains an invalid or unreviewed translation. The language was not changed.");
            return false;
        }
    }
    return true;
}
bool ValidateNativeCulture(const FString& Culture, FText& Error)
{
    FTextLocalizationResource Translation;
    Load(Culture, Translation);
    return ValidateNativeCultureResource(Culture, Translation, Error);
}
bool PrepareNativeLanguage(const FString& Culture, FPreparedNativeLanguage& Out, FText& Error)
{
    check(IsInGameThread());
    Error = FText();
    if (!IsReleasedCulture(Culture))
    {
        Error = LOCTEXT("UnavailableLanguage", "This language is not available in this version of NeoStack.");
        return false;
    }
    FTextLocalizationResource Next;
    FString Effective = Culture.IsEmpty() ? MatchedCulture() : Culture;
    Load(Effective, Next);
    if (!ValidateNativeCultureResource(Effective, Next, Error))
    {
        // A damaged matched catalog falls back as a whole, never partially.
        // An explicit selection still fails before the preference is persisted.
        if (!Culture.IsEmpty() || Effective == TEXT("en")) return false;
        Effective = TEXT("en"); Next = FTextLocalizationResource(); Load(Effective, Next);
        if (!ValidateNativeCultureResource(Effective, Next, Error)) return false;
    }
    Out.Culture = Culture;
    Out.EffectiveCulture = MoveTemp(Effective);
    Out.Resource = MoveTemp(Next);
    return true;
}
void PublishNativeLanguage(FPreparedNativeLanguage&& Prepared)
{
    check(IsInGameThread());
    auto& Manager = FTextLocalizationManager::Get();
    Manager.WaitForAsyncTasks();
    InitializationNotice = FText();
    LocalizationOverride = MoveTemp(Prepared.Culture);
    EffectiveCulture = MoveTemp(Prepared.EffectiveCulture);
    ObservedEditorLanguage = FInternationalization::Get().GetCurrentLanguage()->GetName();
    ActiveResource = MoveTemp(Prepared.Resource);
    MaintainOverride();
}
bool ApplyNativeLanguage(const FString& Culture, FText& Error)
{
    FPreparedNativeLanguage Prepared;
    if (!PrepareNativeLanguage(Culture, Prepared, Error)) return false;
    PublishNativeLanguage(MoveTemp(Prepared));
    return true;
}
void InitializeNativeLocalization()
{
    check(IsInGameThread());
    if (RevisionHandle.IsValid()) return;
    RevisionHandle = FTextLocalizationManager::Get().OnTextRevisionChangedEvent.AddStatic(&MaintainOverride);
    FString Saved;
    if (GConfig) GConfig->GetString(TEXT("NeoStack.NativeChat"), TEXT("Language"), Saved, GEditorPerProjectIni);
    {
        FText Error;
        if (!ApplyNativeLanguage(Saved, Error))
        {
            FText FallbackError;
            if (ApplyNativeLanguage(FString(), FallbackError))
                InitializationNotice = FText::Format(LOCTEXT("SavedLanguageFallback", "The saved language could not be loaded. NeoStack is using {Language}. {Reason}"),
                    FFormatNamedArguments{{TEXT("Language"), NativeLanguageDisplayName(EffectiveCulture)}, {TEXT("Reason"), Error}});
            else InitializationNotice = FallbackError;
            UE_LOG(LogTemp, Warning, TEXT("NeoStack language preference could not be loaded: %s"), *InitializationNotice.ToString());
        }
    }
}
void ShutdownNativeLocalization()
{
    FTextLocalizationManager::Get().OnTextRevisionChangedEvent.Remove(RevisionHandle);
    RevisionHandle.Reset();
    InitializationNotice = FText();
    LocalizationOverride.Reset();
    EffectiveCulture.Reset();
    ObservedEditorLanguage.Reset();
    ActiveResource = FTextLocalizationResource();
}
}
#undef LOCTEXT_NAMESPACE
