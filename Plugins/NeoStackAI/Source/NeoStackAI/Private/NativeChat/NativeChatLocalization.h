// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Internationalization/TextLocalizationResource.h"
namespace NeoStackNativeChat
{
// English is always available. Add a culture only once its catalog is complete and renders correctly.
const TArray<FString>& ReleasedCultures();
bool IsReleasedCulture(const FString& Culture);
FString ResolveNativeLanguage(const FString& EditorLanguage);
FString NativeLocalizationPath();
// Shipped metadata has FText identity; third-party descriptions remain as received.
TOptional<FText> FindNativeIntegrationText(const FString& Source);
void InitializeNativeLocalization();
void ShutdownNativeLocalization();
FString GetNativeLanguageOverride();
FText GetNativeLocalizationNotice();
// Applies an already-persisted preference. Empty means follow the editor.
bool ApplyNativeLanguage(const FString& Culture, FText& Error);
struct FPreparedNativeLanguage { FString Culture, EffectiveCulture; FTextLocalizationResource Resource; };
bool PrepareNativeLanguage(const FString& Culture, FPreparedNativeLanguage& Out, FText& Error);
// No file IO or failure after a checked preference write commits.
void PublishNativeLanguage(FPreparedNativeLanguage&& Prepared);
bool ValidateNativeCulture(const FString& Culture, FText& Error);
FText NativeLanguageDisplayName(const FString& Culture);
}
