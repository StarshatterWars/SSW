// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Extensions/NeoStackExtensionUIMetadata.h"

#include "NeoStackAIModule.h"

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace NeoStackExtensionUIMetadataPrivate
{
bool ReadRequiredString(const TSharedPtr<FJsonObject>& Root, const TCHAR* Field, FString& OutValue)
{
	return Root.IsValid() && Root->HasTypedField<EJson::String>(Field) && Root->TryGetStringField(Field, OutValue) && !OutValue.TrimStartAndEnd().IsEmpty();
}

bool ReadRequiredStringArray(const TSharedPtr<FJsonObject>& Root, const TCHAR* Field, TArray<FString>& OutValues)
{
	if (!Root.IsValid())
	{
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Root->TryGetArrayField(Field, Values) || !Values)
	{
		return false;
	}

	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		FString Text;
		if (!Value.IsValid() || Value->Type != EJson::String || !Value->TryGetString(Text) || Text.TrimStartAndEnd().IsEmpty()) return false;
		OutValues.Add(Text);
	}

	return OutValues.Num() > 0;
}

bool IsKnownDomain(const FString& Domain)
{
	static const TSet<FString> KnownDomains = {
		TEXT("recommended"),
		TEXT("animation"),
		TEXT("ai"),
		TEXT("vfx"),
		TEXT("world"),
		TEXT("input"),
		TEXT("pipeline"),
		TEXT("audio"),
		TEXT("dmx"),
		TEXT("motion-design"),
	};
	return KnownDomains.Contains(Domain);
}
}

bool FNeoStackExtensionUIMetadataLoader::LoadFromPluginDir(
	const FString& PluginName,
	const FString& BaseDir,
	FNeoStackExtensionUIMetadata& OutMetadata)
{
	const FString MetadataPath = FPaths::Combine(BaseDir, TEXT("Resources"), TEXT("ExtensionUI.json"));
	return LoadFromFile(PluginName, MetadataPath, OutMetadata);
}

bool FNeoStackExtensionUIMetadataLoader::LoadFromFile(
	const FString& OwnerName,
	const FString& MetadataPath,
	FNeoStackExtensionUIMetadata& OutMetadata)
{
	OutMetadata = FNeoStackExtensionUIMetadata();

	if (!FPaths::FileExists(MetadataPath))
	{
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("Extension UI metadata missing for %s at %s"),
			*OwnerName,
			*MetadataPath);
		return false;
	}

	FString RawJson;
	if (!FFileHelper::LoadFileToString(RawJson, *MetadataPath))
	{
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("Extension UI metadata could not be read for %s at %s"),
			*OwnerName,
			*MetadataPath);
		return false;
	}

	FString Error;
	if (!ParseJson(RawJson, OutMetadata, Error))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("Extension UI metadata invalid for %s at %s: %s"),
			*OwnerName, *MetadataPath, *Error);
		return false;
	}
	return true;
}

bool FNeoStackExtensionUIMetadataLoader::ParseJson(
	const FString& RawJson,
	FNeoStackExtensionUIMetadata& OutMetadata,
	FString& OutError)
{
	using namespace NeoStackExtensionUIMetadataPrivate;
	OutMetadata = FNeoStackExtensionUIMetadata();
	OutError.Reset();
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RawJson), Root) || !Root.IsValid())
	{
		OutError = TEXT("Expected a valid JSON object.");
		return false;
	}
	// Keep the runtime contract aligned with ExtensionUI.schema.json, including
	// optional authoring annotations shipped by folded integration metadata.
	static const TSet<FString> Fields = {
		TEXT("schemaVersion"), TEXT("domain"), TEXT("domainLabel"), TEXT("sortOrder"),
		TEXT("agentSummary"), TEXT("enablesAgentTo"), TEXT("whenToEnable"), TEXT("isRecommended"),
		TEXT("isBetaVersion"), TEXT("isExperimentalVersion"), TEXT("$schema"), TEXT("name")
	};
	for (const auto& Field : Root->Values)
	{
		// UE 5.8 stores JSON keys as FSharedString; dereferencing works with
		// both that representation and the FString keys used by older engines.
		if (!Fields.Contains(FString(*Field.Key)))
		{
			OutError = FString::Printf(TEXT("Unknown metadata field '%s'."), *Field.Key);
			return false;
		}
	}
	double Version = 0;
	if (!Root->HasTypedField<EJson::Number>(TEXT("schemaVersion")) || !Root->TryGetNumberField(TEXT("schemaVersion"), Version) || Version != 1.0)
	{
		OutError = TEXT("schemaVersion must be the integer 1.");
		return false;
	}
	FNeoStackExtensionUIMetadata Parsed;
	for (const auto& Field : {
		TPair<const TCHAR*, FString*>(TEXT("domain"), &Parsed.Domain),
		TPair<const TCHAR*, FString*>(TEXT("domainLabel"), &Parsed.DomainLabel),
		TPair<const TCHAR*, FString*>(TEXT("agentSummary"), &Parsed.AgentSummary),
		TPair<const TCHAR*, FString*>(TEXT("whenToEnable"), &Parsed.WhenToEnable) })
	{
		if (!ReadRequiredString(Root, Field.Key, *Field.Value))
		{
			OutError = FString::Printf(TEXT("Required field '%s' must be a nonempty string."), Field.Key);
			return false;
		}
	}
	if (!IsKnownDomain(Parsed.Domain))
	{
		OutError = FString::Printf(TEXT("Unknown integration domain '%s'."), *Parsed.Domain);
		return false;
	}
	if (!ReadRequiredStringArray(Root, TEXT("enablesAgentTo"), Parsed.EnablesAgentTo))
	{
		OutError = TEXT("enablesAgentTo must contain only nonempty strings and at least one capability.");
		return false;
	}
	double SortOrder = 0;
	if (!Root->HasTypedField<EJson::Number>(TEXT("sortOrder")) || !Root->TryGetNumberField(TEXT("sortOrder"), SortOrder) || !FMath::IsFinite(SortOrder)
		|| SortOrder < 0 || SortOrder > MAX_int32 || FMath::FloorToDouble(SortOrder) != SortOrder)
	{
		OutError = TEXT("sortOrder must be a nonnegative 32-bit integer.");
		return false;
	}
	Parsed.SortOrder = static_cast<int32>(SortOrder);
	if (!Root->HasTypedField<EJson::Boolean>(TEXT("isRecommended")) || !Root->TryGetBoolField(TEXT("isRecommended"), Parsed.bIsRecommended))
	{
		OutError = TEXT("isRecommended must be a boolean.");
		return false;
	}
	for (const TCHAR* Field : {TEXT("isBetaVersion"), TEXT("isExperimentalVersion")})
	{
		bool Value = false;
		if (Root->HasField(Field) && (!Root->HasTypedField<EJson::Boolean>(Field) || !Root->TryGetBoolField(Field, Value)))
		{
			OutError = FString::Printf(TEXT("Optional field '%s' must be a boolean."), Field);
			return false;
		}
	}
	for (const TCHAR* Field : {TEXT("$schema"), TEXT("name")})
	{
		FString Value;
		if (Root->HasField(Field) && !ReadRequiredString(Root, Field, Value))
		{
			OutError = FString::Printf(TEXT("Optional field '%s' must be a nonempty string."), Field);
			return false;
		}
	}
	Parsed.bHasMetadata = true;
	OutMetadata = MoveTemp(Parsed);
	return true;
}
