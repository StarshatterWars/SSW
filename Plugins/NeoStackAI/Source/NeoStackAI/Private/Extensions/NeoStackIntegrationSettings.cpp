#include "Extensions/NeoStackIntegrationSettings.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceNull.h"
#include "UObject/UnrealType.h"

namespace
{
// Read the generated user file directly: GConfig and another editor's CDO can
// both lag behind an external write. A missing key means no user overrides.
bool ReadOverrides(UNeoStackIntegrationUserSettings* Settings, const FString& Path,
	FConfigFile& File, TSet<FString>& Next, FString& Error)
{
	FString Contents;
	if (IFileManager::Get().FileExists(*Path))
	{
		if (!FFileHelper::LoadFileToString(Contents, *Path)) { Error = TEXT("Could not read existing project settings."); return false; }
		File.ProcessInputFileContents(Contents, Path);
		if (!Contents.TrimStartAndEnd().IsEmpty() && File.Num() == 0) { Error = TEXT("Existing project settings could not be parsed. They were not overwritten."); return false; }
	}
	const FString Section = Settings->GetClass()->GetPathName();
	const FSetProperty* Property = FindFProperty<FSetProperty>(Settings->GetClass(), GET_MEMBER_NAME_CHECKED(UNeoStackIntegrationUserSettings, DisabledIntegrationIds));
	if (!Property) { Error = TEXT("Integration settings schema is unavailable."); return false; }
	Next.Reset(); FString Existing;
	if (File.GetString(*Section, TEXT("DisabledIntegrationIds"), Existing))
	{
		FOutputDeviceNull Quiet;
		const TCHAR* End = Property->ImportText_Direct(*Existing, &Next, Settings, PPF_None, &Quiet);
		if (!End || !FString(End).TrimStartAndEnd().IsEmpty()) { Error = TEXT("Existing integration overrides are invalid. They were not overwritten."); return false; }
	}
	return true;
}
}

bool UNeoStackIntegrationUserSettings::ReloadChecked(FString& Error, const FString& OverridePath)
{
	check(IsInGameThread()); Error.Reset();
	const FString Path = OverridePath.IsEmpty() ? NeoStackNativeChat::GetNativeUserPreferencePath() : OverridePath;
	if (Path.IsEmpty()) { Error = TEXT("Per-project settings path is unavailable."); return false; }
	FSystemWideCriticalSection Lock(TEXT("NeoStackIntegrationOverrides"), FTimespan::Zero());
	if (!Lock.IsValid()) { Error = TEXT("Another editor is changing integrations. Retry shortly."); return false; }
	FConfigFile File;
	TSet<FString> Next;
	if (!ReadOverrides(this, Path, File, Next, Error)) return false;
	DisabledIntegrationIds = MoveTemp(Next);
	// Do not leave our previously cached value available for a later UE flush.
	// Only synchronize this property; unrelated editor settings remain untouched.
	if (OverridePath.IsEmpty() && GConfig)
	{
		const FString Section = GetClass()->GetPathName();
		FString Encoded;
		if (File.GetString(*Section, TEXT("DisabledIntegrationIds"), Encoded))
			GConfig->SetString(*Section, TEXT("DisabledIntegrationIds"), *Encoded, GEditorPerProjectIni);
		else
			GConfig->RemoveKey(*Section, TEXT("DisabledIntegrationIds"), GEditorPerProjectIni);
	}
	return true;
}

bool UNeoStackIntegrationUserSettings::IsDisabled(const FString& ExtensionId) const
{
	return DisabledIntegrationIds.Contains(ExtensionId);
}

bool UNeoStackIntegrationUserSettings::SetDisabled(const FString& ExtensionId, bool bDisabled)
{
	const bool Changed = IsDisabled(ExtensionId) != bDisabled;
	FString Error; return SetDisabledChecked(ExtensionId, bDisabled, Error) && Changed;
}

bool UNeoStackIntegrationUserSettings::SetDisabledChecked(const FString& ExtensionId, bool bDisabled, FString& Error, const FString& OverridePath)
{
	check(IsInGameThread()); Error.Reset();
	if (ExtensionId.TrimStartAndEnd().IsEmpty()) { Error = TEXT("Integration ID is required."); return false; }
	const FString Path = OverridePath.IsEmpty() ? NeoStackNativeChat::GetNativeUserPreferencePath() : OverridePath;
	if (Path.IsEmpty()) { Error = TEXT("Per-project settings path is unavailable."); return false; }
	FSystemWideCriticalSection Lock(TEXT("NeoStackIntegrationOverrides"), FTimespan::Zero());
	if (!Lock.IsValid()) { Error = TEXT("Another editor is changing integrations. Retry shortly."); return false; }
	FConfigFile File;
	TSet<FString> Next;
	if (!ReadOverrides(this, Path, File, Next, Error)) return false;
	const FString Section = GetClass()->GetPathName();
	const FSetProperty* Property = FindFProperty<FSetProperty>(GetClass(), GET_MEMBER_NAME_CHECKED(UNeoStackIntegrationUserSettings, DisabledIntegrationIds));
	if (bDisabled) Next.Add(ExtensionId); else Next.Remove(ExtensionId);
	FString Encoded;
	if (!Property->ExportText_Direct(Encoded, &Next, nullptr, this, PPF_None)) { Error = TEXT("Could not encode integration overrides."); return false; }
	File.SetString(*Section, TEXT("DisabledIntegrationIds"), *Encoded);
	FString Updated; File.WriteToString(Updated, Path);
	if (!NeoStackSettingsPersistence::WriteChecked(Path, Updated, Error)) return false;
	DisabledIntegrationIds = MoveTemp(Next);
	// Keep UE's cached generated layer coherent so a later engine flush does not
	// resurrect the old set. Test files never touch the process-wide config cache.
	if (OverridePath.IsEmpty() && GConfig) GConfig->SetString(*Section, TEXT("DisabledIntegrationIds"), *Encoded, GEditorPerProjectIni);
	return true;
}
