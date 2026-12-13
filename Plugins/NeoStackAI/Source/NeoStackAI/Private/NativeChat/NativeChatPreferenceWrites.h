// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class FConfigFile;
namespace NeoStackNativeChat
{
enum class ENativePreferenceWrite : uint8 { ShowStudio, ShowTerminal, AllowAgentIssueReports };
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnNativeGeneralPreferenceChanged, ENativePreferenceWrite, bool);
// Successful general saves only. Consumers apply this one value without file IO.
FOnNativeGeneralPreferenceChanged& OnNativeGeneralPreferenceChanged();
enum class ENativePreferenceSaveState : uint8 { Idle, Saving, Saved, Failed };
struct FNativePreferenceWritePaths { FString NativeIni, ReportIni, ReportSection; };
// A bounded standalone INI read; never consults the process config cache.
bool ReadNativePreferenceIni(const FString& Path, FConfigFile& File, FString& Error);
// NeoStack's own per-user, per-project preference file, beside the engine's
// EditorPerProjectUserSettings.ini. The engine grows that file without bound
// (recent assets, layouts, viewport bookmarks), so NeoStack keeps its own
// small file and applies bounded checked writes to it only.
FString GetNativeUserPreferencePath();
// One-time adoption of keys still living in the legacy per-project layer.
// Keys already present in the store win. Legacy comes from the in-memory
// config layer, never from a bounded file read of the engine's ini.
bool MigrateNativeUserPreferences(const FString& StorePath, const FConfigFile* Legacy, FString& Error);
// Module startup: migrate, then publish the store into the in-memory
// per-project layer so every existing reader and the engine's own flush stay
// coherent with the file NeoStack owns.
void InitializeNativeUserPreferences();
// Checked language write, serialized with the other native preference writers.
// An explicit path is isolated from global language state for tests.
bool WriteNativeLanguagePreference(const FString& Culture, FText& Error, const FString& OverridePath = FString());
constexpr int32 MaxNativePreferenceBytes = 1024 * 1024;

// One admitted write, one owned worker. A view only observes this module-owned
// service. Retiring a view never cancels a write which may already have committed.
class FNativePreferenceWrites : public TSharedFromThis<FNativePreferenceWrites>
{
public:
	using FPublish = TFunction<void(ENativePreferenceWrite, bool, bool)>;
	static TSharedRef<FNativePreferenceWrites> Create(FNativePreferenceWritePaths Paths, FPublish Publish);
	~FNativePreferenceWrites();
	bool Save(ENativePreferenceWrite Preference, bool Value);
	ENativePreferenceSaveState GetState() const;
	FText GetMessage() const;
	// Exact admitted value; apply only when GetState() is Saved.
	ENativePreferenceWrite GetPreference() const;
	bool GetValue() const;
	bool IsBusy() const;
	// Module teardown: complete the admitted write and join before code unload.
	// Canonical values are published on the game thread; no view callbacks run.
	void Shutdown();
	FSimpleMulticastDelegate Changed;
private:
	friend struct FNativePreferenceWritesTest;
	struct FImpl;
	FNativePreferenceWrites(FNativePreferenceWritePaths Paths, FPublish Publish);
	bool Poll(float);
	void Complete(bool bNotify);
	TUniquePtr<FImpl> Impl;
};
TSharedRef<FNativePreferenceWrites> GetNativePreferenceWrites();
void ShutdownNativePreferenceWrites();
#if WITH_DEV_AUTOMATION_TESTS
struct FNativePreferenceWritesTest
{
	static void BeforeWrite(const TSharedRef<FNativePreferenceWrites>& Service, TFunction<void()> Hook);
	static void Poll(const TSharedRef<FNativePreferenceWrites>& Service);
};
#endif
}
