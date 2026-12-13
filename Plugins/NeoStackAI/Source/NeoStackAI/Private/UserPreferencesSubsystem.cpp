// Copyright 2026 Betide Studio. All Rights Reserved.

#include "UserPreferencesSubsystem.h"

#include "NeoStackPaths.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "HAL/PlatformProcess.h"
#include "Misc/SecureHash.h"
#include "String/LexFromString.h"

#include "Editor.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogUserPrefs, Log, All);

namespace
{
	FString GetPreferencesFilePath()
	{
		return FNeoStackPaths::GetUserDataPath(TEXT("user_prefs.json"));
	}
}

UUserPreferencesSubsystem* UUserPreferencesSubsystem::Get()
{
	if (!GEditor)
	{
		return nullptr;
	}
	return GEditor->GetEditorSubsystem<UUserPreferencesSubsystem>();
}

bool UUserPreferencesSubsystem::MigrateLegacySystemPromptAppend(FString& InOutPrompt)
{
	static const FString LegacyLine =
		TEXT("- help('CreateBlueprint') — shows create_asset signatures, options, and supported types");
	static const FString ReplacementLine =
		TEXT("- create_asset(path, type, opts?) — signatures are included in the execute_script tool description; call list_asset_types() only when the type alias is unknown");

	return InOutPrompt.ReplaceInline(
		*LegacyLine,
		*ReplacementLine,
		ESearchCase::CaseSensitive) > 0;
}

void UUserPreferencesSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LoadPreferences();
}

void UUserPreferencesSubsystem::Deinitialize()
{
	SavePreferences();
	Super::Deinitialize();
}

TSharedRef<FJsonObject> UUserPreferencesSubsystem::BuildPreferencesObject() const
{
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();

	// Notifications
	{
		TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetBoolField(TEXT("onlyWhenUnfocused"), bOnlyNotifyWhenUnfocused);
		Obj->SetBoolField(TEXT("notifyOnComplete"), bNotifyOnTaskComplete);
		Obj->SetBoolField(TEXT("flashTaskbar"), bFlashTaskbarOnComplete);
		Obj->SetBoolField(TEXT("playSound"), bPlayCompletionSound);
		Obj->SetNumberField(TEXT("soundVolume"), CompletionSoundVolume);
		Obj->SetStringField(TEXT("completionSound"), CompletionSound.ToString());
		Obj->SetStringField(TEXT("errorSound"), ErrorSound.ToString());
		Obj->SetBoolField(TEXT("playPermissionSound"), bPlayPermissionRequestSound);
		Obj->SetNumberField(TEXT("permissionSoundVolume"), PermissionRequestSoundVolume);
		Obj->SetStringField(TEXT("permissionRequestSound"), PermissionRequestSound.ToString());
		Root->SetObjectField(TEXT("notifications"), Obj);
	}

	// Agent / Tool Execution
	{
		TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("systemPromptAppend"), ACPSystemPromptAppend);
		Obj->SetBoolField(TEXT("acceptRemoteSessions"), bAcceptRemoteSessions);
		Obj->SetNumberField(TEXT("toolTimeout"), ToolExecutionTimeoutSeconds);
		Obj->SetNumberField(TEXT("agentResponseTimeout"), AgentResponseTimeoutSeconds);
		Root->SetObjectField(TEXT("agentExecution"), Obj);
	}

	return Root;
}

void UUserPreferencesSubsystem::ApplyPreferencesObject(const TSharedRef<FJsonObject>& Root)
{
	// Notifications
	{
		const TSharedPtr<FJsonObject>* Obj = nullptr;
		if (Root->TryGetObjectField(TEXT("notifications"), Obj))
		{
			(*Obj)->TryGetBoolField(TEXT("onlyWhenUnfocused"), bOnlyNotifyWhenUnfocused);
			(*Obj)->TryGetBoolField(TEXT("notifyOnComplete"), bNotifyOnTaskComplete);
			(*Obj)->TryGetBoolField(TEXT("flashTaskbar"), bFlashTaskbarOnComplete);
			(*Obj)->TryGetBoolField(TEXT("playSound"), bPlayCompletionSound);
			double Vol = CompletionSoundVolume;
			if ((*Obj)->TryGetNumberField(TEXT("soundVolume"), Vol)) CompletionSoundVolume = static_cast<float>(Vol);
			FString Path;
			if ((*Obj)->TryGetStringField(TEXT("completionSound"), Path)) CompletionSound = FSoftObjectPath(Path);
			if ((*Obj)->TryGetStringField(TEXT("errorSound"), Path)) ErrorSound = FSoftObjectPath(Path);
			(*Obj)->TryGetBoolField(TEXT("playPermissionSound"), bPlayPermissionRequestSound);
			double PVol = PermissionRequestSoundVolume;
			if ((*Obj)->TryGetNumberField(TEXT("permissionSoundVolume"), PVol)) PermissionRequestSoundVolume = static_cast<float>(PVol);
			if ((*Obj)->TryGetStringField(TEXT("permissionRequestSound"), Path)) PermissionRequestSound = FSoftObjectPath(Path);
		}
	}

	// Agent / Tool Execution
	{
		const TSharedPtr<FJsonObject>* Obj = nullptr;
		if (Root->TryGetObjectField(TEXT("agentExecution"), Obj))
		{
			(*Obj)->TryGetStringField(TEXT("systemPromptAppend"), ACPSystemPromptAppend);
			(*Obj)->TryGetBoolField(TEXT("acceptRemoteSessions"), bAcceptRemoteSessions);

			int32 Timeout = ToolExecutionTimeoutSeconds;
			if ((*Obj)->TryGetNumberField(TEXT("toolTimeout"), Timeout)) ToolExecutionTimeoutSeconds = FMath::Clamp(Timeout, 0, 600);
			int32 AgentTimeout = AgentResponseTimeoutSeconds;
			if ((*Obj)->TryGetNumberField(TEXT("agentResponseTimeout"), AgentTimeout)) AgentResponseTimeoutSeconds = FMath::Clamp(AgentTimeout, 0, 86400);
		}
	}

}

namespace
{
// Do not turn an unreadable/corrupt file into defaults and then overwrite it.
bool ReadUserPreferences(const FString& Path, TSharedPtr<FJsonObject>& Root, FString& Contents, bool& Exists, FString& Error)
{
	Exists = IFileManager::Get().FileExists(*Path);
	Root = MakeShared<FJsonObject>(); Contents.Reset();
	if (!Exists) return true;
	if (!FFileHelper::LoadFileToString(Contents, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Contents), Root) || !Root)
	{ Error = TEXT("User preferences could not be read. The existing file was preserved."); return false; }
	return true;
}
bool ValidatePreferencesShape(const TSharedRef<FJsonObject>& Root, const TSharedRef<FJsonObject>& Schema, FString& Error)
{
	for (const auto& Section : Schema->Values)
	{
		const auto Value = Root->TryGetField(Section.Key);
		if (!Value) continue;
		if (Value->Type != EJson::Object) { Error = TEXT("Saved preference section is malformed. Nothing was changed."); return false; }
		for (const auto& Field : Section.Value->AsObject()->Values)
		{
			const auto Saved = Value->AsObject()->TryGetField(Field.Key);
			if (Saved && Saved->Type != Field.Value->Type) { Error = TEXT("Saved preference value has the wrong type. Nothing was changed."); return false; }
			if (Saved && (Field.Key == TEXT("soundVolume") || Field.Key == TEXT("permissionSoundVolume")))
			{
				const double Volume = Saved->AsNumber();
				if (!FMath::IsFinite(Volume) || Volume < 0 || Volume > 1) { Error = TEXT("Saved notification volume is invalid. Nothing was changed."); return false; }
			}
		}
	}
	return true;
}
}

bool UUserPreferencesSubsystem::LoadPreferencesChecked(FString& Error, const FString& OverridePath)
{
	check(IsInGameThread()); Error.Reset();
	TSharedPtr<FJsonObject> Root; FString Contents; bool Exists;
	const FString Path = OverridePath.IsEmpty() ? GetPreferencesFilePath() : OverridePath;
	if (!ReadUserPreferences(Path, Root, Contents, Exists, Error) || !ValidatePreferencesShape(Root.ToSharedRef(), BuildPreferencesObject(), Error)) return false;
	// Missing fields mean declared defaults, not whatever this editor last
	// loaded. Do this only after validation so corrupt input preserves live state.
	ApplyPreferencesObject(GetDefault<UUserPreferencesSubsystem>()->BuildPreferencesObject());
	ApplyPreferencesObject(Root.ToSharedRef());
	PreferencesBaseline = BuildPreferencesObject(); PreferencesDigest = FMD5::HashAnsiString(*Contents);
	bPreferencesExisted = Exists; bPreferencesObserved = true; PreferencesObservedPath = FPaths::ConvertRelativePathToFull(Path);
	if (OverridePath.IsEmpty()) OnPreferencesChanged.Broadcast();
	return true;
}

bool UUserPreferencesSubsystem::SavePreferencesChecked(FString& Error, const FString& OverridePath)
{
	check(IsInGameThread()); Error.Reset();
	if (!bPreferencesObserved) { Error = TEXT("Reload user preferences before saving."); return false; }
	FSystemWideCriticalSection Lock(TEXT("NeoStackUserPreferences"), FTimespan::Zero());
	if (!Lock.IsValid()) { Error = TEXT("Another editor is saving user preferences. Retry shortly."); return false; }
	const FString Path = OverridePath.IsEmpty() ? GetPreferencesFilePath() : OverridePath;
	if (!FPaths::IsSamePath(PreferencesObservedPath, FPaths::ConvertRelativePathToFull(Path)))
	{ Error = TEXT("Reload the target preferences file before saving."); return false; }
	TSharedPtr<FJsonObject> Root; FString Contents; bool Exists;
	const auto Desired = BuildPreferencesObject();
	if (!ReadUserPreferences(Path, Root, Contents, Exists, Error) || !ValidatePreferencesShape(Root.ToSharedRef(), Desired, Error)) return false;
	if (Exists != bPreferencesExisted || FMD5::HashAnsiString(*Contents) != PreferencesDigest)
	{ Error = TEXT("User preferences changed in another editor. Reload saved preferences before retrying."); return false; }
	// Preserve unknown sections/fields instead of replacing the entire document.
	for (const auto& Section : Desired->Values)
	{
		const TSharedPtr<FJsonObject>* Existing = nullptr;
		TSharedPtr<FJsonObject> Target = Root->TryGetObjectField(Section.Key, Existing) ? *Existing : MakeShared<FJsonObject>();
		for (const auto& Field : Section.Value->AsObject()->Values) Target->SetField(Field.Key, Field.Value);
		Root->SetObjectField(Section.Key, Target);
	}
	FString Updated; FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Updated));
	if (!NeoStackSettingsPersistence::WriteChecked(Path, Updated, Error)) return false;
	PreferencesDigest = FMD5::HashAnsiString(*Updated); bPreferencesExisted = true; PreferencesBaseline = Desired;
	return true;
}

void UUserPreferencesSubsystem::LoadPreferences()
{
	FString Error;
	if (!LoadPreferencesChecked(Error)) { UE_LOG(LogUserPrefs, Warning, TEXT("%s"), *Error); return; }
	if (MigrateLegacySystemPromptAppend(ACPSystemPromptAppend)) SavePreferences();
}

void UUserPreferencesSubsystem::SavePreferences()
{
	FString Error;
	if (!SavePreferencesChecked(Error))
	{
		if (PreferencesBaseline) ApplyPreferencesObject(PreferencesBaseline.ToSharedRef());
		UE_LOG(LogUserPrefs, Warning, TEXT("%s"), *Error);
	}
}

bool UUserPreferencesSubsystem::SetNotificationPreferenceChecked(const FString& Key, const FString& Value, FString& Error, const FString& OverridePath)
{
	check(IsInGameThread()); Error.Reset();
	auto Before = BuildPreferencesObject();
	bool* Boolean = nullptr; float* Volume = nullptr; FSoftObjectPath* Sound = nullptr;
	if (Key == TEXT("onlyWhenUnfocused")) Boolean = &bOnlyNotifyWhenUnfocused;
	else if (Key == TEXT("notifyOnComplete")) Boolean = &bNotifyOnTaskComplete;
	else if (Key == TEXT("flashTaskbar")) Boolean = &bFlashTaskbarOnComplete;
	else if (Key == TEXT("playSound")) Boolean = &bPlayCompletionSound;
	else if (Key == TEXT("playPermissionSound")) Boolean = &bPlayPermissionRequestSound;
	else if (Key == TEXT("soundVolume")) Volume = &CompletionSoundVolume;
	else if (Key == TEXT("permissionSoundVolume")) Volume = &PermissionRequestSoundVolume;
	else if (Key == TEXT("completionSound")) Sound = &CompletionSound;
	else if (Key == TEXT("errorSound")) Sound = &ErrorSound;
	else if (Key == TEXT("permissionRequestSound")) Sound = &PermissionRequestSound;
	else { Error = TEXT("Unknown notification preference."); return false; }
	if (Boolean)
	{
		if (Value != TEXT("true") && Value != TEXT("false")) { Error = TEXT("Notification toggle must be true or false."); return false; }
		*Boolean = Value == TEXT("true");
	}
	if (Volume)
	{
		float Parsed;
		if (!LexTryParseString(Parsed, *Value) || !FMath::IsFinite(Parsed) || Parsed < 0 || Parsed > 1)
		{ Error = TEXT("Volume must be between zero and one."); return false; }
		*Volume = Parsed;
	}
	if (Sound)
	{
		const FSoftObjectPath Path(Value);
		if (!Value.IsEmpty() && !Path.IsValid()) { Error = TEXT("Choose a valid sound asset path."); return false; }
		*Sound = Path;
	}
	if (SavePreferencesChecked(Error, OverridePath))
	{
		// Notify after the checked writer has released its process-wide lock.
		if (OverridePath.IsEmpty()) OnPreferencesChanged.Broadcast();
		return true;
	}
	ApplyPreferencesObject(Before); return false;
}

bool UUserPreferencesSubsystem::SetAgentExecutionPreferenceChecked(const FString& Key, const FString& Value, FString& Error, const FString& OverridePath)
{
	check(IsInGameThread()); Error.Reset();
	const auto Before = BuildPreferencesObject();
	if (Key == TEXT("systemPromptAppend")) ACPSystemPromptAppend = Value;
	else if (Key == TEXT("acceptRemoteSessions"))
	{
		if (Value != TEXT("true") && Value != TEXT("false")) { Error = TEXT("Remote session preference must be true or false."); return false; }
		bAcceptRemoteSessions = Value == TEXT("true");
	}
	else if (Key == TEXT("toolTimeout") || Key == TEXT("agentResponseTimeout"))
	{
		const int32 Maximum = Key == TEXT("toolTimeout") ? 600 : 86400;
		bool Digits = !Value.IsEmpty() && Value.Len() <= 5;
		for (TCHAR Character : Value) Digits &= Character >= TEXT('0') && Character <= TEXT('9');
		int32 Parsed = 0;
		if (!Digits || !LexTryParseString(Parsed, *Value) || Parsed < 0 || Parsed > Maximum)
		{ Error = FString::Printf(TEXT("Timeout must be a whole number from zero to %d."), Maximum); return false; }
		if (Key == TEXT("toolTimeout")) ToolExecutionTimeoutSeconds = Parsed; else AgentResponseTimeoutSeconds = Parsed;
	}
	else { Error = TEXT("Unknown agent execution preference."); return false; }
	if (SavePreferencesChecked(Error, OverridePath))
	{
		if (OverridePath.IsEmpty()) OnPreferencesChanged.Broadcast();
		return true;
	}
	ApplyPreferencesObject(Before); return false;
}
