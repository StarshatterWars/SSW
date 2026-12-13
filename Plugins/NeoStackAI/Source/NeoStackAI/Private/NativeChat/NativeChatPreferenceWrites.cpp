// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "NativeChat/NativeChatLocalization.h"
#include "NativeChat/NativeChatPreferencesSettings.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "ACPSettings.h"
#include "NeoStackAIModule.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatPreferenceWrites"

namespace NeoStackNativeChat
{
bool WriteNativeLanguagePreference(const FString& Culture, FText& Error, const FString& OverridePath)
{
	check(IsInGameThread());
	Error = FText();
	FPreparedNativeLanguage Prepared;
	if (!PrepareNativeLanguage(Culture, Prepared, Error)) return false;
	const FString Path = OverridePath.IsEmpty() ? GetNativeUserPreferencePath() : OverridePath;
	{
		FSystemWideCriticalSection Lock(TEXT("NeoStackIntegrationOverrides"), FTimespan::Zero());
		if (!Lock.IsValid())
		{
			Error = NSLOCTEXT("NeoStack.NativeLocalization", "SaveBusy", "Another editor is saving preferences. Retry shortly.");
			return false;
		}
		FConfigFile File;
		FString Failure;
		if (!ReadNativePreferenceIni(Path, File, Failure)) { Error = FText::FromString(Failure); return false; }
		File.SetString(TEXT("NeoStack.NativeChat"), TEXT("Language"), *Culture);
		FString Contents; File.WriteToString(Contents, Path);
		if (FTCHARToUTF8(*Contents).Length() > MaxNativePreferenceBytes)
		{
			Error = NSLOCTEXT("NeoStack.NativeLocalization", "PreferencesTooLarge", "Project preferences exceed the supported 1 MiB limit. Nothing was changed.");
			return false;
		}
		if (!NeoStackSettingsPersistence::WriteChecked(Path, Contents, Failure)) { Error = FText::FromString(Failure); return false; }
	}
	if (OverridePath.IsEmpty())
	{
		if (GConfig) GConfig->SetString(TEXT("NeoStack.NativeChat"), TEXT("Language"), *Culture, GEditorPerProjectIni);
		PublishNativeLanguage(MoveTemp(Prepared));
	}
	return true;
}
FOnNativeGeneralPreferenceChanged& OnNativeGeneralPreferenceChanged()
{ static FOnNativeGeneralPreferenceChanged Event; return Event; }
FString GetNativeUserPreferencePath()
{
	if (GEditorPerProjectIni.IsEmpty()) return FString();
	return FPaths::GetPath(GEditorPerProjectIni) / TEXT("NeoStackAIUserPreferences.ini");
}
namespace
{
struct FStoredKey { const TCHAR* Section; const TCHAR* Key; };
const FStoredKey NativeStoredKeys[] = {
	{TEXT("NeoStack.NativeChat"), TEXT("EnterToSend")}, {TEXT("NeoStack.NativeChat"), TEXT("ShowHistory")},
	{TEXT("NeoStack.NativeChat"), TEXT("ShowStudio")}, {TEXT("NeoStack.NativeChat"), TEXT("ShowTerminal")},
	{TEXT("NeoStack.NativeChat"), TEXT("ReadingTextSize")}, {TEXT("NeoStack.NativeChat"), TEXT("CodeTextSize")},
	{TEXT("NeoStack.NativeChat"), TEXT("Language")},
	{TEXT("/Script/NeoStackAI.NeoStackIntegrationUserSettings"), TEXT("DisabledIntegrationIds")},
};
}
bool MigrateNativeUserPreferences(const FString& StorePath, const FConfigFile* Legacy, FString& Error)
{
	check(IsInGameThread()); Error.Reset();
	FConfigFile Store;
	if (!ReadNativePreferenceIni(StorePath, Store, Error)) return false;
	bool bChanged = false;
	for (const auto& Stored : NativeStoredKeys)
	{
		FString Value;
		if (Store.GetString(Stored.Section, Stored.Key, Value) || !Legacy || !Legacy->GetString(Stored.Section, Stored.Key, Value)) continue;
		Store.SetString(Stored.Section, Stored.Key, *Value); bChanged = true;
	}
	if (!bChanged) return true;
	FSystemWideCriticalSection Lock(TEXT("NeoStackIntegrationOverrides"), FTimespan::FromSeconds(2));
	if (!Lock.IsValid()) { Error = LOCTEXT("AnotherEditorIsSavingPreferencesRetryShortly40b30e", "Another editor is saving preferences. Retry shortly.").ToString(); return false; }
	FString Contents; Store.WriteToString(Contents, StorePath);
	if (FTCHARToUTF8(*Contents).Length() > MaxNativePreferenceBytes)
	{ Error = LOCTEXT("ProjectPreferencesExceedTheSupported1MibLimitNothingWasCfe1952", "Project preferences exceed the supported 1 MiB limit. Nothing was changed.").ToString(); return false; }
	return NeoStackSettingsPersistence::WriteChecked(StorePath, Contents, Error);
}
void InitializeNativeUserPreferences()
{
	check(IsInGameThread());
	const FString Store = GetNativeUserPreferencePath();
	if (Store.IsEmpty() || !GConfig) return;
	FString Error;
	if (!MigrateNativeUserPreferences(Store, GConfig->FindConfigFile(GEditorPerProjectIni), Error))
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Native preferences were not migrated: %s"), *Error);
	FConfigFile File; FString ReadError;
	if (!ReadNativePreferenceIni(Store, File, ReadError))
	{ UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Native preferences were not read: %s"), *ReadError); return; }
	for (const auto& Stored : NativeStoredKeys)
	{
		FString Value;
		if (File.GetString(Stored.Section, Stored.Key, Value)) GConfig->SetString(Stored.Section, Stored.Key, *Value, GEditorPerProjectIni);
	}
}
bool ReadNativePreferenceIni(const FString& Path, FConfigFile& File, FString& Error)
{
	if (Path.IsEmpty()) { Error = LOCTEXT("ProjectPreferenceLocationIsUnavailable93d8aa", "Project preference location is unavailable.").ToString(); return false; }
	if (!IFileManager::Get().FileExists(*Path)) return true;
	auto& Platform = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> Handle(Platform.OpenRead(*Path));
	if (!Handle) { Error = LOCTEXT("CouldNotReadProjectPreferencesNothingWasChanged385291", "Could not read project preferences. Nothing was changed.").ToString(); return false; }
	const int64 Size = Handle->Size();
	if (Size < 0 || Size > MaxNativePreferenceBytes) { Error = LOCTEXT("ProjectPreferencesExceedTheSupported1MibLimitNothingWasCfe1952", "Project preferences exceed the supported 1 MiB limit. Nothing was changed.").ToString(); return false; }
	TArray<uint8> Bytes; Bytes.SetNumUninitialized(static_cast<int32>(Size));
	if ((Size && !Handle->Read(Bytes.GetData(), Size)) || Platform.FileSize(*Path) != Size)
	{ Error = LOCTEXT("ProjectPreferencesChangedWhileReadingRetryTheSave1834dc", "Project preferences changed while reading. Retry the save.").ToString(); return false; }
	FString Contents;
	if (Size) FFileHelper::BufferToString(Contents, Bytes.GetData(), Bytes.Num());
	File.ProcessInputFileContents(Contents, Path);
	if (!Contents.TrimStartAndEnd().IsEmpty() && File.Num() == 0)
	{ Error = LOCTEXT("ProjectPreferencesAreMalformedNothingWasChanged41a84f", "Project preferences are malformed. Nothing was changed.").ToString(); return false; }
	return true;
}
namespace
{
struct FWriteResult { bool bSaved = false; FString Error; };
const TCHAR* KeyFor(ENativePreferenceWrite P)
{
	switch (P)
	{
	case ENativePreferenceWrite::ShowStudio: return TEXT("ShowStudio");
	case ENativePreferenceWrite::ShowTerminal: return TEXT("ShowTerminal");
	case ENativePreferenceWrite::AllowAgentIssueReports: return TEXT("bDisableAgentIssueReports");
	default: return nullptr;
	}
}
FWriteResult Write(const FNativePreferenceWritePaths& Paths, ENativePreferenceWrite Preference, bool Value)
{
	FWriteResult R;
	const bool bReport = Preference == ENativePreferenceWrite::AllowAgentIssueReports;
	const FString& Path = bReport ? Paths.ReportIni : Paths.NativeIni;
	const FString Section = bReport ? Paths.ReportSection : TEXT("NeoStack.NativeChat");
	const TCHAR* Key = KeyFor(Preference);
	if (!Key || Section.IsEmpty()) { R.Error = LOCTEXT("ThisPreferenceIsUnavailable2e5f4b", "This preference is unavailable.").ToString(); return R; }
	FSystemWideCriticalSection Lock(bReport ? TEXT("NeoStackAgentIssueReports") : TEXT("NeoStackIntegrationOverrides"), FTimespan::Zero());
	if (!Lock.IsValid()) { R.Error = LOCTEXT("AnotherEditorIsSavingPreferencesRetryShortly40b30e", "Another editor is saving preferences. Retry shortly.").ToString(); return R; }
	FConfigFile File;
	if (!ReadNativePreferenceIni(Path, File, R.Error)) return R;
	FString Existing;
	if (File.GetString(*Section, Key, Existing))
	{
		Existing.TrimStartAndEndInline();
		if (!Existing.Equals(TEXT("true"), ESearchCase::IgnoreCase) && !Existing.Equals(TEXT("false"), ESearchCase::IgnoreCase)
			&& !Existing.Equals(TEXT("0"), ESearchCase::CaseSensitive) && !Existing.Equals(TEXT("1"), ESearchCase::CaseSensitive))
		{ R.Error = LOCTEXT("TheSavedPreferenceIsInvalidNothingWasChangeddecac5", "The saved preference is invalid. Nothing was changed.").ToString(); return R; }
	}
	File.SetString(*Section, Key, (bReport ? !Value : Value) ? TEXT("True") : TEXT("False"));
	FString Contents; File.WriteToString(Contents, Path);
	const FTCHARToUTF8 Encoded(*Contents);
	if (Encoded.Length() > MaxNativePreferenceBytes) { R.Error = LOCTEXT("ProjectPreferencesExceedTheSupported1MibLimitNothingWasCfe1952", "Project preferences exceed the supported 1 MiB limit. Nothing was changed.").ToString(); return R; }
	R.bSaved = NeoStackSettingsPersistence::WriteChecked(Path, Contents, R.Error);
	return R;
}
}
struct FNativePreferenceWrites::FImpl
{
	FNativePreferenceWritePaths Paths;
	FPublish Publish;
	FNativeChatBackgroundJobs Jobs;
	FBackgroundJobScope Scope;
	TFuture<TOptional<FWriteResult>> Future;
	FTSTicker::FDelegateHandle Ticker;
	ENativePreferenceSaveState State = ENativePreferenceSaveState::Idle;
	ENativePreferenceWrite Preference = ENativePreferenceWrite::ShowStudio;
	bool Value = false, bStopped = false, bCompleting = false;
	FText Message;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<void()> BeforeWrite;
#endif
};
FNativePreferenceWrites::FNativePreferenceWrites(FNativePreferenceWritePaths Paths, FPublish Publish) : Impl(MakeUnique<FImpl>())
{ Impl->Paths = MoveTemp(Paths); Impl->Publish = MoveTemp(Publish); }
TSharedRef<FNativePreferenceWrites> FNativePreferenceWrites::Create(FNativePreferenceWritePaths Paths, FPublish Publish)
{ return MakeShareable(new FNativePreferenceWrites(MoveTemp(Paths), MoveTemp(Publish))); }
FNativePreferenceWrites::~FNativePreferenceWrites() { Shutdown(); }
bool FNativePreferenceWrites::IsBusy() const { return Impl->Future.IsValid() || Impl->bCompleting; }
ENativePreferenceSaveState FNativePreferenceWrites::GetState() const { return Impl->State; }
FText FNativePreferenceWrites::GetMessage() const { return Impl->Message; }
ENativePreferenceWrite FNativePreferenceWrites::GetPreference() const { return Impl->Preference; }
bool FNativePreferenceWrites::GetValue() const { return Impl->Value; }
bool FNativePreferenceWrites::Save(ENativePreferenceWrite Preference, bool Value)
{
	check(IsInGameThread()); const auto KeepAlive = AsShared(); auto& S = *Impl;
	if (S.bStopped || IsBusy() || !KeyFor(Preference)) return false;
	if (!S.Jobs.Start(1, 1)) { S.State = ENativePreferenceSaveState::Failed; S.Message = LOCTEXT("Preference5038eb95b9", "Preference saving is unavailable. Retry shortly."); Changed.Broadcast(); return false; }
	S.Preference = Preference; S.Value = Value; S.State = ENativePreferenceSaveState::Saving; S.Message = LOCTEXT("Preferencef319636290", "Saving preference…");
#if WITH_DEV_AUTOMATION_TESTS
	auto Hook = MoveTemp(S.BeforeWrite);
#endif
	S.Future = S.Jobs.Submit<FWriteResult>(S.Scope, [Paths = S.Paths, Preference, Value
#if WITH_DEV_AUTOMATION_TESTS
		, Hook = MoveTemp(Hook)
#endif
	](const FBackgroundJobCancellation&)
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (Hook) Hook();
#endif
		return Write(Paths, Preference, Value);
	});
	S.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FNativePreferenceWrites::Poll), .05f);
	Changed.Broadcast(); return true;
}
void FNativePreferenceWrites::Complete(bool bNotify)
{
	auto& S = *Impl;
	if (!S.Future.IsValid()) return;
	const auto Result = S.Future.Get(); S.Future = {}; S.bCompleting = true;
	S.State = Result && Result->bSaved ? ENativePreferenceSaveState::Saved : ENativePreferenceSaveState::Failed;
	S.Message = S.State == ENativePreferenceSaveState::Saved ? LOCTEXT("Preferenced6ceea9247", "Preference saved.")
		: Result ? FText::FromString(Result->Error) : LOCTEXT("Preferenceea940bfb21", "Preference was not saved. Retry shortly.");
	// Detach publication before external callbacks, which may retire the view or
	// stop this service. The service remains busy until canonical state is applied.
	const auto Publish = S.Publish;
	if (S.State == ENativePreferenceSaveState::Saved && Publish) Publish(S.Preference, S.Value, bNotify);
	// Keep the completed value stable through all observers, including reentry.
	if (bNotify && !S.bStopped) Changed.Broadcast();
	S.bCompleting = false;
}
bool FNativePreferenceWrites::Poll(float)
{
	const auto KeepAlive = AsShared(); auto& S = *Impl;
	if (S.bStopped) return false;
	if (!S.Future.IsValid() || !S.Future.IsReady() || S.Jobs.GetOutstandingJobs() != 0) return true;
	if (S.Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(S.Ticker);
	S.Ticker.Reset(); Complete(true); return false;
}
void FNativePreferenceWrites::Shutdown()
{
	if (Impl->bStopped) return;
	check(IsInGameThread());
	TSharedPtr<FNativePreferenceWrites> KeepAlive; if (DoesSharedInstanceExist()) KeepAlive = AsShared();
	auto& S = *Impl; S.bStopped = true;
	if (S.Ticker.IsValid()) { FTSTicker::GetCoreTicker().RemoveTicker(S.Ticker); S.Ticker.Reset(); }
	Changed.Clear();
	if (S.Future.IsValid()) S.Future.Wait();
	S.Jobs.Shutdown(); Complete(false);
	S.Publish = {};
#if WITH_DEV_AUTOMATION_TESTS
	S.BeforeWrite = {};
#endif
}
namespace { TSharedPtr<FNativePreferenceWrites> Production; }
TSharedRef<FNativePreferenceWrites> GetNativePreferenceWrites()
{
	check(IsInGameThread());
	if (!Production)
	{
		const auto* Settings = GetDefault<UACPSettings>();
		FNativePreferenceWritePaths Paths;
		Paths.NativeIni = GetNativeUserPreferencePath();
		Paths.ReportIni = GConfig ? GConfig->GetConfigFilename(TEXT("NeoStackAI")) : FString();
		Paths.ReportSection = Settings->GetClass()->GetPathName();
		Production = FNativePreferenceWrites::Create(Paths, [Paths](ENativePreferenceWrite Preference, bool Value, bool bNotify)
		{
			check(IsInGameThread());
			const bool bReport = Preference == ENativePreferenceWrite::AllowAgentIssueReports;
			if (GConfig) GConfig->SetBool(bReport ? *Paths.ReportSection : TEXT("NeoStack.NativeChat"), KeyFor(Preference),
				bReport ? !Value : Value, bReport ? Paths.ReportIni : Paths.NativeIni);
			if (bReport) GetMutableDefault<UACPSettings>()->bDisableAgentIssueReports = !Value;
			if (bNotify) OnNativeGeneralPreferenceChanged().Broadcast(Preference, Value);
		});
	}
	return Production.ToSharedRef();
}
void ShutdownNativePreferenceWrites()
{ auto Store = MoveTemp(Production); if (Store) Store->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
void FNativePreferenceWritesTest::BeforeWrite(const TSharedRef<FNativePreferenceWrites>& Service, TFunction<void()> Hook)
{ Service->Impl->BeforeWrite = MoveTemp(Hook); }
void FNativePreferenceWritesTest::Poll(const TSharedRef<FNativePreferenceWrites>& Service) { Service->Poll(0); }
#endif
}

#undef LOCTEXT_NAMESPACE
