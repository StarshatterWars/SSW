#ifndef WITH_NSAI_DMMEDIABRIDGE_INTEGRATION
#define WITH_NSAI_DMMEDIABRIDGE_INTEGRATION 0
#endif
#if WITH_NSAI_DMMEDIABRIDGE_INTEGRATION
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaStr.h"

#include "Components/DMMaterialLayer.h"
#include "Components/DMMaterialSlot.h"
#include "Components/DMMaterialStage.h"
#include "Components/DMMaterialStageBlend.h"
#include "Components/DMMaterialStageThroughputLayerBlend.h"
#include "Components/DMMaterialSubStage.h"
#include "Components/MaterialStageExpressions/DMMSETextureSample.h"
#include "Components/MaterialStageInputs/DMMSIExpression.h"
#include "Components/MaterialStageInputs/DMMSIThroughput.h"
#include "Components/MaterialStageInputs/DMMSIValue.h"
#include "Containers/SharedString.h"
#include "DMMaterialValueMediaStream.h"
#include "DMMaterialValueMediaStreamDynamic.h"
#include "DMDefs.h"
#include "Editor.h"
#include "Engine/World.h"
#include "FileMediaSource.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "IMediaStreamPlayer.h"
#include "Material/DynamicMaterialInstance.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "MediaPlayer.h"
#include "MediaStreamActor.h"
#include "MediaStreamComponent.h"
#include "MediaStream.h"
#include "MediaStreamPlayerConfig.h"
#include "MediaStreamSource.h"
#include "MediaStreamSourceBlueprintLibrary.h"
#include "MediaStreamTextureConfig.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "Model/DynamicMaterialModelEditorOnlyData.h"
#include "Model/DynamicMaterialModelDynamic.h"
#include "Model/DynamicMaterialModel.h"
#include "ScopedTransaction.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Utils/DMJsonUtils.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	UWorld* GetEditorWorld()
	{
		if (!GEditor)
		{
			return nullptr;
		}
		return GEditor->GetEditorWorldContext().World();
	}

	UDynamicMaterialInstance* ResolveDynamicMaterial(sol::table AssetObj)
	{
		sol::object PathObj = AssetObj["path"];
		if (!PathObj.valid() || PathObj == sol::lua_nil || !PathObj.is<std::string>())
		{
			return nullptr;
		}
		return NeoLuaAsset::Resolve<UDynamicMaterialInstance>(NeoLuaStr::ToFString(PathObj.as<std::string>()));
	}

	UDynamicMaterialModelEditorOnlyData* GetEditorOnlyData(UDynamicMaterialInstance* Instance)
	{
		return Instance ? UDynamicMaterialModelEditorOnlyData::Get(Instance) : nullptr;
	}

	const TCHAR* PropertyToString(EDMMaterialPropertyType Property)
	{
		switch (Property)
		{
		case EDMMaterialPropertyType::BaseColor: return TEXT("BaseColor");
		case EDMMaterialPropertyType::EmissiveColor: return TEXT("EmissiveColor");
		case EDMMaterialPropertyType::Opacity: return TEXT("Opacity");
		case EDMMaterialPropertyType::OpacityMask: return TEXT("OpacityMask");
		case EDMMaterialPropertyType::Roughness: return TEXT("Roughness");
		case EDMMaterialPropertyType::Specular: return TEXT("Specular");
		case EDMMaterialPropertyType::Metallic: return TEXT("Metallic");
		case EDMMaterialPropertyType::Normal: return TEXT("Normal");
		case EDMMaterialPropertyType::PixelDepthOffset: return TEXT("PixelDepthOffset");
		case EDMMaterialPropertyType::WorldPositionOffset: return TEXT("WorldPositionOffset");
		case EDMMaterialPropertyType::AmbientOcclusion: return TEXT("AmbientOcclusion");
		case EDMMaterialPropertyType::Anisotropy: return TEXT("Anisotropy");
		case EDMMaterialPropertyType::Refraction: return TEXT("Refraction");
		case EDMMaterialPropertyType::Tangent: return TEXT("Tangent");
		case EDMMaterialPropertyType::Custom1: return TEXT("Custom1");
		case EDMMaterialPropertyType::Custom2: return TEXT("Custom2");
		case EDMMaterialPropertyType::Custom3: return TEXT("Custom3");
		case EDMMaterialPropertyType::Custom4: return TEXT("Custom4");
		case EDMMaterialPropertyType::Displacement: return TEXT("Displacement");
		case EDMMaterialPropertyType::SubsurfaceColor: return TEXT("SubsurfaceColor");
		case EDMMaterialPropertyType::SurfaceThickness: return TEXT("SurfaceThickness");
		default: return TEXT("None");
		}
	}

	bool ParseMaterialProperty(const FString& InValue, EDMMaterialPropertyType& OutProperty)
	{
		const FString Value = InValue.Replace(TEXT("_"), TEXT("")).Replace(TEXT(" "), TEXT(""));
		if (Value.Equals(TEXT("basecolor"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("base"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::BaseColor; return true; }
		if (Value.Equals(TEXT("emissivecolor"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("emissive"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::EmissiveColor; return true; }
		if (Value.Equals(TEXT("opacity"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Opacity; return true; }
		if (Value.Equals(TEXT("opacitymask"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("mask"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::OpacityMask; return true; }
		if (Value.Equals(TEXT("roughness"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Roughness; return true; }
		if (Value.Equals(TEXT("specular"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Specular; return true; }
		if (Value.Equals(TEXT("metallic"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Metallic; return true; }
		if (Value.Equals(TEXT("normal"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Normal; return true; }
		if (Value.Equals(TEXT("ambientocclusion"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("ao"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::AmbientOcclusion; return true; }
		if (Value.Equals(TEXT("worldpositionoffset"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("wpo"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::WorldPositionOffset; return true; }
		if (Value.Equals(TEXT("pixeldepthoffset"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("pdo"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::PixelDepthOffset; return true; }
		if (Value.Equals(TEXT("anisotropy"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Anisotropy; return true; }
		if (Value.Equals(TEXT("refraction"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Refraction; return true; }
		if (Value.Equals(TEXT("tangent"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Tangent; return true; }
		if (Value.Equals(TEXT("displacement"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::Displacement; return true; }
		if (Value.Equals(TEXT("subsurfacecolor"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("subsurface"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::SubsurfaceColor; return true; }
		if (Value.Equals(TEXT("surfacethickness"), ESearchCase::IgnoreCase)) { OutProperty = EDMMaterialPropertyType::SurfaceThickness; return true; }
		return false;
	}

	UDMMaterialSlot* ResolveSlot(UDynamicMaterialModelEditorOnlyData* EditorData, EDMMaterialPropertyType Property, bool bCreate)
	{
		if (!EditorData)
		{
			return nullptr;
		}
		UDMMaterialSlot* Slot = EditorData->GetSlotForMaterialProperty(Property);
		if (!Slot && bCreate)
		{
			Slot = EditorData->AddSlotForMaterialProperty(Property);
		}
		return Slot;
	}

	void RequestBuildAndDirty(UDynamicMaterialInstance* Instance, UDynamicMaterialModelEditorOnlyData* EditorData)
	{
		if (EditorData)
		{
			EditorData->RequestMaterialBuild(EDMBuildRequestType::Preview);
		}
		if (Instance)
		{
			Instance->MarkPackageDirty();
		}
	}

	bool ReadBool(sol::table Options, const char* Key, bool& OutValue)
	{
		sol::object ValueObj = Options[Key];
		if (!ValueObj.valid() || ValueObj == sol::lua_nil || !ValueObj.is<bool>())
		{
			return false;
		}
		OutValue = ValueObj.as<bool>();
		return true;
	}

	bool ReadFloat(sol::table Options, const char* Key, float& OutValue)
	{
		sol::object ValueObj = Options[Key];
		if (!ValueObj.valid() || ValueObj == sol::lua_nil)
		{
			return false;
		}
		if (ValueObj.is<double>())
		{
			OutValue = static_cast<float>(ValueObj.as<double>());
			return true;
		}
		if (ValueObj.is<int32>())
		{
			OutValue = static_cast<float>(ValueObj.as<int32>());
			return true;
		}
		return false;
	}

	sol::table BuildPlayerConfigTable(sol::state_view Lua, const FMediaStreamPlayerConfig& Config)
	{
		sol::table Result = Lua.create_table();
		Result["play_on_open"] = Config.bPlayOnOpen;
		Result["looping"] = Config.bLooping;
		Result["volume"] = Config.Volume;
		Result["rate"] = Config.Rate;
		Result["time_delay"] = Config.TimeDelay;
		Result["shuffle"] = Config.bShuffle;
		Result["cache_ahead"] = Config.CacheAhead;
		Result["cache_behind"] = Config.CacheBehind;
		Result["cache_behind_game"] = Config.CacheBehindGame;
		return Result;
	}

	sol::table BuildTextureConfigTable(sol::state_view Lua, const FMediaStreamTextureConfig& Config)
	{
		sol::table Result = Lua.create_table();
		Result["enable_mip_gen"] = Config.bEnableMipGen;
		return Result;
	}

	void AppendSourceObjectState(sol::table Entry, const char* Prefix, UObject* SourceObject)
	{
		const FString PrefixString = UTF8_TO_TCHAR(Prefix);
		Entry[TCHAR_TO_UTF8(*(PrefixString + TEXT("has_object")))] = SourceObject != nullptr;
		if (!SourceObject)
		{
			return;
		}

		Entry[TCHAR_TO_UTF8(*(PrefixString + TEXT("object_class")))] = TCHAR_TO_UTF8(*SourceObject->GetClass()->GetName());
		Entry[TCHAR_TO_UTF8(*(PrefixString + TEXT("object_path")))] = TCHAR_TO_UTF8(*SourceObject->GetPathName());
		Entry[TCHAR_TO_UTF8(*(PrefixString + TEXT("object_outer_path")))] = SourceObject->GetOuter()
			? TCHAR_TO_UTF8(*SourceObject->GetOuter()->GetPathName())
			: "";
		Entry[TCHAR_TO_UTF8(*(PrefixString + TEXT("object_is_asset")))] = SourceObject->IsAsset();

		if (UFileMediaSource* FileMediaSource = Cast<UFileMediaSource>(SourceObject))
		{
			Entry[TCHAR_TO_UTF8(*(PrefixString + TEXT("file_path")))] = TCHAR_TO_UTF8(*FileMediaSource->GetFilePath());
			Entry[TCHAR_TO_UTF8(*(PrefixString + TEXT("file_full_path")))] = TCHAR_TO_UTF8(*FileMediaSource->GetFullPath());
			Entry[TCHAR_TO_UTF8(*(PrefixString + TEXT("file_url")))] = TCHAR_TO_UTF8(*FileMediaSource->GetUrl());
			Entry[TCHAR_TO_UTF8(*(PrefixString + TEXT("file_valid")))] = FileMediaSource->Validate();
		}
	}

	UObject* ResolveMediaStreamSubobject(UMediaStream* MediaStream, const FString& Path)
	{
		if (!MediaStream || Path.IsEmpty())
		{
			return nullptr;
		}

		const FSoftObjectPath SoftPath(MediaStream->GetPathName() + TEXT(".") + Path);
		return SoftPath.ResolveObject();
	}

	UClass* ResolveSubobjectClass(const FString& ClassPath)
	{
		if (ClassPath.IsEmpty())
		{
			return UFileMediaSource::StaticClass();
		}

		if (UClass* Class = FindObject<UClass>(nullptr, *ClassPath))
		{
			return Class;
		}
		return LoadObject<UClass>(nullptr, *ClassPath);
	}

	void ConfigureSubobjectMediaSource(UObject* Object, sol::table Options)
	{
		if (UFileMediaSource* FileSource = Cast<UFileMediaSource>(Object))
		{
			const std::string FilePath = Options.get_or<std::string>("file_path", "");
			if (!FilePath.empty())
			{
				FileSource->SetFilePath(NeoLuaStr::ToFString(FilePath));
			}

			sol::object PrecacheObj = Options["precache_file"];
			if (PrecacheObj.valid() && PrecacheObj != sol::lua_nil && PrecacheObj.is<bool>())
			{
				FileSource->PrecacheFile = PrecacheObj.as<bool>();
			}
		}
	}

	sol::table BuildMediaFileFixtureTable(sol::state_view Lua, const FString& FilePath)
	{
		sol::table Entry = Lua.create_table();
		Entry["has_file"] = !FilePath.IsEmpty();
		if (!FilePath.IsEmpty())
		{
			Entry["path"] = TCHAR_TO_UTF8(*FilePath);
			Entry["filename"] = TCHAR_TO_UTF8(*FPaths::GetCleanFilename(FilePath));
			Entry["extension"] = TCHAR_TO_UTF8(*FPaths::GetExtension(FilePath).ToLower());
			Entry["exists"] = IFileManager::Get().FileExists(*FilePath);
		}
		return Entry;
	}

	FString FindMediaFileFixture()
	{
		TArray<FString> Roots;
		Roots.Add(FPaths::ProjectContentDir());
		Roots.Add(FPaths::ProjectDir());
		Roots.Add(FPaths::EngineContentDir());
		Roots.Add(FPaths::EngineDir());

		const TArray<FString> Extensions = {TEXT("mp4"), TEXT("mov"), TEXT("wmv")};
		for (const FString& Root : Roots)
		{
			if (Root.IsEmpty())
			{
				continue;
			}

			for (const FString& Extension : Extensions)
			{
				TArray<FString> Matches;
				IFileManager::Get().FindFilesRecursive(Matches, *Root, *FString::Printf(TEXT("*.%s"), *Extension), true, false, false);
				if (!Matches.IsEmpty())
				{
					Matches.Sort();
					return Matches[0];
				}
			}
		}

		return FString();
	}

	sol::table ResolveConfigTable(sol::table Options, const char* Key)
	{
		sol::object ConfigObj = Options[Key];
		if (ConfigObj.valid() && ConfigObj != sol::lua_nil && ConfigObj.is<sol::table>())
		{
			return ConfigObj.as<sol::table>();
		}
		return Options;
	}

	void ApplyPlayerConfigOptions(sol::table Options, IMediaStreamPlayer* Player)
	{
		if (!Player)
		{
			return;
		}

		sol::table ConfigTable = ResolveConfigTable(Options, "player_config");
		FMediaStreamPlayerConfig Config = Player->GetPlayerConfig();
		ReadBool(ConfigTable, "play_on_open", Config.bPlayOnOpen);
		ReadBool(ConfigTable, "looping", Config.bLooping);
		ReadFloat(ConfigTable, "volume", Config.Volume);
		ReadFloat(ConfigTable, "rate", Config.Rate);
		ReadFloat(ConfigTable, "time_delay", Config.TimeDelay);
		ReadBool(ConfigTable, "shuffle", Config.bShuffle);
		ReadFloat(ConfigTable, "cache_ahead", Config.CacheAhead);
		ReadFloat(ConfigTable, "cache_behind", Config.CacheBehind);
		ReadFloat(ConfigTable, "cache_behind_game", Config.CacheBehindGame);
		Player->SetPlayerConfig(Config);
		Player->ApplyPlayerConfig();
	}

	void ApplyTextureConfigOptions(sol::table Options, IMediaStreamPlayer* Player)
	{
		if (!Player)
		{
			return;
		}

		sol::table ConfigTable = ResolveConfigTable(Options, "texture_config");
		FMediaStreamTextureConfig Config = Player->GetTextureConfig();
		ReadBool(ConfigTable, "enable_mip_gen", Config.bEnableMipGen);
		Player->SetTextureConfig(Config);
		Player->ApplyTextureConfig();
	}

	void AppendMediaStreamState(sol::state_view Lua, sol::table Entry, UMediaStream* MediaStream)
	{
		Entry["has_media_stream"] = MediaStream != nullptr;
		if (!MediaStream)
		{
			return;
		}

		const FMediaStreamSource& Source = MediaStream->GetSource();
		const FMediaStreamSource& ResolvedSource = MediaStream->ResolveSource();
		Entry["stream_class"] = TCHAR_TO_UTF8(*MediaStream->GetClass()->GetName());
		Entry["source_scheme"] = TCHAR_TO_UTF8(*Source.Scheme.ToString());
		Entry["source_path"] = TCHAR_TO_UTF8(*Source.Path);
		Entry["has_source_object"] = Source.Object != nullptr;
		AppendSourceObjectState(Entry, "source_", Source.Object);
		if (UObject* SourceObject = Source.Object)
		{
			Entry["source_object_class"] = TCHAR_TO_UTF8(*SourceObject->GetClass()->GetName());
			Entry["source_object_path"] = TCHAR_TO_UTF8(*SourceObject->GetPathName());
			Entry["source_object_outer_path"] = SourceObject->GetOuter()
				? TCHAR_TO_UTF8(*SourceObject->GetOuter()->GetPathName())
				: "";
			Entry["source_object_is_asset"] = SourceObject->IsAsset();
		}
		Entry["resolved_source_scheme"] = TCHAR_TO_UTF8(*ResolvedSource.Scheme.ToString());
		Entry["resolved_source_path"] = TCHAR_TO_UTF8(*ResolvedSource.Path);
		Entry["has_resolved_source_object"] = ResolvedSource.Object != nullptr;
		AppendSourceObjectState(Entry, "resolved_source_", ResolvedSource.Object);
		if (UObject* ResolvedObject = ResolvedSource.Object)
		{
			Entry["resolved_source_object_class"] = TCHAR_TO_UTF8(*ResolvedObject->GetClass()->GetName());
			Entry["resolved_source_object_path"] = TCHAR_TO_UTF8(*ResolvedObject->GetPathName());
			Entry["resolved_source_object_is_asset"] = ResolvedObject->IsAsset();
		}
		if (Source.Scheme == FName(TEXT("Subobject")))
		{
			UObject* Subobject = ResolveMediaStreamSubobject(MediaStream, Source.Path);
			Entry["has_source_subobject"] = Subobject != nullptr;
			AppendSourceObjectState(Entry, "source_subobject_", Subobject);
			if (Subobject)
			{
				Entry["source_subobject_class"] = TCHAR_TO_UTF8(*Subobject->GetClass()->GetName());
				Entry["source_subobject_name"] = TCHAR_TO_UTF8(*Subobject->GetName());
				Entry["source_subobject_path"] = TCHAR_TO_UTF8(*Subobject->GetPathName());
				Entry["source_subobject_outer_path"] = Subobject->GetOuter()
					? TCHAR_TO_UTF8(*Subobject->GetOuter()->GetPathName())
					: "";
				Entry["source_subobject_is_asset"] = Subobject->IsAsset();
			}
		}
		Entry["has_valid_source"] = MediaStream->HasValidSource();
		Entry["has_player"] = MediaStream->GetPlayer().GetObject() != nullptr;
		if (UObject* PlayerObject = MediaStream->GetPlayer().GetObject())
		{
			Entry["player_class"] = TCHAR_TO_UTF8(*PlayerObject->GetClass()->GetName());
		}

		if (IMediaStreamPlayer* Player = MediaStream->GetPlayer().GetInterface())
		{
			Entry["player_has_valid_player"] = Player->HasValidPlayer();
			Entry["playback_state"] = static_cast<int32>(Player->GetPlaybackState());
			Entry["playlist_index"] = Player->GetPlaylistIndex();
			Entry["requested_seek_frame"] = Player->GetRequestedSeekFrame();
			Entry["requested_seek_time"] = Player->GetRequestedSeekTime();
			Entry["has_media_texture"] = Player->GetMediaTexture() != nullptr;
			Entry["player_config"] = BuildPlayerConfigTable(Lua, Player->GetPlayerConfig());
			Entry["texture_config"] = BuildTextureConfigTable(Lua, Player->GetTextureConfig());
			if (UMediaPlayer* MediaPlayer = Player->GetPlayer())
			{
				Entry["has_media_player"] = true;
				Entry["media_player_class"] = TCHAR_TO_UTF8(*MediaPlayer->GetClass()->GetName());
				Entry["media_player_url"] = TCHAR_TO_UTF8(*MediaPlayer->GetUrl());
				Entry["media_player_is_closed"] = MediaPlayer->IsClosed();
				Entry["media_player_is_playing"] = MediaPlayer->IsPlaying();
				Entry["media_player_is_paused"] = MediaPlayer->IsPaused();
				Entry["media_player_duration_seconds"] = MediaPlayer->GetDuration().GetTotalSeconds();
				Entry["media_player_time_seconds"] = MediaPlayer->GetTime().GetTotalSeconds();
				const FIntPoint Dimensions = MediaPlayer->GetVideoTrackDimensions(INDEX_NONE, INDEX_NONE);
				Entry["media_player_video_width"] = Dimensions.X;
				Entry["media_player_video_height"] = Dimensions.Y;
				Entry["media_player_video_frame_rate"] = MediaPlayer->GetVideoTrackFrameRate(INDEX_NONE, INDEX_NONE);
			}
			else
			{
				Entry["has_media_player"] = false;
			}
		}
	}

	sol::table BuildTextureObjectTable(sol::state_view Lua, UTexture* Texture)
	{
		sol::table Entry = Lua.create_table();
		Entry["has_texture"] = Texture != nullptr;
		if (Texture)
		{
			Entry["texture_class"] = TCHAR_TO_UTF8(*Texture->GetClass()->GetName());
			Entry["texture_class_path"] = TCHAR_TO_UTF8(*Texture->GetClass()->GetPathName());
			Entry["texture_name"] = TCHAR_TO_UTF8(*Texture->GetName());
			Entry["texture_path"] = TCHAR_TO_UTF8(*Texture->GetPathName());
			Entry["texture_outer_path"] = Texture->GetOuter()
				? TCHAR_TO_UTF8(*Texture->GetOuter()->GetPathName())
				: "";
			Entry["texture_is_asset"] = Texture->IsAsset();
		}
		return Entry;
	}

	sol::table BuildGeneratedTextureParameterTable(sol::state_view Lua, UDynamicMaterialInstance* Instance, UDMMaterialValueMediaStream* Value)
	{
		sol::table Entry = Lua.create_table();
		Entry["has_instance"] = Instance != nullptr;
		Entry["has_media_value"] = Value != nullptr;
		if (!Instance || !Value)
		{
			return Entry;
		}

		UDynamicMaterialModel* Model = Instance->GetMaterialModel();
		Entry["has_model"] = Model != nullptr;
		if (!Model)
		{
			return Entry;
		}

		if (UDynamicMaterialModelEditorOnlyData* EditorData = UDynamicMaterialModelEditorOnlyData::Get(Instance))
		{
			EditorData->RequestMaterialBuild(EDMBuildRequestType::Immediate);
		}

		UMaterial* GeneratedMaterial = Model->GetGeneratedMaterial();
		Entry["has_generated_material"] = GeneratedMaterial != nullptr;
		if (!GeneratedMaterial)
		{
			return Entry;
		}

		const FName ParameterName = Value->GetMaterialParameterName();
		Entry["generated_material_path"] = TCHAR_TO_UTF8(*GeneratedMaterial->GetPathName());
		Entry["parameter_name"] = TCHAR_TO_UTF8(*ParameterName.ToString());
		Entry["expression_count"] = GeneratedMaterial->GetExpressions().Num();

		UMaterialExpressionTextureObjectParameter* MatchingExpression = nullptr;
		int32 TextureObjectParameterCount = 0;
		for (UMaterialExpression* Expression : GeneratedMaterial->GetExpressions())
		{
			if (UMaterialExpressionTextureObjectParameter* TextureParameter = Cast<UMaterialExpressionTextureObjectParameter>(Expression))
			{
				++TextureObjectParameterCount;
				if (!MatchingExpression && TextureParameter->GetParameterName() == ParameterName)
				{
					MatchingExpression = TextureParameter;
				}
			}
		}

		Entry["texture_object_parameter_count"] = TextureObjectParameterCount;
		Entry["has_matching_texture_parameter"] = MatchingExpression != nullptr;
		if (MatchingExpression)
		{
			Entry["expression_class"] = TCHAR_TO_UTF8(*MatchingExpression->GetClass()->GetName());
			Entry["expression_name"] = TCHAR_TO_UTF8(*MatchingExpression->GetName());
			Entry["expression_parameter_name"] = TCHAR_TO_UTF8(*MatchingExpression->GetParameterName().ToString());
			Entry["expression_texture"] = BuildTextureObjectTable(Lua, MatchingExpression->Texture);
			Entry["expression_texture_matches_value"] = MatchingExpression->Texture == Value->GetValue();
		}

		return Entry;
	}

	void ConfigureMediaStreamFromOptions(UMediaStream* MediaStream, sol::table Options, bool& bOutSourceApplied)
	{
		bOutSourceApplied = false;
		if (!MediaStream)
		{
			return;
		}

		const std::string SchemeString = Options.get_or<std::string>("scheme", "File");
		const std::string PathString = Options.get_or<std::string>("path", "");
		const FName SchemeName(NeoLuaStr::ToFString(SchemeString));
		if (SchemeName == FName(TEXT("Subobject")))
		{
			FString SubobjectPath = NeoLuaStr::ToFString(PathString);
			UObject* Subobject = nullptr;
			if (!SubobjectPath.IsEmpty())
			{
				Subobject = ResolveMediaStreamSubobject(MediaStream, SubobjectPath);
			}
			if (!Subobject)
			{
				const std::string ClassString = Options.get_or<std::string>("subobject_class", "/Script/MediaAssets.FileMediaSource");
				UClass* SubobjectClass = ResolveSubobjectClass(NeoLuaStr::ToFString(ClassString));
				if (SubobjectClass)
				{
					FName RequestedName = NAME_None;
					const std::string NameString = Options.get_or<std::string>("subobject_name", "");
					if (!NameString.empty())
					{
						RequestedName = MakeUniqueObjectName(MediaStream, SubobjectClass, FName(NeoLuaStr::ToFString(NameString)));
					}
					Subobject = NewObject<UObject>(MediaStream, SubobjectClass, RequestedName, RF_Transactional);
				}
			}

			ConfigureSubobjectMediaSource(Subobject, Options);
			if (Subobject)
			{
				FMediaStreamSource Source = UMediaStreamSourceBlueprintLibrary::MakeMediaSourceFromSubobject(MediaStream, Subobject);
				bOutSourceApplied = MediaStream->SetSource(Source);
			}
			else
			{
				bOutSourceApplied = false;
			}
		}
		else if (!PathString.empty())
		{
			FMediaStreamSource Source = UMediaStreamSourceBlueprintLibrary::MakeMediaSourceFromSchemePath(
				MediaStream,
				SchemeName,
				NeoLuaStr::ToFString(PathString));
			bOutSourceApplied = MediaStream->SetSource(Source);
		}
		else
		{
			bOutSourceApplied = MediaStream->EnsurePlayer(false);
		}

		if (IMediaStreamPlayer* Player = MediaStream->GetPlayer().GetInterface())
		{
			ApplyPlayerConfigOptions(Options, Player);
			ApplyTextureConfigOptions(Options, Player);
			sol::object OpenObj = Options["open_source"];
			if (OpenObj.valid() && OpenObj != sol::lua_nil && OpenObj.is<bool>() && OpenObj.as<bool>())
			{
				Player->OpenSource();
			}
			sol::object PlaybackObj = Options["playback"];
			if (PlaybackObj.valid() && PlaybackObj != sol::lua_nil && PlaybackObj.is<std::string>())
			{
				const FString Playback = NeoLuaStr::ToFString(PlaybackObj.as<std::string>());
				if (Playback.Equals(TEXT("play"), ESearchCase::IgnoreCase))
				{
					Player->Play();
				}
				else if (Playback.Equals(TEXT("pause"), ESearchCase::IgnoreCase))
				{
					Player->Pause();
				}
			}
		}
	}

	FString SerializeJsonValueToString(const TSharedPtr<FJsonValue>& JsonValue)
	{
		if (!JsonValue.IsValid())
		{
			return FString();
		}

		FString OutString;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutString);
		FJsonSerializer::Serialize(JsonValue.ToSharedRef(), TEXT(""), Writer);
		return OutString;
	}

	TSharedPtr<FJsonValue> ParseJsonValue(const FString& JsonString)
	{
		TSharedPtr<FJsonValue> JsonValue;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
		if (!FJsonSerializer::Deserialize(Reader, JsonValue))
		{
			return nullptr;
		}
		return JsonValue;
	}

	bool RestoreMediaStreamFromJson(UMediaStream* MediaStream, const TSharedPtr<FJsonValue>& JsonValue, bool& bOutSourceApplied)
	{
		bOutSourceApplied = false;
		if (!MediaStream || !JsonValue.IsValid())
		{
			return false;
		}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
		using FDMJsonMapKey = UE::FSharedString;
#else
		using FDMJsonMapKey = FString;
#endif
		TMap<FDMJsonMapKey, TSharedPtr<FJsonValue>> Data;
		if (!FDMJsonUtils::Deserialize(JsonValue, Data))
		{
			return false;
		}

		FName Scheme;
		FString Path;
		bool bHasScheme = false;
		bool bHasPath = false;
		if (const TSharedPtr<FJsonValue>* SchemeValue = Data.Find(FDMJsonMapKey(GET_MEMBER_NAME_STRING_CHECKED(FMediaStreamSource, Scheme))))
		{
			bHasScheme = FDMJsonUtils::Deserialize(*SchemeValue, Scheme);
		}
		if (const TSharedPtr<FJsonValue>* PathValue = Data.Find(FDMJsonMapKey(GET_MEMBER_NAME_STRING_CHECKED(FMediaStreamSource, Path))))
		{
			bHasPath = FDMJsonUtils::Deserialize(*PathValue, Path);
		}

		if (!bHasScheme || !bHasPath || Scheme.IsNone() || Path.IsEmpty())
		{
			return false;
		}

		FMediaStreamSource Source = UMediaStreamSourceBlueprintLibrary::MakeMediaSourceFromSchemePath(MediaStream, Scheme, Path);
		bOutSourceApplied = MediaStream->SetSource(Source);

		if (IMediaStreamPlayer* Player = MediaStream->GetPlayer().GetInterface())
		{
			if (const TSharedPtr<FJsonValue>* PlayerConfigValue = Data.Find(FDMJsonMapKey(TEXT("PlayerConfig"))))
			{
				FMediaStreamPlayerConfig PlayerConfig;
				if (FDMJsonUtils::Deserialize<FMediaStreamPlayerConfig>(*PlayerConfigValue, PlayerConfig))
				{
					Player->SetPlayerConfig(PlayerConfig);
					Player->ApplyPlayerConfig();
				}
			}

			if (const TSharedPtr<FJsonValue>* TextureConfigValue = Data.Find(FDMJsonMapKey(TEXT("TextureConfig"))))
			{
				FMediaStreamTextureConfig TextureConfig;
				if (FDMJsonUtils::Deserialize<FMediaStreamTextureConfig>(*TextureConfigValue, TextureConfig))
				{
					Player->SetTextureConfig(TextureConfig);
					Player->ApplyTextureConfig();
				}
			}
		}

		return bOutSourceApplied;
	}

	UMediaStreamComponent* FindMediaStreamComponent(AActor* Actor)
	{
		return Actor ? Actor->FindComponentByClass<UMediaStreamComponent>() : nullptr;
	}

	UMediaStream* GetMediaStreamFromComponent(UMediaStreamComponent* Component)
	{
		if (!Component)
		{
			return nullptr;
		}

		FObjectProperty* MediaStreamProperty = FindFProperty<FObjectProperty>(UMediaStreamComponent::StaticClass(), TEXT("MediaStream"));
		if (!MediaStreamProperty)
		{
			return nullptr;
		}

		return Cast<UMediaStream>(MediaStreamProperty->GetObjectPropertyValue_InContainer(Component));
	}

	sol::table BuildMediaStreamActorTable(sol::state_view Lua, AActor* Actor)
	{
		sol::table Entry = Lua.create_table();
		if (!Actor)
		{
			return Entry;
		}

		UMediaStreamComponent* Component = FindMediaStreamComponent(Actor);
		Entry["actor_label"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
		Entry["actor_name"] = TCHAR_TO_UTF8(*Actor->GetName());
		Entry["actor_class"] = TCHAR_TO_UTF8(*Actor->GetClass()->GetName());
		Entry["has_component"] = Component != nullptr;
		if (Component)
		{
			Entry["component_class"] = TCHAR_TO_UTF8(*Component->GetClass()->GetName());
			Entry["has_static_mesh"] = Component->GetStaticMesh() != nullptr;
			Entry["material_count"] = Component->GetNumMaterials();
			AppendMediaStreamState(Lua, Entry, GetMediaStreamFromComponent(Component));
		}
		return Entry;
	}

	AActor* ResolveActorByOption(sol::table Options)
	{
		sol::object ActorObj = Options["actor"];
		if (!ActorObj.valid() || ActorObj == sol::lua_nil || !ActorObj.is<std::string>())
		{
			ActorObj = Options["label"];
		}
		if (!ActorObj.valid() || ActorObj == sol::lua_nil || !ActorObj.is<std::string>())
		{
			return nullptr;
		}

		UWorld* World = GetEditorWorld();
		return World ? NeoLuaActor::FindByNameOrLabel(World, NeoLuaStr::ToFString(ActorObj.as<std::string>())) : nullptr;
	}

	void CollectMediaValuesFromStage(UDMMaterialStage* Stage, TArray<UDMMaterialValueMediaStream*>& OutValues)
	{
		if (!Stage)
		{
			return;
		}

		for (UDMMaterialStageInput* Input : Stage->GetInputs())
		{
			if (!Input)
			{
				continue;
			}
			if (UDMMaterialStageInputValue* ValueInput = Cast<UDMMaterialStageInputValue>(Input))
			{
				if (UDMMaterialValueMediaStream* MediaValue = Cast<UDMMaterialValueMediaStream>(ValueInput->GetValue()))
				{
					OutValues.AddUnique(MediaValue);
				}
			}
			if (UDMMaterialStageInputThroughput* ThroughputInput = Cast<UDMMaterialStageInputThroughput>(Input))
			{
				CollectMediaValuesFromStage(ThroughputInput->GetSubStage(), OutValues);
			}
		}
	}

	void CollectMediaValues(UDMMaterialLayerObject* Layer, TArray<UDMMaterialValueMediaStream*>& OutValues)
	{
		if (!Layer)
		{
			return;
		}
		for (UDMMaterialStage* Stage : Layer->GetStages(EDMMaterialLayerStage::All, false))
		{
			CollectMediaValuesFromStage(Stage, OutValues);
		}
	}

	int32 CountLayerMediaValues(UDMMaterialLayerObject* Layer)
	{
		TArray<UDMMaterialValueMediaStream*> Values;
		CollectMediaValues(Layer, Values);
		return Values.Num();
	}

	UDMMaterialLayerObject* FindLayerForValue(UDynamicMaterialModelEditorOnlyData* EditorData, UDMMaterialValueMediaStream* Value)
	{
		if (!EditorData || !Value)
		{
			return nullptr;
		}
		for (UDMMaterialSlot* Slot : EditorData->GetSlots())
		{
			if (!Slot)
			{
				continue;
			}
			for (UDMMaterialLayerObject* Layer : Slot->GetLayers())
			{
				TArray<UDMMaterialValueMediaStream*> Values;
				CollectMediaValues(Layer, Values);
				if (Values.Contains(Value))
				{
					return Layer;
				}
			}
		}
		return nullptr;
	}

	UDMMaterialValueMediaStream* FindMediaValueByIndex(UDynamicMaterialModelEditorOnlyData* EditorData, int32 Index)
	{
		if (!EditorData || Index < 0)
		{
			return nullptr;
		}
		int32 CurrentIndex = 0;
		for (UDMMaterialSlot* Slot : EditorData->GetSlots())
		{
			if (!Slot)
			{
				continue;
			}
			for (UDMMaterialLayerObject* Layer : Slot->GetLayers())
			{
				TArray<UDMMaterialValueMediaStream*> Values;
				CollectMediaValues(Layer, Values);
				for (UDMMaterialValueMediaStream* Value : Values)
				{
					if (CurrentIndex == Index)
					{
						return Value;
					}
					++CurrentIndex;
				}
			}
		}
		return nullptr;
	}

	sol::table BuildMediaValueTable(sol::state_view Lua, UDynamicMaterialModelEditorOnlyData* EditorData, UDMMaterialValueMediaStream* Value, int32 Index)
	{
		sol::table Entry = Lua.create_table();
		if (!Value)
		{
			return Entry;
		}

		UDMMaterialLayerObject* Layer = FindLayerForValue(EditorData, Value);
		UMediaStream* MediaStream = Value->GetMediaStream();

		Entry["index"] = Index + 1;
		Entry["value_class"] = TCHAR_TO_UTF8(*Value->GetClass()->GetName());
		Entry["value_parameter_name"] = TCHAR_TO_UTF8(*Value->GetMaterialParameterName().ToString());
		Entry["value_texture"] = BuildTextureObjectTable(Lua, Value->GetValue());
		Entry["default_value_texture"] = BuildTextureObjectTable(Lua, Value->GetDefaultValue());
		if (MediaStream)
		{
			if (IMediaStreamPlayer* Player = MediaStream->GetPlayer().GetInterface())
			{
				Entry["value_texture_matches_player_texture"] = Value->GetValue() == Player->GetMediaTexture();
			}
		}
		if (EditorData && EditorData->GetMaterialModel())
		{
			Entry["generated_texture_parameter"] = BuildGeneratedTextureParameterTable(
				Lua,
				EditorData->GetMaterialModel()->GetDynamicMaterialInstance(),
				Value);
		}
		if (Layer)
		{
			Entry["layer_index"] = Layer->FindIndex() + 1;
			Entry["layer_name"] = TCHAR_TO_UTF8(*Layer->GetLayerName().ToString());
			Entry["material_property"] = TCHAR_TO_UTF8(PropertyToString(Layer->GetMaterialProperty()));
			Entry["layer_media_stream_value_count"] = CountLayerMediaValues(Layer);
		}
		AppendMediaStreamState(Lua, Entry, MediaStream);
		return Entry;
	}

	sol::table BuildDynamicMediaValueTable(sol::state_view Lua, UDynamicMaterialInstance* Instance, UDMMaterialValueMediaStream* Value, int32 Index)
	{
		sol::table Entry = Lua.create_table();
		Entry["index"] = Index + 1;
		Entry["has_editor_media_value"] = Value != nullptr;
		if (!Instance || !Value)
		{
			return Entry;
		}

		UDynamicMaterialModel* ParentModel = Instance->GetMaterialModel();
		Entry["has_parent_model"] = ParentModel != nullptr;
		if (!ParentModel)
		{
			return Entry;
		}

		UDynamicMaterialModelDynamic* DynamicModel = UDynamicMaterialModelDynamic::Create(GetTransientPackage(), ParentModel);
		Entry["has_dynamic_model"] = DynamicModel != nullptr;
		if (!DynamicModel)
		{
			return Entry;
		}

		DynamicModel->AddToRoot();
		ON_SCOPE_EXIT
		{
			DynamicModel->RemoveFromRoot();
		};

		Entry["dynamic_model_class"] = TCHAR_TO_UTF8(*DynamicModel->GetClass()->GetName());
		Entry["dynamic_component_count"] = DynamicModel->GetComponentMap().Num();

		UDMMaterialComponentDynamic* DynamicComponent = DynamicModel->GetComponentDynamic(Value->GetFName());
		Entry["has_dynamic_component"] = DynamicComponent != nullptr;
		if (DynamicComponent)
		{
			Entry["dynamic_component_class"] = TCHAR_TO_UTF8(*DynamicComponent->GetClass()->GetName());
			Entry["dynamic_parent_component_name"] = TCHAR_TO_UTF8(*DynamicComponent->GetParentComponentName().ToString());
			Entry["dynamic_parent_matches_value"] = DynamicComponent->GetParentComponentName() == Value->GetFName();
			Entry["dynamic_component_path"] = TCHAR_TO_UTF8(*DynamicComponent->GetComponentPath());
		}

		UDMMaterialValueMediaStreamDynamic* DynamicMediaValue = Cast<UDMMaterialValueMediaStreamDynamic>(DynamicComponent);
		Entry["has_dynamic_media_value"] = DynamicMediaValue != nullptr;
		if (DynamicMediaValue)
		{
			UMediaStream* DynamicMediaStream = DynamicMediaValue->GetMediaStream();
			Entry["dynamic_value_class"] = TCHAR_TO_UTF8(*DynamicMediaValue->GetClass()->GetName());
			Entry["dynamic_has_media_stream"] = DynamicMediaStream != nullptr;
			AppendMediaStreamState(Lua, Entry, DynamicMediaStream);
		}

		return Entry;
	}

	UDMMaterialLayerObject* AddMediaStreamLayerLikeEditor(UDMMaterialSlot* Slot, EDMMaterialPropertyType Property)
	{
		if (!Slot)
		{
			return nullptr;
		}

		UDMMaterialLayerObject* NewLayer = Slot->AddDefaultLayer(Property);
		if (!NewLayer)
		{
			return nullptr;
		}

		UDMMaterialStage* Stage = NewLayer->GetStage(EDMMaterialLayerStage::Base);
		if (!Stage)
		{
			return nullptr;
		}

		UDMMaterialStageInputExpression* NewExpression = UDMMaterialStageInputExpression::ChangeStageInput_Expression(
			Stage,
			UDMMaterialStageExpressionTextureSample::StaticClass(),
			UDMMaterialStageBlend::InputB,
			FDMMaterialStageConnectorChannel::WHOLE_CHANNEL,
			0,
			FDMMaterialStageConnectorChannel::WHOLE_CHANNEL);
		if (!NewExpression)
		{
			return nullptr;
		}

		UDMMaterialSubStage* SubStage = NewExpression->GetSubStage();
		if (!SubStage)
		{
			return nullptr;
		}

		UDMMaterialStageInputValue::ChangeStageInput_NewLocalValue(
			SubStage,
			0,
			FDMMaterialStageConnectorChannel::WHOLE_CHANNEL,
			UDMMaterialValueMediaStream::StaticClass(),
			FDMMaterialStageConnectorChannel::WHOLE_CHANNEL);

		NewLayer->Update(NewLayer, EDMUpdateType::Structure);
		return NewLayer;
	}
}

// This domain registers a GLOBAL function, not an asset enrichment. With an empty
// docs array help() files it under "Asset-Specific Methods" and help() on the domain
// answers "methods are on the asset object" — pointing the agent at an open_asset()
// path that does not exist here.
static TArray<FLuaFunctionDoc> DynamicMaterialMediaStreamBridgeDocs = {
	{ TEXT("media_streams()"),
	  TEXT("Return the Media Stream bridge tool table. Methods: find_file_fixture(), add_actor(opts), configure_actor(opts), info_actor(opts), remove_actor(opts)."),
	  TEXT("table") },
	{ TEXT("media_streams():find_file_fixture()"),
	  TEXT("Locate a usable media file fixture on disk to drive a stream with."),
	  TEXT("table or nil") },
	{ TEXT("media_streams():add_actor(opts)"),
	  TEXT("Spawn a media-stream actor and bind it to a Dynamic Material layer."),
	  TEXT("table or nil") },
	{ TEXT("media_streams():configure_actor(opts)"),
	  TEXT("Reconfigure an existing media-stream actor."),
	  TEXT("table or nil") },
	{ TEXT("media_streams():info_actor(opts)"),
	  TEXT("Inspect a media-stream actor's current binding and playback state."),
	  TEXT("table or nil") },
	{ TEXT("media_streams():remove_actor(opts)"),
	  TEXT("Remove a media-stream actor and unbind its layer."),
	  TEXT("table or nil") },
};

REGISTER_LUA_BINDING(DynamicMaterialMediaStreamBridge, DynamicMaterialMediaStreamBridgeDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("media_streams", [&Session](sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Tools = LuaView.create_table();

		Tools["find_file_fixture"] = [](sol::table /*Self*/, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			return sol::make_object(InnerLua, BuildMediaFileFixtureTable(InnerLua, FindMediaFileFixture()));
		};

		Tools["add_actor"] = [&Session](sol::table /*Self*/, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UWorld* World = GetEditorWorld();
			if (!World)
			{
				Session.Log(TEXT("[FAIL] media_streams.add_actor -> editor world unavailable"));
				return sol::lua_nil;
			}

			const std::string LabelString = Options.get_or<std::string>("label", "NeoStackMediaStream");
			const FString Label = NeoLuaStr::ToFString(LabelString);
			const FScopedTransaction Tx(FText::FromString(TEXT("MediaStream: Add Actor")));

			FActorSpawnParameters SpawnParameters;
			SpawnParameters.Name = MakeUniqueObjectName(World, AMediaStreamActor::StaticClass(), FName(*Label));
			SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			AMediaStreamActor* Actor = World->SpawnActor<AMediaStreamActor>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParameters);
			if (!Actor)
			{
				Session.Log(TEXT("[FAIL] media_streams.add_actor -> failed to spawn AMediaStreamActor"));
				return sol::lua_nil;
			}

			Actor->SetActorLabel(Label);
			Actor->Modify();
			if (UMediaStreamComponent* Component = FindMediaStreamComponent(Actor))
			{
				Component->Modify();
				if (UMediaStream* MediaStream = GetMediaStreamFromComponent(Component))
				{
					MediaStream->Modify();
					bool bApplied = false;
					ConfigureMediaStreamFromOptions(MediaStream, Options, bApplied);
				}
			}

			Session.Log(FString::Printf(TEXT("[OK] media_streams.add_actor -> %s"), *Actor->GetActorLabel()));
			return sol::make_object(InnerLua, BuildMediaStreamActorTable(InnerLua, Actor));
		};

		Tools["configure_actor"] = [&Session](sol::table /*Self*/, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			AActor* Actor = ResolveActorByOption(Options);
			UMediaStreamComponent* Component = FindMediaStreamComponent(Actor);
			UMediaStream* MediaStream = GetMediaStreamFromComponent(Component);
			if (!Actor || !Component || !MediaStream)
			{
				Session.Log(TEXT("[FAIL] media_streams.configure_actor -> media stream actor/component not found"));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(FText::FromString(TEXT("MediaStream: Configure Actor")));
			Actor->Modify();
			Component->Modify();
			MediaStream->Modify();
			bool bApplied = false;
			ConfigureMediaStreamFromOptions(MediaStream, Options, bApplied);

			sol::table Result = BuildMediaStreamActorTable(InnerLua, Actor);
			Result["source_applied"] = bApplied;
			Session.Log(FString::Printf(TEXT("[OK] media_streams.configure_actor -> %s"), *Actor->GetActorLabel()));
			return sol::make_object(InnerLua, Result);
		};

		Tools["info_actor"] = [&Session](sol::table /*Self*/, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			AActor* Actor = ResolveActorByOption(Options);
			if (!Actor)
			{
				Session.Log(TEXT("[FAIL] media_streams.info_actor -> actor not found"));
				return sol::lua_nil;
			}
			Session.Log(FString::Printf(TEXT("[OK] media_streams.info_actor -> %s"), *Actor->GetActorLabel()));
			return sol::make_object(InnerLua, BuildMediaStreamActorTable(InnerLua, Actor));
		};

		Tools["remove_actor"] = [&Session](sol::table /*Self*/, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			AActor* Actor = ResolveActorByOption(Options);
			if (!Actor)
			{
				Session.Log(TEXT("[FAIL] media_streams.remove_actor -> actor not found"));
				return sol::lua_nil;
			}

			const FString Label = Actor->GetActorLabel();
			const FScopedTransaction Tx(FText::FromString(TEXT("MediaStream: Remove Actor")));
			Actor->Modify();
			const bool bDestroyed = Actor->Destroy();

			sol::table Result = InnerLua.create_table();
			Result["removed"] = bDestroyed;
			Result["actor_label"] = TCHAR_TO_UTF8(*Label);
			Session.Log(FString::Printf(TEXT("[OK] media_streams.remove_actor -> %s"), *Label));
			return sol::make_object(InnerLua, Result);
		};

		return Tools;
	});

	Lua.set_function("_enrich_dynamic_material_media_stream_bridge", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);

		sol::protected_function BaseEnrich = LuaView["_enrich_dynamic_material"];
		if (BaseEnrich.valid())
		{
			sol::protected_function_result BaseResult = BaseEnrich(AssetObj);
			if (!BaseResult.valid())
			{
				sol::error Error = BaseResult;
				Session.Log(FString::Printf(TEXT("[WARN] DynamicMaterialMediaStreamBridge could not apply base DynamicMaterial enrichment: %s"), UTF8_TO_TCHAR(Error.what())));
			}
		}

		AssetObj["help"] = []()
		{
			return "DynamicMaterialMediaStreamBridge enrichment:\n"
				"  info() and DynamicMaterial layer methods from the base DynamicMaterial enrichment\n"
				"  add_media_stream_layer({property='BaseColor', name='Media'})\n"
				"  configure_media_stream({index=1, scheme='File', path='relative/or/full/path', player_config={looping=true}, texture_config={enable_mip_gen=true}})\n"
				"  serialize_media_stream({index=1}) / restore_media_stream({index=1, json='...'})\n"
				"  inspect_media_stream_dynamic({index=1})\n"
				"  list_media_stream_values()\n"
				"  media_streams():add_actor/configure_actor/info_actor/remove_actor({label='Actor'})";
		};

		AssetObj["list_media_stream_values"] = [&Session](sol::table Self, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] list_media_stream_values -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			sol::table Result = InnerLua.create_table();
			int32 OutIndex = 1;
			for (UDMMaterialSlot* Slot : EditorData->GetSlots())
			{
				if (!Slot)
				{
					continue;
				}
				for (UDMMaterialLayerObject* Layer : Slot->GetLayers())
				{
					TArray<UDMMaterialValueMediaStream*> Values;
					CollectMediaValues(Layer, Values);
					for (UDMMaterialValueMediaStream* Value : Values)
					{
						Result[OutIndex] = BuildMediaValueTable(InnerLua, EditorData, Value, OutIndex - 1);
						++OutIndex;
					}
				}
			}

			Session.Log(FString::Printf(TEXT("[OK] list_media_stream_values() -> %d"), OutIndex - 1));
			return sol::make_object(InnerLua, Result);
		};

		AssetObj["add_media_stream_layer"] = [&Session](sol::table Self, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] add_media_stream_layer -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			const std::string PropertyString = Options.get_or<std::string>("property", "BaseColor");
			EDMMaterialPropertyType Property = EDMMaterialPropertyType::BaseColor;
			if (!ParseMaterialProperty(NeoLuaStr::ToFString(PropertyString), Property))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] add_media_stream_layer -> unknown material property '%s'"), *NeoLuaStr::ToFString(PropertyString)));
				return sol::lua_nil;
			}

			UDMMaterialSlot* Slot = ResolveSlot(EditorData, Property, true);
			if (!Slot)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] add_media_stream_layer -> could not create or resolve slot for %s"), PropertyToString(Property)));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Add Media Stream Layer")));
			Instance->Modify();
			EditorData->Modify();
			Slot->Modify();

			UDMMaterialLayerObject* Layer = AddMediaStreamLayerLikeEditor(Slot, Property);
			if (!Layer)
			{
				Session.Log(TEXT("[FAIL] add_media_stream_layer -> engine API returned no layer"));
				return sol::lua_nil;
			}
			Layer->Modify();

			const std::string LayerName = Options.get_or<std::string>("name", "");
			if (!LayerName.empty())
			{
				Layer->SetLayerName(FText::FromString(NeoLuaStr::ToFString(LayerName)));
			}

			RequestBuildAndDirty(Instance, EditorData);

			TArray<UDMMaterialValueMediaStream*> Values;
			CollectMediaValues(Layer, Values);
			if (Values.IsEmpty())
			{
				Session.Log(TEXT("[FAIL] add_media_stream_layer -> layer was created but no UDMMaterialValueMediaStream was inserted"));
				return sol::lua_nil;
			}

			int32 ValueIndex = 0;
			UDMMaterialValueMediaStream* FirstValue = Values[0];
			for (UDMMaterialSlot* ExistingSlot : EditorData->GetSlots())
			{
				if (!ExistingSlot)
				{
					continue;
				}
				for (UDMMaterialLayerObject* ExistingLayer : ExistingSlot->GetLayers())
				{
					TArray<UDMMaterialValueMediaStream*> ExistingValues;
					CollectMediaValues(ExistingLayer, ExistingValues);
					for (UDMMaterialValueMediaStream* ExistingValue : ExistingValues)
					{
						if (ExistingValue == FirstValue)
						{
							Session.Log(FString::Printf(TEXT("[OK] add_media_stream_layer -> %s[%d], media value %d"),
								PropertyToString(Property), Layer->FindIndex() + 1, ValueIndex + 1));
							return sol::make_object(InnerLua, BuildMediaValueTable(InnerLua, EditorData, FirstValue, ValueIndex));
						}
						++ValueIndex;
					}
				}
			}

			Session.Log(TEXT("[FAIL] add_media_stream_layer -> inserted media value could not be re-indexed"));
			return sol::lua_nil;
		};

		AssetObj["configure_media_stream"] = [&Session](sol::table Self, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] configure_media_stream -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			const int32 Index = FMath::Max(Options.get_or("index", 1), 1) - 1;
			UDMMaterialValueMediaStream* Value = FindMediaValueByIndex(EditorData, Index);
			if (!Value)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] configure_media_stream -> no media stream value at index %d"), Index + 1));
				return sol::lua_nil;
			}

			UMediaStream* MediaStream = Value->GetMediaStream();
			if (!MediaStream)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] configure_media_stream -> media stream value %d has no UMediaStream"), Index + 1));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Configure Media Stream")));
			Instance->Modify();
			EditorData->Modify();
			Value->Modify();
			MediaStream->Modify();

			bool bApplied = false;
			ConfigureMediaStreamFromOptions(MediaStream, Options, bApplied);

			RequestBuildAndDirty(Instance, EditorData);

			sol::table Result = BuildMediaValueTable(InnerLua, EditorData, Value, Index);
			Result["source_applied"] = bApplied;
			Session.Log(FString::Printf(TEXT("[OK] configure_media_stream -> media value %d, scheme=%s, path=%s"),
				Index + 1,
				*MediaStream->GetSource().Scheme.ToString(),
				*MediaStream->GetSource().Path));
			return sol::make_object(InnerLua, Result);
		};

		AssetObj["serialize_media_stream"] = [&Session](sol::table Self, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] serialize_media_stream -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			const int32 Index = FMath::Max(Options.get_or("index", 1), 1) - 1;
			UDMMaterialValueMediaStream* Value = FindMediaValueByIndex(EditorData, Index);
			if (!Value)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] serialize_media_stream -> no media stream value at index %d"), Index + 1));
				return sol::lua_nil;
			}

			TSharedPtr<FJsonValue> JsonValue = Value->JsonSerialize();
			const FString JsonString = SerializeJsonValueToString(JsonValue);
			if (JsonString.IsEmpty())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] serialize_media_stream -> media stream value %d produced no JSON"), Index + 1));
				return sol::lua_nil;
			}

			sol::table Result = BuildMediaValueTable(InnerLua, EditorData, Value, Index);
			Result["json"] = TCHAR_TO_UTF8(*JsonString);
			Result["json_length"] = JsonString.Len();
			Session.Log(FString::Printf(TEXT("[OK] serialize_media_stream -> media value %d, %d chars"), Index + 1, JsonString.Len()));
			return sol::make_object(InnerLua, Result);
		};

		AssetObj["restore_media_stream"] = [&Session](sol::table Self, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] restore_media_stream -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			const int32 Index = FMath::Max(Options.get_or("index", 1), 1) - 1;
			UDMMaterialValueMediaStream* Value = FindMediaValueByIndex(EditorData, Index);
			if (!Value)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] restore_media_stream -> no media stream value at index %d"), Index + 1));
				return sol::lua_nil;
			}

			const std::string JsonStd = Options.get_or<std::string>("json", "");
			if (JsonStd.empty())
			{
				Session.Log(TEXT("[FAIL] restore_media_stream -> json option is required"));
				return sol::lua_nil;
			}

			UMediaStream* MediaStream = Value->GetMediaStream();
			TSharedPtr<FJsonValue> JsonValue = ParseJsonValue(NeoLuaStr::ToFString(JsonStd));
			if (!MediaStream || !JsonValue.IsValid())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] restore_media_stream -> invalid media stream or JSON for value %d"), Index + 1));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(FText::FromString(TEXT("DynamicMaterial: Restore Media Stream")));
			Instance->Modify();
			EditorData->Modify();
			Value->Modify();
			MediaStream->Modify();

			bool bApplied = false;
			const bool bRestored = RestoreMediaStreamFromJson(MediaStream, JsonValue, bApplied);
			RequestBuildAndDirty(Instance, EditorData);

			sol::table Result = BuildMediaValueTable(InnerLua, EditorData, Value, Index);
			Result["json_restored"] = bRestored;
			Result["source_applied"] = bApplied;
			Session.Log(FString::Printf(TEXT("[OK] restore_media_stream -> media value %d, restored=%s"),
				Index + 1, bRestored ? TEXT("true") : TEXT("false")));
			return sol::make_object(InnerLua, Result);
		};

		AssetObj["inspect_media_stream_dynamic"] = [&Session](sol::table Self, sol::table Options, sol::this_state InnerS) -> sol::object
		{
			sol::state_view InnerLua(InnerS);
			UDynamicMaterialInstance* Instance = ResolveDynamicMaterial(Self);
			UDynamicMaterialModelEditorOnlyData* EditorData = GetEditorOnlyData(Instance);
			if (!Instance || !EditorData)
			{
				Session.Log(TEXT("[FAIL] inspect_media_stream_dynamic -> DynamicMaterial asset no longer valid or has no editor-only model data"));
				return sol::lua_nil;
			}

			const int32 Index = FMath::Max(Options.get_or("index", 1), 1) - 1;
			UDMMaterialValueMediaStream* Value = FindMediaValueByIndex(EditorData, Index);
			if (!Value)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] inspect_media_stream_dynamic -> no media stream value at index %d"), Index + 1));
				return sol::lua_nil;
			}

			sol::table Result = BuildDynamicMediaValueTable(InnerLua, Instance, Value, Index);
			Session.Log(FString::Printf(TEXT("[OK] inspect_media_stream_dynamic -> media value %d"), Index + 1));
			return sol::make_object(InnerLua, Result);
		};
	});
});

#endif
