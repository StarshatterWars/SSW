// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Extensions/IntegrationProjectPreferences.h"

#include "AgentRuntime/SettingsPersistence.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "NativeChat/NativeChatJson.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace NeoStackIntegrations
{
namespace
{
constexpr int32 MaxProjectPreferenceBytes = 4 * 1024 * 1024;

bool ReadProjectText(const FString& Path, FString& Text, FString& Error)
{
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
	if (!Reader)
	{
		Error = TEXT("The .uproject file could not be opened. Check its location and permissions, then Refresh.");
		return false;
	}
	const int64 Size = Reader->TotalSize();
	if (Size <= 0 || Size > MaxProjectPreferenceBytes)
	{
		Error = TEXT("The .uproject file must contain readable JSON within the 4 MiB settings limit.");
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	Reader->Serialize(Bytes.GetData(), Size);
	if (Reader->IsError() || !Reader->Close())
	{
		Error = TEXT("The .uproject read could not finish. Refresh to retry.");
		return false;
	}
	FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	return true;
}

bool ValidatePreferenceFields(const TSharedPtr<FJsonObject>& Object, FString& Error)
{
	const TCHAR* VersionField = Object->HasField(TEXT("FileVersion")) ? TEXT("FileVersion") : TEXT("ProjectFileVersion");
	double Version = 0;
	if (!Object->HasTypedField<EJson::Number>(VersionField) || !Object->TryGetNumberField(VersionField, Version)
		|| !FMath::IsFinite(Version) || Version < static_cast<double>(EProjectDescriptorVersion::Initial)
		|| Version > static_cast<double>(EProjectDescriptorVersion::Latest)
		|| Version != static_cast<int32>(Version))
	{
		Error = TEXT("The .uproject needs a supported integer FileVersion. Fix the file, then Refresh.");
		return false;
	}
	if (Object->HasField(TEXT("DisableEnginePluginsByDefault"))
		&& !Object->HasTypedField<EJson::Boolean>(TEXT("DisableEnginePluginsByDefault")))
	{
		Error = TEXT("DisableEnginePluginsByDefault must be a boolean. Fix the .uproject file, then Refresh.");
		return false;
	}
	if (!Object->HasField(TEXT("Plugins")))
	{
		return true;
	}
	const TArray<TSharedPtr<FJsonValue>>* Plugins = nullptr;
	if (!Object->TryGetArrayField(TEXT("Plugins"), Plugins) || !Plugins || Plugins->Num() > 2048)
	{
		Error = TEXT("Plugins must be an array with at most 2,048 entries. Fix the .uproject file, then Refresh.");
		return false;
	}
	TSet<FString> Names;
	for (const TSharedPtr<FJsonValue>& Value : *Plugins)
	{
		const TSharedPtr<FJsonObject> Plugin = Value && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
		FString Name;
		if (!Plugin || !Plugin->HasTypedField<EJson::String>(TEXT("Name")) || !Plugin->TryGetStringField(TEXT("Name"), Name)
			|| Name.TrimStartAndEnd().IsEmpty() || !Plugin->HasTypedField<EJson::Boolean>(TEXT("Enabled")))
		{
			Error = TEXT("Each Plugins entry needs a name and a boolean Enabled value. Fix the .uproject file, then Refresh.");
			return false;
		}
		if (Names.Contains(Name.ToLower()))
		{
			Error = TEXT("The .uproject contains duplicate plugin references. Resolve them, then Refresh.");
			return false;
		}
		Names.Add(Name.ToLower());
	}
	return true;
}

TSharedPtr<FJsonObject> ReadProjectObject(const FString& ProjectFile, FString& Error)
{
	FString Text;
	if (ProjectFile.IsEmpty() || !ReadProjectText(ProjectFile, Text, Error))
	{
		if (Error.IsEmpty()) Error = TEXT("No .uproject path is available. Open a project, then Refresh.");
		return nullptr;
	}
	// Reuse the pure preflight already used by native settings/storage. Unreal's
	// shared JSON value destruction is recursive, even though parsing is not.
	TSharedPtr<FJsonObject> Object;
	if (!NeoStackNativeChat::IsNativeJsonArgumentSafe(Text, MaxProjectPreferenceBytes)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object) || !Object)
	{
		Error = TEXT("The .uproject contains invalid or excessively nested JSON. Fix the file, then Refresh.");
		return nullptr;
	}
	return ValidatePreferenceFields(Object, Error) ? Object : nullptr;
}

FProjectPreferencesRead ReadPreferenceFields(const FJsonObject& Object)
{
	FProjectPreferencesRead Result;
	Object.TryGetBoolField(TEXT("DisableEnginePluginsByDefault"), Result.bDisableEnginePluginsByDefault);
	const TArray<TSharedPtr<FJsonValue>>* Plugins = nullptr;
	if (Object.TryGetArrayField(TEXT("Plugins"), Plugins))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Plugins)
		{
			const TSharedPtr<FJsonObject> Plugin = Value->AsObject();
			Result.Plugins.Add(Plugin->GetStringField(TEXT("Name")), Plugin->GetBoolField(TEXT("Enabled")));
		}
	}
	Result.bSucceeded = true;
	return Result;
}
}

FProjectPreferencesRead ReadProjectPreferences(const FString& ProjectFile)
{
	FProjectPreferencesRead Result;
	if (const TSharedPtr<FJsonObject> Object = ReadProjectObject(ProjectFile, Result.Error))
	{
		Result = ReadPreferenceFields(*Object);
	}
	return Result;
}

FResolvedProjectPreference ResolveProjectPreference(const FProjectPreferencesRead& Disk,
	const FString& PluginName, bool bDiskDefaultEnabled, const FProjectDescriptor* Editor,
	bool bEditorDirty, bool bEditorDefaultEnabled)
{
	FResolvedProjectPreference Result;
	if (Disk.bSucceeded)
	{
		const bool* Enabled = Disk.Plugins.Find(PluginName);
		Result.Source = Enabled ? EProjectPreferenceSource::ExplicitReference : EProjectPreferenceSource::PluginDefault;
		Result.bEnabled = Enabled ? *Enabled : bDiskDefaultEnabled;
	}
	if (bEditorDirty && Editor)
	{
		const int32 Index = Editor->FindPluginReferenceIndex(PluginName);
		Result.EditorSource = Index == INDEX_NONE ? EProjectPreferenceSource::PluginDefault : EProjectPreferenceSource::ExplicitReference;
		Result.bEditorEnabled = Index == INDEX_NONE ? bEditorDefaultEnabled : Editor->Plugins[Index].bEnabled;
		Result.bHasUnsavedEditorChange = Result.Source == EProjectPreferenceSource::Unknown
			|| Result.Source != Result.EditorSource || Result.bEnabled != Result.bEditorEnabled;
	}
	return Result;
}

FProjectPreferencesWrite WriteProjectPreferences(const FString& ProjectFile,
	const TArray<FString>& PluginNames, bool bEnabled, TFunctionRef<bool()> IsEditorDirty,
	TFunctionRef<bool(const FString&)> ReloadCommittedProject)
{
	FProjectPreferencesWrite Result;
	auto RefuseDirtyEditor = [&]()
	{
		if (!IsEditorDirty()) return false;
		Result.Error = TEXT("Unreal has unsaved project settings. Save or discard them before changing plugin preferences.");
		return true;
	};
	if (RefuseDirtyEditor()) return Result;
	const TSharedPtr<FJsonObject> Object = ReadProjectObject(ProjectFile, Result.Error);
	if (!Object)
	{
		return Result;
	}
	const FProjectPreferencesRead Preferences = ReadPreferenceFields(*Object);
	for (const FString& Name : PluginNames)
	{
		const bool* Existing = Preferences.Plugins.Find(Name);
		Result.bChanged |= !Existing || *Existing != bEnabled;
	}
	if (!Result.bChanged)
	{
		Result.bSucceeded = true;
		return Result;
	}
	if (IFileManager::Get().IsReadOnly(*ProjectFile))
	{
		Result.Error = TEXT("The .uproject file is read-only. Make it writable before changing plugin preferences.");
		return Result;
	}
	// Full engine parsing can enumerate project platform directories. Keep it on
	// explicit changed writes only, where retaining the complete schema matters.
	FProjectDescriptor Descriptor;
	FText DescriptorError;
	if (!Descriptor.Read(*Object, FPaths::GetPath(ProjectFile), DescriptorError))
	{
		Result.Error = DescriptorError.ToString();
		return Result;
	}
	for (const FString& Name : PluginNames)
	{
		const int32 Index = Descriptor.FindPluginReferenceIndex(Name);
		if (Index == INDEX_NONE) Descriptor.Plugins.Add(FPluginReferenceDescriptor(Name, bEnabled));
		else Descriptor.Plugins[Index].bEnabled = bEnabled;
	}
	const FString TempFile = ProjectFile + TEXT(".neostack-integrations-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
	FText SaveError;
	if (!Descriptor.Save(TempFile, SaveError))
	{
		Result.Error = SaveError.ToString();
		IFileManager::Get().Delete(*TempFile, false, false, true);
		return Result;
	}
	const auto Validation = ReadProjectPreferences(TempFile);
	if (!Validation.bSucceeded || RefuseDirtyEditor())
	{
		if (!Validation.bSucceeded) Result.Error = TEXT("Temporary project descriptor failed validation: ") + Validation.Error;
		IFileManager::Get().Delete(*TempFile, false, false, true);
		return Result;
	}
	if (!NeoStackSettingsPersistence::ReplacePreparedSibling(ProjectFile, TempFile))
	{
		Result.Error = TEXT("Project descriptor replacement failed. The previous project file was preserved.");
		IFileManager::Get().Delete(*TempFile, false, false, true);
		return Result;
	}
	Result.bCommitted = true;
	if (RefuseDirtyEditor())
	{
		Result.Error = TEXT("Plugin preferences were saved to disk, but the editor now has unsaved project settings. Its in-memory descriptor was preserved.");
		return Result;
	}
	if (!ReloadCommittedProject(ProjectFile))
	{
		Result.Error = TEXT("Project descriptor was saved but could not be reloaded in memory.");
		return Result;
	}
	Result.bSucceeded = true;
	return Result;
}
}
