#include "Extensions/NeoStackIntegrationCatalog.h"

#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ModuleDescriptor.h"
#include "PluginDescriptor.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace NeoStackIntegrationCatalogPrivate
{
	bool ReadRequiredString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FString& OutValue, FString& OutError)
	{
		if (!Object.IsValid() || !Object->TryGetStringField(Field, OutValue) || OutValue.IsEmpty())
		{
			OutError = FString::Printf(TEXT("Integration manifest entry has an invalid '%s' field."), Field);
			return false;
		}
		return true;
	}

	bool ReadStringArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, TArray<FString>& OutValues, FString& OutError)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Object.IsValid() || !Object->TryGetArrayField(Field, Values) || Values == nullptr)
		{
			OutError = FString::Printf(TEXT("Integration manifest entry is missing array '%s'."), Field);
			return false;
		}

		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			FString StringValue;
			if (!Value.IsValid() || !Value->TryGetString(StringValue) || StringValue.IsEmpty())
			{
				OutError = FString::Printf(TEXT("Integration manifest array '%s' contains an invalid value."), Field);
				return false;
			}
			OutValues.Add(MoveTemp(StringValue));
		}
		return true;
	}
}

bool FNeoStackIntegrationCatalog::Load(FString& OutError)
{
	using namespace NeoStackIntegrationCatalogPrivate;
	Integrations.Reset();
	IntegrationIndexById.Reset();
	ManifestPath.Reset();

	const TSharedPtr<IPlugin> CorePlugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	if (!CorePlugin.IsValid())
	{
		OutError = TEXT("NeoStackAI plugin descriptor is unavailable.");
		return false;
	}

	ManifestPath = FPaths::Combine(CorePlugin->GetBaseDir(), TEXT("Resources/Integrations/Integrations.json"));
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *ManifestPath))
	{
		OutError = FString::Printf(TEXT("Unable to read integration manifest: %s"), *ManifestPath);
		return false;
	}

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = FString::Printf(TEXT("Integration manifest is not valid JSON: %s"), *ManifestPath);
		return false;
	}

	int32 SchemaVersion = 0;
	if (!Root->TryGetNumberField(TEXT("schemaVersion"), SchemaVersion) || SchemaVersion != 1)
	{
		OutError = TEXT("Integration manifest schemaVersion must be 1.");
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (!Root->TryGetArrayField(TEXT("integrations"), Entries) || Entries == nullptr)
	{
		OutError = TEXT("Integration manifest is missing the integrations array.");
		return false;
	}

	for (const TSharedPtr<FJsonValue>& EntryValue : *Entries)
	{
		const TSharedPtr<FJsonObject> Entry = EntryValue.IsValid() ? EntryValue->AsObject() : nullptr;
		FNeoStackIntegrationDescriptor Descriptor;
		FString LegacyModuleName;
		FString ModuleName;
		if (!ReadRequiredString(Entry, TEXT("extensionId"), Descriptor.ExtensionId, OutError)
			|| !ReadRequiredString(Entry, TEXT("legacyPluginName"), Descriptor.LegacyPluginName, OutError)
			|| !ReadRequiredString(Entry, TEXT("legacyModuleName"), LegacyModuleName, OutError)
			|| !ReadRequiredString(Entry, TEXT("moduleName"), ModuleName, OutError)
			|| !ReadRequiredString(Entry, TEXT("moduleType"), Descriptor.ModuleType, OutError)
			|| !ReadRequiredString(Entry, TEXT("metadataPath"), Descriptor.MetadataPath, OutError)
			|| !ReadStringArray(Entry, TEXT("requiredPlugins"), Descriptor.RequiredPlugins, OutError)
			|| !ReadStringArray(Entry, TEXT("requiredIntegrations"), Descriptor.RequiredIntegrations, OutError))
		{
			return false;
		}
		Descriptor.LegacyModuleName = FName(*LegacyModuleName);
		Descriptor.ModuleName = FName(*ModuleName);
		Integrations.Add(MoveTemp(Descriptor));
	}

	if (!Validate(OutError))
	{
		Integrations.Reset();
		return false;
	}

	for (int32 Index = 0; Index < Integrations.Num(); ++Index)
	{
		IntegrationIndexById.Add(Integrations[Index].ExtensionId, Index);
	}
	return true;
}

bool FNeoStackIntegrationCatalog::Validate(FString& OutError) const
{
	const TSharedPtr<IPlugin> CorePlugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	if (!CorePlugin.IsValid())
	{
		OutError = TEXT("NeoStackAI plugin descriptor is unavailable while validating integrations.");
		return false;
	}

	TSet<FName> FoldedDescriptorModules;
	for (const FModuleDescriptor& Module : CorePlugin->GetDescriptor().Modules)
	{
		if (Module.Name.ToString().EndsWith(TEXT("_Integration")))
		{
			FoldedDescriptorModules.Add(Module.Name);
		}
	}
	if (Integrations.Num() != FoldedDescriptorModules.Num())
	{
		OutError = FString::Printf(
			TEXT("Integration manifest must contain exactly one entry per folded module descriptor; found %d entries for %d folded modules."),
			Integrations.Num(), FoldedDescriptorModules.Num());
		return false;
	}

	TSet<FString> Ids;
	TSet<FString> LegacyPlugins;
	TSet<FName> LegacyModules;
	TSet<FName> Modules;
	for (const FNeoStackIntegrationDescriptor& Descriptor : Integrations)
	{
		if (Descriptor.LegacyPluginName == TEXT("NeoStackAI_ACF") || Descriptor.LegacyPluginName == TEXT("NeoStackAI_BlueprintAssist"))
		{
			OutError = FString::Printf(TEXT("Excluded satellite appears in integration manifest: %s"), *Descriptor.LegacyPluginName);
			return false;
		}
		if (Ids.Contains(Descriptor.ExtensionId) || LegacyPlugins.Contains(Descriptor.LegacyPluginName)
			|| LegacyModules.Contains(Descriptor.LegacyModuleName) || Modules.Contains(Descriptor.ModuleName))
		{
			OutError = FString::Printf(TEXT("Duplicate integration identity in manifest: %s"), *Descriptor.ExtensionId);
			return false;
		}
		if (!Descriptor.ModuleName.ToString().EndsWith(TEXT("_Integration")))
		{
			OutError = FString::Printf(TEXT("Folded module name lacks _Integration suffix: %s"), *Descriptor.ModuleName.ToString());
			return false;
		}
		if (!FoldedDescriptorModules.Contains(Descriptor.ModuleName))
		{
			OutError = FString::Printf(TEXT("Integration manifest module is absent from the plugin descriptor: %s"),
				*Descriptor.ModuleName.ToString());
			return false;
		}
		if (Descriptor.ModuleType != TEXT("Editor") && Descriptor.ModuleType != TEXT("EditorNoCommandlet"))
		{
			OutError = FString::Printf(TEXT("Unsupported folded module type '%s' for %s."), *Descriptor.ModuleType, *Descriptor.ExtensionId);
			return false;
		}
		Ids.Add(Descriptor.ExtensionId);
		LegacyPlugins.Add(Descriptor.LegacyPluginName);
		LegacyModules.Add(Descriptor.LegacyModuleName);
		Modules.Add(Descriptor.ModuleName);
	}

	for (const FNeoStackIntegrationDescriptor& Descriptor : Integrations)
	{
		for (const FString& Dependency : Descriptor.RequiredIntegrations)
		{
			if (!Ids.Contains(Dependency) || Dependency == Descriptor.ExtensionId)
			{
				OutError = FString::Printf(TEXT("Invalid integration dependency '%s' on %s."), *Dependency, *Descriptor.ExtensionId);
				return false;
			}
		}
	}
	return true;
}

const FNeoStackIntegrationDescriptor* FNeoStackIntegrationCatalog::Find(const FString& ExtensionId) const
{
	const int32* Index = IntegrationIndexById.Find(ExtensionId);
	return Index ? &Integrations[*Index] : nullptr;
}
