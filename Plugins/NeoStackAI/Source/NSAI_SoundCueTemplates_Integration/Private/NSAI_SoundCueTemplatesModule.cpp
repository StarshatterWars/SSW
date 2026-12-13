#ifndef WITH_NSAI_SOUNDCUETEMPLATES_INTEGRATION
#define WITH_NSAI_SOUNDCUETEMPLATES_INTEGRATION 0
#endif
#if WITH_NSAI_SOUNDCUETEMPLATES_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Misc/PackageName.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundWave.h"
#include "SoundCueTemplate.h"
#include "SoundCueTemplateFactory.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* SoundCueTemplatesExtensionId = TEXT("neostack.sound-cue-templates");

	TMap<FString, FString> BuildSoundCueTemplateAssetAliases()
	{
		return {
			{ TEXT("soundcuecontainer"), TEXT("/Script/SoundCueTemplates.SoundCueContainer") },
			{ TEXT("sound_cue_container"), TEXT("/Script/SoundCueTemplates.SoundCueContainer") },
			{ TEXT("soundcuedistancecrossfade"), TEXT("/Script/SoundCueTemplates.SoundCueDistanceCrossfade") },
			{ TEXT("sound_cue_distance_crossfade"), TEXT("/Script/SoundCueTemplates.SoundCueDistanceCrossfade") }
		};
	}

	TArray<FString> BuildSoundCueTemplateAssetAliasNames()
	{
		TArray<FString> Names;
		for (const TPair<FString, FString>& Pair : BuildSoundCueTemplateAssetAliases())
		{
			Names.Add(Pair.Key);
		}
		return Names;
	}

	FNeoStackExtensionDescriptor BuildSoundCueTemplatesDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = SoundCueTemplatesExtensionId;
		Descriptor.DisplayName = TEXT("Sound Cue Templates");
		Descriptor.ModuleName = TEXT("NSAI_SoundCueTemplates_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE Sound Cue Template assets.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("soundcue"), TEXT("templates") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	USoundCueTemplate* LoadSoundCueTemplateAsset(const FString& AssetPath, FLuaSessionData& Session)
	{
		UObject* Loaded = StaticLoadObject(UObject::StaticClass(), nullptr, *AssetPath);
		USoundCueTemplate* Template = Cast<USoundCueTemplate>(Loaded);
		if (!Template)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.copy_to_sound_cue -> '%s' is not a SoundCueTemplate"), *AssetPath));
			return nullptr;
		}
		return Template;
	}

	bool SplitAssetPath(const FString& AssetPath, FString& OutPackageName, FString& OutAssetName, FLuaSessionData& Session)
	{
		if (!AssetPath.StartsWith(TEXT("/")))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.copy_to_sound_cue -> asset path '%s' must be a long package path"), *AssetPath));
			return false;
		}

		OutPackageName = AssetPath;
		OutAssetName = FPackageName::GetLongPackageAssetName(OutPackageName);
		if (OutAssetName.IsEmpty() || !FPackageName::IsValidLongPackageName(OutPackageName))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.copy_to_sound_cue -> invalid output asset path '%s'"), *AssetPath));
			return false;
		}

		return true;
	}

	sol::table BuildCopiedCueInfo(sol::state_view Lua, const FString& AssetPath, USoundCue* Cue)
	{
		sol::table Info = Lua.create_table();
		Info["path"] = TCHAR_TO_UTF8(*AssetPath);
		Info["object_path"] = Cue ? TCHAR_TO_UTF8(*Cue->GetPathName()) : "";
		Info["class"] = Cue ? TCHAR_TO_UTF8(*Cue->GetClass()->GetName()) : "";
		Info["node_count"] = Cue ? Cue->AllNodes.Num() : 0;
		Info["first_node_class"] = Cue && Cue->FirstNode ? TCHAR_TO_UTF8(*Cue->FirstNode->GetClass()->GetName()) : "";
		return Info;
	}

	sol::table BuildTemplateCreateInfo(sol::state_view Lua, const FString& AssetPath, USoundCueTemplate* Template, const FString& FactoryDefaultName, int32 RequestedWaveCount)
	{
		sol::table Info = Lua.create_table();
		Info["path"] = TCHAR_TO_UTF8(*AssetPath);
		Info["object_path"] = Template ? TCHAR_TO_UTF8(*Template->GetPathName()) : "";
		Info["class"] = Template ? TCHAR_TO_UTF8(*Template->GetClass()->GetName()) : "";
		Info["factory_default_name"] = TCHAR_TO_UTF8(*FactoryDefaultName);
		Info["requested_wave_count"] = RequestedWaveCount;
		Info["node_count"] = Template ? Template->AllNodes.Num() : 0;
		Info["first_node_class"] = Template && Template->FirstNode ? TCHAR_TO_UTF8(*Template->FirstNode->GetClass()->GetName()) : "";
		return Info;
	}

	void BindSoundCueTemplatesLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("sound_cue_templates", [&Lua, &Session]()
		{
			sol::table Api = Lua.create_table();

			Api["copy_to_sound_cue"] = [&Session](sol::table, const std::string& TemplatePathArg, const std::string& OutputPathArg, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString TemplatePath(UTF8_TO_TCHAR(TemplatePathArg.c_str()));
				const FString OutputPath(UTF8_TO_TCHAR(OutputPathArg.c_str()));

				USoundCueTemplate* Template = LoadSoundCueTemplateAsset(TemplatePath, Session);
				if (!Template)
				{
					return sol::make_object(LuaView, sol::lua_nil);
				}

				FString PackageName;
				FString AssetName;
				if (!SplitAssetPath(OutputPath, PackageName, AssetName, Session))
				{
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const FString OutputObjectPath = FString::Printf(TEXT("%s.%s"), *OutputPath, *AssetName);
				if (StaticFindObject(nullptr, nullptr, *OutputObjectPath))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.copy_to_sound_cue -> output asset '%s' already exists"), *OutputPath));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UPackage* Package = CreatePackage(*PackageName);
				if (!Package)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.copy_to_sound_cue -> failed to create package '%s'"), *PackageName));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				USoundCueTemplateCopyFactory* Factory = NewObject<USoundCueTemplateCopyFactory>(GetTransientPackage());
				if (!Factory)
				{
					Session.Log(TEXT("[FAIL] sound_cue_templates.copy_to_sound_cue -> failed to create copy factory"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				Factory->SoundCueTemplate = Template;

				UObject* Created = Factory->FactoryCreateNew(USoundCue::StaticClass(), Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn);
				USoundCue* CreatedCue = Cast<USoundCue>(Created);
				if (!CreatedCue)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.copy_to_sound_cue -> factory failed for '%s'"), *OutputPath));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				CreatedCue->SetFlags(RF_Transactional);
				CreatedCue->MarkPackageDirty();
				FAssetRegistryModule::AssetCreated(CreatedCue);
				Package->MarkPackageDirty();

				return sol::make_object(LuaView, BuildCopiedCueInfo(LuaView, OutputPath, CreatedCue));
			};

			Api["create_template"] = [&Session](sol::table, const std::string& OutputPathArg, sol::table Options, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString OutputPath(UTF8_TO_TCHAR(OutputPathArg.c_str()));

				FString PackageName;
				FString AssetName;
				if (!SplitAssetPath(OutputPath, PackageName, AssetName, Session))
				{
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const FString OutputObjectPath = FString::Printf(TEXT("%s.%s"), *OutputPath, *AssetName);
				if (StaticFindObject(nullptr, nullptr, *OutputObjectPath))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.create_template -> output asset '%s' already exists"), *OutputPath));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const std::string ClassPathArg = Options.get_or<std::string>("class", "");
				if (ClassPathArg.empty())
				{
					Session.Log(TEXT("[FAIL] sound_cue_templates.create_template -> options.class is required"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UClass* TemplateClass = LoadClass<USoundCueTemplate>(nullptr, UTF8_TO_TCHAR(ClassPathArg.c_str()));
				if (!TemplateClass || !TemplateClass->IsChildOf(USoundCueTemplate::StaticClass()) || TemplateClass->HasAnyClassFlags(CLASS_Abstract))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.create_template -> '%s' is not a concrete SoundCueTemplate class"), UTF8_TO_TCHAR(ClassPathArg.c_str())));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				USoundCueTemplateFactory* Factory = NewObject<USoundCueTemplateFactory>(GetTransientPackage());
				if (!Factory)
				{
					Session.Log(TEXT("[FAIL] sound_cue_templates.create_template -> failed to create factory"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				Factory->SoundCueTemplateClass = TemplateClass;

				if (sol::object WavesObject = Options["waves"]; WavesObject.is<sol::table>())
				{
					sol::table Waves = WavesObject.as<sol::table>();
					for (int Index = 1; ; ++Index)
					{
						sol::object Entry = Waves[Index];
						if (!Entry.valid() || Entry.get_type() == sol::type::lua_nil)
						{
							break;
						}
						if (!Entry.is<std::string>())
						{
							Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.create_template -> waves[%d] must be an asset path"), Index));
							return sol::make_object(LuaView, sol::lua_nil);
						}

						const std::string WavePathArg = Entry.as<std::string>();
						USoundWave* Wave = LoadObject<USoundWave>(nullptr, UTF8_TO_TCHAR(WavePathArg.c_str()));
						if (!Wave)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.create_template -> wave '%s' was not found"), UTF8_TO_TCHAR(WavePathArg.c_str())));
							return sol::make_object(LuaView, sol::lua_nil);
						}
						Factory->SoundWaves.Add(Wave);
					}
				}

				const FString FactoryDefaultName = Factory->GetDefaultNewAssetName();

				UPackage* Package = CreatePackage(*PackageName);
				if (!Package)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.create_template -> failed to create package '%s'"), *PackageName));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UObject* Created = Factory->FactoryCreateNew(USoundCueTemplate::StaticClass(), Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn);
				USoundCueTemplate* CreatedTemplate = Cast<USoundCueTemplate>(Created);
				if (!CreatedTemplate)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] sound_cue_templates.create_template -> factory failed for '%s'"), *OutputPath));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				CreatedTemplate->SetFlags(RF_Transactional);
				CreatedTemplate->MarkPackageDirty();
				FAssetRegistryModule::AssetCreated(CreatedTemplate);
				Package->MarkPackageDirty();

				return sol::make_object(LuaView, BuildTemplateCreateInfo(LuaView, OutputPath, CreatedTemplate, FactoryDefaultName, Factory->SoundWaves.Num()));
			};

			return Api;
		});
	}
}

class FNSAI_SoundCueTemplatesModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildSoundCueTemplateAssetAliases());
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildSoundCueTemplatesDescriptor());
		Registrar.RegisterLuaBinding(
			SoundCueTemplatesExtensionId,
			TEXT("SoundCueTemplates"),
			{
				{ TEXT("sound_cue_templates()"), TEXT("Return Sound Cue Template editor factory helpers."), TEXT("table") },
				{ TEXT("sound_cue_templates():copy_to_sound_cue(template_path, output_path)"), TEXT("Create a plain USoundCue by driving USoundCueTemplateCopyFactory."), TEXT("copy info or nil") },
				{ TEXT("sound_cue_templates():create_template(output_path, { class, waves? })"), TEXT("Create a SoundCueTemplate by driving USoundCueTemplateFactory, including selected SoundWave inputs."), TEXT("create info or nil") }
			},
			FLuaBindingFunc::CreateStatic(&BindSoundCueTemplatesLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(SoundCueTemplatesExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildSoundCueTemplateAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_SoundCueTemplatesModule, NSAI_SoundCueTemplates_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAISoundCueTemplatesIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAISoundCueTemplatesIntegrationUnavailableModule, NSAI_SoundCueTemplates_Integration)
#endif
