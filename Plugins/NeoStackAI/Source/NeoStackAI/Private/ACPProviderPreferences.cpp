// Copyright 2026 Betide Studio. All Rights Reserved.
#include "ACPSettings.h"
#include "NeoStackPaths.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "JsonObjectConverter.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/SecureHash.h"
#include "Misc/ScopeExit.h"

namespace ACPProviderPreferencesPrivate
{
FString ProviderPath(const FString& Override) { return Override.IsEmpty() ? FNeoStackPaths::GetUserDataRoot() / TEXT("providers.json") : Override; }
FString Digest(const FString& Value) { FTCHARToUTF8 Utf8(*Value); FSHAHash Hash; FSHA1::HashBuffer(Utf8.Get(), Utf8.Length(), Hash.Hash); return Hash.ToString(); }
bool ValidIdentities(const TArray<FChatProviderSettings>& Providers, const TArray<FUserChatProvider>& Custom)
{
	TSet<FString> Ids;
	for (const auto& P : Providers) { if (P.ProviderId.TrimStartAndEnd().IsEmpty() || Ids.Contains(P.ProviderId)) return false; Ids.Add(P.ProviderId); }
	Ids.Reset();
	for (const auto& P : Custom)
	{
		if (P.Id.TrimStartAndEnd().IsEmpty() || Ids.Contains(P.Id) || P.DisplayName.TrimStartAndEnd().IsEmpty() || P.BaseUrl.TrimStartAndEnd().IsEmpty()) return false;
		Ids.Add(P.Id); TSet<FString> Models;
		for (const auto& M : P.StaticModels) { if (M.ModelId.TrimStartAndEnd().IsEmpty() || Models.Contains(M.ModelId)) return false; Models.Add(M.ModelId); }
	}
	return true;
}
template<typename T> TArray<TSharedPtr<FJsonValue>> Encode(const TArray<T>& Rows)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const auto& Row : Rows) Values.Add(MakeShared<FJsonValueObject>(FJsonObjectConverter::UStructToJsonObject(Row)));
	return Values;
}
template<typename T> bool HasSchema(const TSharedPtr<FJsonObject>& Object)
{
	const auto Schema = FJsonObjectConverter::UStructToJsonObject(T{});
	if (!Object || !Schema) return false;
	for (const auto& Field : Schema->Values)
	{
		const auto* Value = Object->Values.Find(Field.Key);
		if (!Value || !Value->IsValid() || (*Value)->Type != Field.Value->Type) return false;
	}
	return true;
}
bool ValidNested(const FChatProviderSettings&, const TSharedPtr<FJsonObject>&) { return true; }
bool ValidNested(const FUserChatProvider&, const TSharedPtr<FJsonObject>& Object)
{
	const TArray<TSharedPtr<FJsonValue>>* Models = nullptr;
	if (!Object->TryGetArrayField(TEXT("staticModels"), Models)) return false;
	for (const auto& Model : *Models) if (!Model || Model->Type != EJson::Object || !HasSchema<FChatModelEntry>(Model->AsObject())) return false;
	return true;
}
template<typename T> bool Decode(const TSharedPtr<FJsonObject>& Root, const FString& Key, TArray<T>& Rows)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Root->TryGetArrayField(Key, Values)) return false;
	for (const auto& Value : *Values)
	{
		T Row;
		if (!Value || Value->Type != EJson::Object || !HasSchema<T>(Value->AsObject()) || !ValidNested(Row, Value->AsObject())
			|| !FJsonObjectConverter::JsonObjectToUStruct(Value->AsObject().ToSharedRef(), &Row, 0, 0, true)) return false;
		Rows.Add(MoveTemp(Row));
	}
	return true;
}
}
bool UACPSettings::SaveProviderPreferencesChecked(FString& Error, const FString& OverridePath)
{
	using namespace ACPProviderPreferencesPrivate;
	check(IsInGameThread());
	bool bPublish = false;
	// Declare before the file lock so observers can safely read/reload after it releases.
	ON_SCOPE_EXIT { if (bPublish) OnChatProviderConfigurationChanged.Broadcast(); };
	Error.Reset();
	if (bProviderPreferencesBlocked) { Error = TEXT("Existing provider settings could not be read. Repair that file before saving changes."); ProviderPersistenceError = Error; return false; }
	const FString Path = ProviderPath(OverridePath.IsEmpty() ? ProviderPreferencesPathOverride : OverridePath);
	FSystemWideCriticalSection Lock(TEXT("NeoStackProviderPreferences"), FTimespan::Zero());
	if (!Lock.IsValid()) { Error = TEXT("Another editor is updating provider settings. Retry shortly."); ProviderPersistenceError = Error; return false; }
	const bool Exists = IFileManager::Get().FileExists(*Path);
	FString CurrentDigest;
	if (Exists)
	{
		FString ExistingJson; TSharedPtr<FJsonObject> Existing; double Version = 0;
		TArray<FChatProviderSettings> ExistingProviders; TArray<FUserChatProvider> ExistingCustom;
		if (!FFileHelper::LoadFileToString(ExistingJson, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ExistingJson), Existing)
			|| !Existing || !Existing->TryGetNumberField(TEXT("version"), Version) || Version != 1
			|| !Decode(Existing, TEXT("providers"), ExistingProviders) || !Decode(Existing, TEXT("customProviders"), ExistingCustom) || !ValidIdentities(ExistingProviders, ExistingCustom))
		{
			Error = TEXT("Existing provider settings are unreadable or invalid. Changes were not saved."); ProviderPersistenceError = Error; bProviderPreferencesBlocked = true; return false;
		}
		CurrentDigest = Digest(ExistingJson);
	}
	if ((Exists && !bProviderSnapshotObserved) || (bProviderSnapshotObserved && (Exists != bProviderSnapshotExisted || (Exists && CurrentDigest != ProviderLoadedDigest))))
	{
		Error = TEXT("Provider settings changed in another editor. Reload provider settings before retrying."); ProviderPersistenceError = Error; return false;
	}
	if (!ValidIdentities(ChatProviders, UserChatProviders)) { Error = TEXT("Provider settings contain invalid or duplicate identities."); ProviderPersistenceError = Error; return false; }
	auto Root = MakeShared<FJsonObject>(); Root->SetNumberField(TEXT("version"), 1);
	Root->SetArrayField(TEXT("providers"), Encode(ChatProviders)); Root->SetArrayField(TEXT("customProviders"), Encode(UserChatProviders));
	FString Json; auto Writer = TJsonWriterFactory<>::Create(&Json);
	const bool Ok = FJsonSerializer::Serialize(Root, Writer) && NeoStackSettingsPersistence::WriteChecked(Path, Json, Error);
	ProviderPersistenceError = Error;
	if (Ok) { bProviderSnapshotObserved = true; bProviderSnapshotExisted = true; ProviderLoadedDigest = Digest(Json); bPublish = true; }
	return Ok;
}
bool UACPSettings::LoadProviderPreferencesChecked(FString& Error, const FString& OverridePath)
{
	using namespace ACPProviderPreferencesPrivate;
	check(IsInGameThread());
	bool bPublish = false;
	// Declare before the file lock so observers can safely read/reload after it releases.
	ON_SCOPE_EXIT { if (bPublish) OnChatProviderConfigurationChanged.Broadcast(); };
	Error.Reset(); const FString Path = ProviderPath(OverridePath.IsEmpty() ? ProviderPreferencesPathOverride : OverridePath);
	FSystemWideCriticalSection Lock(TEXT("NeoStackProviderPreferences"), FTimespan::Zero());
	if (!Lock.IsValid()) { Error = TEXT("Another editor is updating provider settings. Retry shortly."); ProviderPersistenceError = Error; return false; }
	if (!IFileManager::Get().FileExists(*Path)) { bProviderPreferencesBlocked = false; ProviderPersistenceError.Reset(); bProviderSnapshotObserved = true; bProviderSnapshotExisted = false; ProviderLoadedDigest.Reset(); bPublish = true; return true; }
	FString Json; TSharedPtr<FJsonObject> Root;
	double Version = 0;
	TArray<FChatProviderSettings> Providers; TArray<FUserChatProvider> Custom;
	if (!FFileHelper::LoadFileToString(Json, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root)
		|| !Root || !Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 || !Decode(Root, TEXT("providers"), Providers) || !Decode(Root, TEXT("customProviders"), Custom) || !ValidIdentities(Providers, Custom))
	{
		Error = TEXT("Provider settings are unreadable or invalid; saving is disabled to preserve the file.");
		ProviderPersistenceError = Error; bProviderPreferencesBlocked = true; return false;
	}
	ChatProviders = MoveTemp(Providers); UserChatProviders = MoveTemp(Custom);
	bProviderSnapshotObserved = true; bProviderSnapshotExisted = true; ProviderLoadedDigest = Digest(Json);
	bProviderPreferencesBlocked = false; ProviderPersistenceError.Reset(); bPublish = true; return true;
}
