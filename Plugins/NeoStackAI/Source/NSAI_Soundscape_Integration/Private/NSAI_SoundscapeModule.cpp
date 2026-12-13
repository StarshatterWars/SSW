#ifndef WITH_NSAI_SOUNDSCAPE_INTEGRATION
#define WITH_NSAI_SOUNDSCAPE_INTEGRATION 0
#endif
#if WITH_NSAI_SOUNDSCAPE_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "Editor.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaBindingRegistry.h"
#include "Engine/GameInstance.h"
#include "GameplayTagContainer.h"
#include "GameplayTagsManager.h"
#include "SoundScape.h"
#include "SoundScapePalette.h"
#include "SoundscapeColor.h"
#include "SoundscapeSubsystem.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* SoundscapeExtensionId = TEXT("neostack.soundscape");

	TMap<FString, FString> BuildSoundscapeAssetAliases()
	{
		return {
			{ TEXT("soundscapecolor"), TEXT("/Script/Soundscape.SoundscapeColor") },
			{ TEXT("soundscape_color"), TEXT("/Script/Soundscape.SoundscapeColor") },
			{ TEXT("soundscapepalette"), TEXT("/Script/Soundscape.SoundscapePalette") },
			{ TEXT("soundscape_palette"), TEXT("/Script/Soundscape.SoundscapePalette") }
		};
	}

	TArray<FString> BuildSoundscapeAssetAliasNames()
	{
		TArray<FString> Names;
		for (const TPair<FString, FString>& Pair : BuildSoundscapeAssetAliases())
		{
			Names.Add(Pair.Key);
		}
		return Names;
	}

		FNeoStackExtensionDescriptor BuildSoundscapeDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = SoundscapeExtensionId;
		Descriptor.DisplayName = TEXT("Soundscape");
		Descriptor.ModuleName = TEXT("NSAI_Soundscape_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE Soundscape color and palette assets.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("ambient"), TEXT("soundscape") };
		Descriptor.State = ENeoStackExtensionState::Active;
			return Descriptor;
		}

		bool ReadNumber(const sol::table& Table, const char* Key, double& OutValue)
		{
			sol::object Value = Table.get<sol::object>(Key);
			if (!Value.is<double>() && !Value.is<int>())
			{
				return false;
			}

			OutValue = Value.as<double>();
			return true;
		}

		bool ReadVector(const sol::table& Table, FVector& OutVector)
		{
			double X = 0.0;
			double Y = 0.0;
			double Z = 0.0;
			if (!ReadNumber(Table, "x", X))
			{
				ReadNumber(Table, "X", X);
			}
			if (!ReadNumber(Table, "y", Y))
			{
				ReadNumber(Table, "Y", Y);
			}
			if (!ReadNumber(Table, "z", Z))
			{
				ReadNumber(Table, "Z", Z);
			}

			OutVector = FVector(X, Y, Z);
			return true;
		}

		FGameplayTag ResolveGameplayTag(const FString& TagName, FLuaSessionData& Session, const TCHAR* Context)
		{
			if (TagName.IsEmpty())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> tag is required"), Context));
				return FGameplayTag();
			}

			FGameplayTag Tag = UGameplayTagsManager::Get().RequestGameplayTag(FName(*TagName), false);
			if (!Tag.IsValid())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> gameplay tag '%s' is not registered"), Context, *TagName));
			}
			return Tag;
		}

		bool ReadGameplayTags(const sol::object& Value, FLuaSessionData& Session, const TCHAR* Context, FGameplayTagContainer& OutTags)
		{
			OutTags.Reset();
			if (Value.is<std::string>())
			{
				FGameplayTag Tag = ResolveGameplayTag(UTF8_TO_TCHAR(Value.as<std::string>().c_str()), Session, Context);
				if (!Tag.IsValid())
				{
					return false;
				}
				OutTags.AddTag(Tag);
				return true;
			}

			if (!Value.is<sol::table>())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> tags expects a string or table"), Context));
				return false;
			}

			sol::table Tags = Value.as<sol::table>();
			for (const auto& Pair : Tags)
			{
				if (!Pair.second.is<std::string>())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> every tag entry must be a string"), Context));
					return false;
				}

				FGameplayTag Tag = ResolveGameplayTag(UTF8_TO_TCHAR(Pair.second.as<std::string>().c_str()), Session, Context);
				if (!Tag.IsValid())
				{
					return false;
				}
				OutTags.AddTag(Tag);
			}

			if (OutTags.Num() == 0)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> at least one tag is required"), Context));
				return false;
			}
			return true;
		}

		FGameplayTagQuery BuildTagQuery(const FString& Mode, const FGameplayTagContainer& Tags, const FString& Description)
		{
			FGameplayTagQuery Query;
			if (Mode.Equals(TEXT("all"), ESearchCase::IgnoreCase) || Mode.Equals(TEXT("all_tags"), ESearchCase::IgnoreCase))
			{
				Query = FGameplayTagQuery::MakeQuery_MatchAllTags(Tags);
			}
			else if (Mode.Equals(TEXT("none"), ESearchCase::IgnoreCase) || Mode.Equals(TEXT("no"), ESearchCase::IgnoreCase)
				|| Mode.Equals(TEXT("no_tags"), ESearchCase::IgnoreCase))
			{
				Query = FGameplayTagQuery::MakeQuery_MatchNoTags(Tags);
			}
			else if (Mode.Equals(TEXT("exact_any"), ESearchCase::IgnoreCase) || Mode.Equals(TEXT("any_exact"), ESearchCase::IgnoreCase))
			{
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
				Query = FGameplayTagQuery::MakeQuery_ExactMatchAnyTags(Tags);
#else
				Query = FGameplayTagQuery::MakeQuery_MatchAnyTags(Tags);
#endif
			}
			else if (Mode.Equals(TEXT("exact_all"), ESearchCase::IgnoreCase) || Mode.Equals(TEXT("all_exact"), ESearchCase::IgnoreCase))
			{
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
				Query = FGameplayTagQuery::MakeQuery_ExactMatchAllTags(Tags);
#else
				Query = FGameplayTagQuery::MakeQuery_MatchAllTags(Tags);
#endif
			}
			else if (Mode.Equals(TEXT("tag"), ESearchCase::IgnoreCase) || Mode.Equals(TEXT("single"), ESearchCase::IgnoreCase))
			{
				Query = FGameplayTagQuery::MakeQuery_MatchTag(Tags.First());
			}
			else
			{
				Query = FGameplayTagQuery::MakeQuery_MatchAnyTags(Tags);
			}
			Query.SetUserDescription(Description);
			return Query;
		}

		FString MakeObjectPath(const FString& Path)
		{
			if (Path.Contains(TEXT(".")))
			{
				return Path;
			}

			FString PackagePath;
			FString AssetName;
			if (Path.Split(TEXT("/"), &PackagePath, &AssetName, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
			{
				return Path + TEXT(".") + AssetName;
			}
			return Path;
		}

		USoundscapePalette* LoadSoundscapePalette(const FString& Path, FLuaSessionData& Session, const TCHAR* Context)
		{
			USoundscapePalette* Palette = LoadObject<USoundscapePalette>(nullptr, *MakeObjectPath(Path));
			if (!Palette)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> could not load USoundscapePalette '%s'"), Context, *Path));
			}
			return Palette;
		}

		USoundscapeColor* LoadSoundscapeColor(const FString& Path, FLuaSessionData& Session, const TCHAR* Context)
		{
			USoundscapeColor* Color = LoadObject<USoundscapeColor>(nullptr, *MakeObjectPath(Path));
			if (!Color)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> could not load USoundscapeColor '%s'"), Context, *Path));
			}
			return Color;
		}

		UObject* GetSoundscapeWorldContext(FLuaSessionData& Session, const TCHAR* Context)
		{
			if (!GEditor)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> GEditor is unavailable"), Context));
				return nullptr;
			}

			UWorld* World = GEditor->GetEditorWorldContext().World();
			if (!World)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> editor world is unavailable"), Context));
			}
			return World;
		}

		sol::table BuildSubsystemStatus(sol::state_view Lua)
		{
			sol::table Info = Lua.create_table();
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
			FAudioDevice* AudioDevice = World ? World->GetAudioDeviceRaw() : nullptr;
			USoundscapeSubsystem* Subsystem = GameInstance ? GameInstance->GetSubsystem<USoundscapeSubsystem>() : nullptr;

			Info["has_world"] = World != nullptr;
	Info["has_game_instance"] = GameInstance != nullptr;
	Info["has_audio_device"] = AudioDevice != nullptr;
	Info["has_subsystem"] = Subsystem != nullptr;
	Info["reason"] = Subsystem ? "available" : (!GameInstance ? "no_game_instance" : (!AudioDevice ? "no_audio_device" : "subsystem_not_created"));
	return Info;
}

		sol::table BuildActiveColorInfo(sol::state_view Lua, UActiveSoundscapeColor* ActiveColor)
		{
			sol::table Info = Lua.create_table();
			Info["valid"] = ActiveColor != nullptr;
			Info["class"] = ActiveColor ? TCHAR_TO_UTF8(*ActiveColor->GetClass()->GetName()) : "";
			Info["is_playing"] = ActiveColor ? ActiveColor->IsPlaying() : false;
			Info["volume_mod"] = ActiveColor ? static_cast<double>(ActiveColor->VolumeMod) : 0.0;
			Info["pitch_mod"] = ActiveColor ? static_cast<double>(ActiveColor->PitchMod) : 0.0;
			Info["fade_in_min"] = ActiveColor ? static_cast<double>(ActiveColor->FadeInMin) : 0.0;
			Info["fade_out_min"] = ActiveColor ? static_cast<double>(ActiveColor->FadeOutMin) : 0.0;
			return Info;
		}

		TArray<UActiveSoundscapeColor*> GetPaletteActiveColors(UActiveSoundscapePalette* ActivePalette)
		{
			TArray<UActiveSoundscapeColor*> Result;
			if (!ActivePalette)
			{
				return Result;
			}

			FArrayProperty* ActiveColorsProp = FindFProperty<FArrayProperty>(UActiveSoundscapePalette::StaticClass(), TEXT("ActiveSoundscapeColors"));
			FObjectProperty* ObjectInner = ActiveColorsProp ? CastField<FObjectProperty>(ActiveColorsProp->Inner) : nullptr;
			if (!ActiveColorsProp || !ObjectInner)
			{
				return Result;
			}

			FScriptArrayHelper Helper(ActiveColorsProp, ActiveColorsProp->ContainerPtrToValuePtr<void>(ActivePalette));
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				UObject* Object = ObjectInner->GetObjectPropertyValue(Helper.GetRawPtr(Index));
				if (UActiveSoundscapeColor* ActiveColor = Cast<UActiveSoundscapeColor>(Object))
				{
					Result.Add(ActiveColor);
				}
			}
			return Result;
		}

		sol::table BuildActivePaletteInfo(sol::state_view Lua, UActiveSoundscapePalette* ActivePalette)
		{
			sol::table Info = Lua.create_table();
			Info["valid"] = ActivePalette != nullptr;
			Info["class"] = ActivePalette ? TCHAR_TO_UTF8(*ActivePalette->GetClass()->GetName()) : "";

			sol::table Colors = Lua.create_table();
			int32 PlayingCount = 0;
			const TArray<UActiveSoundscapeColor*> ActiveColors = GetPaletteActiveColors(ActivePalette);
			for (int32 Index = 0; Index < ActiveColors.Num(); ++Index)
			{
				UActiveSoundscapeColor* ActiveColor = ActiveColors[Index];
				if (ActiveColor && ActiveColor->IsPlaying())
				{
					++PlayingCount;
				}
				Colors[Index + 1] = BuildActiveColorInfo(Lua, ActiveColor);
			}
			Info["active_color_count"] = ActiveColors.Num();
			Info["playing_color_count"] = PlayingCount;
			Info["active_colors"] = Colors;
			return Info;
		}

		sol::table BuildTagQueryInfo(sol::state_view Lua, const FGameplayTagQuery& Query)
		{
			sol::table Info = Lua.create_table();
			Info["empty"] = Query.IsEmpty();
			Info["description"] = TCHAR_TO_UTF8(*Query.GetDescription());

			sol::table Tags = Lua.create_table();
			int32 Index = 1;
			TArray<FGameplayTag> TagArray;
			Query.GetGameplayTagArray(TagArray);
			for (const FGameplayTag& Tag : TagArray)
			{
				Tags[Index++] = TCHAR_TO_UTF8(*Tag.ToString());
			}
			Info["tag_count"] = TagArray.Num();
			Info["tags"] = Tags;
			return Info;
		}

		sol::table BuildPaletteInfo(sol::state_view Lua, USoundscapePalette* Palette)
		{
			sol::table Info = Lua.create_table();
			Info["valid"] = Palette != nullptr;
			Info["color_count"] = Palette ? Palette->Colors.Num() : 0;
			Info["query"] = Palette ? BuildTagQueryInfo(Lua, Palette->SoundscapePalettePlaybackConditions) : Lua.create_table();
			if (Palette)
			{
				Info["path"] = TCHAR_TO_UTF8(*Palette->GetPathName());
			}
			return Info;
		}

		sol::table BuildHashMapInfo(sol::state_view Lua, USoundscapeColorPointHashMap* HashMap)
		{
			sol::table Info = Lua.create_table();
			Info["valid"] = HashMap != nullptr;
			Info["hash_cell_width"] = HashMap ? static_cast<double>(HashMap->GetHashCellWidth()) : 0.0;

			sol::table Summary = Lua.create_table();
			if (HashMap)
			{
				int32 Index = 1;
				const TMap<FGameplayTag, int32> DensitySummary = HashMap->GetHashMapColorPointDensitySummary();
				for (const TPair<FGameplayTag, int32>& Entry : DensitySummary)
				{
					sol::table Row = Lua.create_table();
					Row["tag"] = TCHAR_TO_UTF8(*Entry.Key.ToString());
					Row["count"] = Entry.Value;
					Summary[Index++] = Row;
				}
			}
			Info["summary"] = Summary;
			return Info;
		}

		ESoundscapeLOD ParseSoundscapeLOD(const FString& Value)
		{
			if (Value.Equals(TEXT("LOD2"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("2"), ESearchCase::IgnoreCase))
			{
				return ESoundscapeLOD::LOD2;
			}
			if (Value.Equals(TEXT("LOD3"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("3"), ESearchCase::IgnoreCase))
			{
				return ESoundscapeLOD::LOD3;
			}
			return ESoundscapeLOD::LOD1;
		}

		sol::table BuildDensitySummary(sol::state_view Lua, const TMap<FGameplayTag, int32>& DensitySummary)
		{
			sol::table Summary = Lua.create_table();
			int32 Index = 1;
			for (const TPair<FGameplayTag, int32>& Entry : DensitySummary)
			{
				sol::table Row = Lua.create_table();
				Row["tag"] = TCHAR_TO_UTF8(*Entry.Key.ToString());
				Row["count"] = Entry.Value;
				Summary[Index++] = Row;
			}
			return Summary;
		}

		sol::table BuildHashMapCollectionInfo(sol::state_view Lua, USoundscapeColorPointHashMapCollection* Collection)
		{
			sol::table Info = Lua.create_table();
			Info["valid"] = Collection != nullptr;

			if (!Collection)
			{
				Info["summary_lod1"] = Lua.create_table();
				Info["summary_lod2"] = Lua.create_table();
				Info["summary_lod3"] = Lua.create_table();
				return Info;
			}

			TMap<FGameplayTag, int32> SummaryLOD1;
			TMap<FGameplayTag, int32> SummaryLOD2;
			TMap<FGameplayTag, int32> SummaryLOD3;
			Collection->CalculateTotalColorPointDensity(SummaryLOD1, ESoundscapeLOD::LOD1);
			Collection->CalculateTotalColorPointDensity(SummaryLOD2, ESoundscapeLOD::LOD2);
			Collection->CalculateTotalColorPointDensity(SummaryLOD3, ESoundscapeLOD::LOD3);
			Info["summary_lod1"] = BuildDensitySummary(Lua, SummaryLOD1);
			Info["summary_lod2"] = BuildDensitySummary(Lua, SummaryLOD2);
			Info["summary_lod3"] = BuildDensitySummary(Lua, SummaryLOD3);
			return Info;
		}

		void BindSoundscapeLua(sol::state& Lua, FLuaSessionData& Session)
		{
			Lua.set_function("soundscape_subsystem_status", [](sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				return sol::make_object(LuaView, BuildSubsystemStatus(LuaView));
			});

			Lua.set_function("soundscape_hash_map", [&Lua, &Session](sol::optional<sol::table> Options, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				float HashCellSize = 500.0f;
				FVector GridCenter = FVector::ZeroVector;

				if (Options.has_value())
				{
					sol::table Opts = Options.value();
					if (sol::optional<double> Width = Opts.get<sol::optional<double>>("hash_cell_size"))
					{
						HashCellSize = FMath::Max(1.0f, static_cast<float>(Width.value()));
					}
					if (sol::optional<sol::table> Center = Opts.get<sol::optional<sol::table>>("grid_center"))
					{
						ReadVector(Center.value(), GridCenter);
					}
				}

				USoundscapeColorPointHashMap* HashMap = NewObject<USoundscapeColorPointHashMap>(GetTransientPackage());
				if (!HashMap)
				{
					Session.Log(TEXT("[FAIL] soundscape_hash_map -> failed to create USoundscapeColorPointHashMap"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				HashMap->InitializeHash(HashCellSize, GridCenter);

				sol::table Handle = LuaView.create_table();
				TWeakObjectPtr<USoundscapeColorPointHashMap> WeakHashMap(HashMap);

				Handle.set_function("info", [WeakHashMap](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					return sol::make_object(InnerLua, BuildHashMapInfo(InnerLua, WeakHashMap.Get()));
				});

				Handle.set_function("clear", [WeakHashMap](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapeColorPointHashMap* Current = WeakHashMap.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					Current->ClearHash();
					return sol::make_object(InnerLua, BuildHashMapInfo(InnerLua, Current));
				});

				Handle.set_function("set_grid_center", [WeakHashMap](sol::table, sol::table Location, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapeColorPointHashMap* Current = WeakHashMap.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					FVector ParsedLocation = FVector::ZeroVector;
					ReadVector(Location, ParsedLocation);
					Current->SetGridCenterpoint(ParsedLocation);
					return sol::make_object(InnerLua, BuildHashMapInfo(InnerLua, Current));
				});

				Handle.set_function("add", [WeakHashMap, &Session](sol::table, sol::table Location, const std::string& TagArg, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapeColorPointHashMap* Current = WeakHashMap.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FGameplayTag Tag = ResolveGameplayTag(UTF8_TO_TCHAR(TagArg.c_str()), Session, TEXT("soundscape_hash_map.add"));
					if (!Tag.IsValid())
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FVector ParsedLocation = FVector::ZeroVector;
					ReadVector(Location, ParsedLocation);
					const bool bAdded = Current->AddColorPointToHash(ParsedLocation, Tag);
					return sol::make_object(InnerLua, bAdded);
				});

				Handle.set_function("add_array", [WeakHashMap, &Session](sol::table, sol::table Locations, const std::string& TagArg, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapeColorPointHashMap* Current = WeakHashMap.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FGameplayTag Tag = ResolveGameplayTag(UTF8_TO_TCHAR(TagArg.c_str()), Session, TEXT("soundscape_hash_map.add_array"));
					if (!Tag.IsValid())
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					TArray<FVector> ParsedLocations;
					for (const auto& Pair : Locations)
					{
						if (Pair.second.is<sol::table>())
						{
							FVector ParsedLocation = FVector::ZeroVector;
							ReadVector(Pair.second.as<sol::table>(), ParsedLocation);
							ParsedLocations.Add(ParsedLocation);
						}
					}
					Current->AddColorPointArrayToHash(ParsedLocations, Tag);
					return sol::make_object(InnerLua, BuildHashMapInfo(InnerLua, Current));
				});

				Handle.set_function("count", [WeakHashMap, &Session](sol::table, sol::table Location, const std::string& TagArg, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapeColorPointHashMap* Current = WeakHashMap.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FGameplayTag Tag = ResolveGameplayTag(UTF8_TO_TCHAR(TagArg.c_str()), Session, TEXT("soundscape_hash_map.count"));
					if (!Tag.IsValid())
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FVector ParsedLocation = FVector::ZeroVector;
					ReadVector(Location, ParsedLocation);
					return sol::make_object(InnerLua, Current->NumColorPointsInCell(ParsedLocation, Tag));
				});

				Handle.set_function("hash_index", [WeakHashMap](sol::table, sol::table Location, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapeColorPointHashMap* Current = WeakHashMap.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					FVector ParsedLocation = FVector::ZeroVector;
					ReadVector(Location, ParsedLocation);
					const FString HashIndex = FString::Printf(TEXT("%llu"), Current->CalculateHashIndex(ParsedLocation));
					return sol::make_object(InnerLua, std::string(TCHAR_TO_UTF8(*HashIndex)));
				});

				Handle.set_function("cell_center", [WeakHashMap](sol::table, sol::table Location, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapeColorPointHashMap* Current = WeakHashMap.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					FVector ParsedLocation = FVector::ZeroVector;
					ReadVector(Location, ParsedLocation);
					const FVector Center = Current->GetHashCellCenterpoint(ParsedLocation);
					sol::table Result = InnerLua.create_table();
					Result["x"] = Center.X;
					Result["y"] = Center.Y;
					Result["z"] = Center.Z;
					return sol::make_object(InnerLua, Result);
				});

				return sol::make_object(LuaView, Handle);
			});

			Lua.set_function("soundscape_hash_map_collection", [&Session](sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				USoundscapeColorPointHashMapCollection* Collection = NewObject<USoundscapeColorPointHashMapCollection>(GetTransientPackage());
				if (!Collection)
				{
					Session.Log(TEXT("[FAIL] soundscape_hash_map_collection -> failed to create USoundscapeColorPointHashMapCollection"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				Collection->InitializeCollection();

				TWeakObjectPtr<USoundscapeColorPointHashMapCollection> WeakCollection(Collection);
				sol::table Handle = LuaView.create_table();
				Handle.set_function("info", [WeakCollection](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					return sol::make_object(InnerLua, BuildHashMapCollectionInfo(InnerLua, WeakCollection.Get()));
				});
				Handle.set_function("clear", [WeakCollection](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapeColorPointHashMapCollection* Current = WeakCollection.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					Current->ClearColorPointHashMapCollection();
					return sol::make_object(InnerLua, BuildHashMapCollectionInfo(InnerLua, Current));
				});
				Handle.set_function("add_array", [WeakCollection, &Session](sol::table, sol::table Locations, const std::string& TagArg, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapeColorPointHashMapCollection* Current = WeakCollection.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FGameplayTag Tag = ResolveGameplayTag(UTF8_TO_TCHAR(TagArg.c_str()), Session, TEXT("soundscape_hash_map_collection.add_array"));
					if (!Tag.IsValid())
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					TArray<FVector> ParsedLocations;
					for (const auto& Pair : Locations)
					{
						if (Pair.second.is<sol::table>())
						{
							FVector ParsedLocation = FVector::ZeroVector;
							ReadVector(Pair.second.as<sol::table>(), ParsedLocation);
							ParsedLocations.Add(ParsedLocation);
						}
					}
					Current->AddColorPointArrayToHashMapCollection(ParsedLocations, Tag);
					return sol::make_object(InnerLua, BuildHashMapCollectionInfo(InnerLua, Current));
				});
				Handle.set_function("density", [WeakCollection, &Session](sol::table, sol::table Location, const std::string& TagArg, sol::optional<std::string> LodArg, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapeColorPointHashMapCollection* Current = WeakCollection.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FGameplayTag Tag = ResolveGameplayTag(UTF8_TO_TCHAR(TagArg.c_str()), Session, TEXT("soundscape_hash_map_collection.density"));
					if (!Tag.IsValid())
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FVector ParsedLocation = FVector::ZeroVector;
					ReadVector(Location, ParsedLocation);
					const FString LodValue = LodArg.has_value() ? UTF8_TO_TCHAR(LodArg.value().c_str()) : TEXT("LOD1");
					return sol::make_object(InnerLua, Current->GetColorPointHashMapCollectionDensity(ParsedLocation, Tag, ParseSoundscapeLOD(LodValue)));
				});
				return sol::make_object(LuaView, Handle);
			});

			Lua.set_function("soundscape_palette", [&Session](const std::string& PathArg, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				USoundscapePalette* Palette = LoadSoundscapePalette(UTF8_TO_TCHAR(PathArg.c_str()), Session, TEXT("soundscape_palette"));
				if (!Palette)
				{
					return sol::make_object(LuaView, sol::lua_nil);
				}

				TWeakObjectPtr<USoundscapePalette> WeakPalette(Palette);
				sol::table Handle = LuaView.create_table();

				Handle.set_function("info", [WeakPalette](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					return sol::make_object(InnerLua, BuildPaletteInfo(InnerLua, WeakPalette.Get()));
				});

				Handle.set_function("configure_query", [WeakPalette, &Session](sol::table, sol::table Options, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapePalette* Current = WeakPalette.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FGameplayTagContainer Tags;
					if (!ReadGameplayTags(Options.get<sol::object>("tags"), Session, TEXT("soundscape_palette.configure_query"), Tags))
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					const std::string ModeArg = Options.get_or<std::string>("mode", "any");
					const std::string DescriptionArg = Options.get_or<std::string>("description", "");
					Current->Modify();
					Current->SoundscapePalettePlaybackConditions = BuildTagQuery(
						UTF8_TO_TCHAR(ModeArg.c_str()),
						Tags,
						UTF8_TO_TCHAR(DescriptionArg.c_str()));
					Current->MarkPackageDirty();
					return sol::make_object(InnerLua, BuildPaletteInfo(InnerLua, Current));
				});

				Handle.set_function("clear_query", [WeakPalette](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapePalette* Current = WeakPalette.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					Current->Modify();
					Current->SoundscapePalettePlaybackConditions.Clear();
					Current->MarkPackageDirty();
					return sol::make_object(InnerLua, BuildPaletteInfo(InnerLua, Current));
				});

				Handle.set_function("matches", [WeakPalette, &Session](sol::table, sol::object TagsArg, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					USoundscapePalette* Current = WeakPalette.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FGameplayTagContainer Tags;
					if (!ReadGameplayTags(TagsArg, Session, TEXT("soundscape_palette.matches"), Tags))
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					return sol::make_object(InnerLua, Current->SoundscapePalettePlaybackConditions.Matches(Tags));
				});

				return sol::make_object(LuaView, Handle);
			});

			Lua.set_function("soundscape_active_color", [&Session](const std::string& PathArg, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				USoundscapeColor* Color = LoadSoundscapeColor(UTF8_TO_TCHAR(PathArg.c_str()), Session, TEXT("soundscape_active_color"));
				UObject* WorldContext = GetSoundscapeWorldContext(Session, TEXT("soundscape_active_color"));
				if (!Color || !WorldContext)
				{
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UActiveSoundscapeColor* ActiveColor = NewObject<UActiveSoundscapeColor>(WorldContext);
				if (!ActiveColor)
				{
					Session.Log(TEXT("[FAIL] soundscape_active_color -> failed to create UActiveSoundscapeColor"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				ActiveColor->SetParameterValues(Color);
#if WITH_EDITOR
				ActiveColor->BindToParameterChangeDelegate(Color);
#endif

				TWeakObjectPtr<UActiveSoundscapeColor> WeakActiveColor(ActiveColor);
				sol::table Handle = LuaView.create_table();
				Handle.set_function("info", [WeakActiveColor](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					return sol::make_object(InnerLua, BuildActiveColorInfo(InnerLua, WeakActiveColor.Get()));
				});
				Handle.set_function("play", [WeakActiveColor](sol::table, sol::optional<sol::table> Options, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UActiveSoundscapeColor* Current = WeakActiveColor.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					float Volume = 1.0f;
					float Pitch = 1.0f;
					float FadeIn = 1.0f;
					if (Options.has_value())
					{
						sol::table Opts = Options.value();
						Volume = static_cast<float>(Opts.get_or("volume", 1.0));
						Pitch = static_cast<float>(Opts.get_or("pitch", 1.0));
						FadeIn = static_cast<float>(Opts.get_or("fade_in", 1.0));
					}
					Current->Play(Volume, Pitch, FadeIn);
					return sol::make_object(InnerLua, BuildActiveColorInfo(InnerLua, Current));
				});
				Handle.set_function("stop", [WeakActiveColor](sol::table, sol::optional<sol::table> Options, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UActiveSoundscapeColor* Current = WeakActiveColor.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					float FadeOut = 1.0f;
					if (Options.has_value())
					{
						FadeOut = static_cast<float>(Options.value().get_or("fade_out", 1.0));
					}
					Current->Stop(FadeOut);
					return sol::make_object(InnerLua, BuildActiveColorInfo(InnerLua, Current));
				});
				return sol::make_object(LuaView, Handle);
			});

			Lua.set_function("soundscape_active_palette", [&Session](const std::string& PathArg, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				USoundscapePalette* Palette = LoadSoundscapePalette(UTF8_TO_TCHAR(PathArg.c_str()), Session, TEXT("soundscape_active_palette"));
				UObject* WorldContext = GetSoundscapeWorldContext(Session, TEXT("soundscape_active_palette"));
				if (!Palette || !WorldContext)
				{
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UActiveSoundscapePalette* ActivePalette = NewObject<UActiveSoundscapePalette>(WorldContext);
				if (!ActivePalette)
				{
					Session.Log(TEXT("[FAIL] soundscape_active_palette -> failed to create UActiveSoundscapePalette"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				ActivePalette->InitializeSettings(WorldContext, Palette);

				TWeakObjectPtr<UActiveSoundscapePalette> WeakActivePalette(ActivePalette);
				sol::table Handle = LuaView.create_table();
				Handle.set_function("info", [WeakActivePalette](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					return sol::make_object(InnerLua, BuildActivePaletteInfo(InnerLua, WeakActivePalette.Get()));
				});
				Handle.set_function("play", [WeakActivePalette](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UActiveSoundscapePalette* Current = WeakActivePalette.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					Current->Play();
					return sol::make_object(InnerLua, BuildActivePaletteInfo(InnerLua, Current));
				});
				Handle.set_function("stop", [WeakActivePalette](sol::table, sol::this_state InnerS) -> sol::object
				{
					sol::state_view InnerLua(InnerS);
					UActiveSoundscapePalette* Current = WeakActivePalette.Get();
					if (!Current)
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					Current->Stop();
					return sol::make_object(InnerLua, BuildActivePaletteInfo(InnerLua, Current));
				});
				return sol::make_object(LuaView, Handle);
			});
		}
	}

class FNSAI_SoundscapeModule : public IModuleInterface
{
public:
		virtual void StartupModule() override
		{
			NeoAssetTypeAliases::RegisterAliases(BuildSoundscapeAssetAliases());
			FNeoStackExtensionRegistrar::Get().RegisterExtension(BuildSoundscapeDescriptor());
			FNeoStackExtensionRegistrar::Get().RegisterLuaBinding(
				SoundscapeExtensionId,
				TEXT("Soundscape"),
				{
					{ TEXT("soundscape_subsystem_status()"), TEXT("Inspect whether USoundscapeSubsystem exists in the current editor world and why not"), TEXT("status table") },
					{ TEXT("soundscape_hash_map(opts?)"), TEXT("Create and inspect a transient USoundscapeColorPointHashMap; opts: hash_cell_size?, grid_center?"), TEXT("table or nil") },
					{ TEXT("soundscape_hash_map_collection()"), TEXT("Create and inspect a transient USoundscapeColorPointHashMapCollection across LOD maps"), TEXT("handle or nil") },
					{ TEXT("soundscape_palette(path)"), TEXT("Open a SoundscapePalette handle for GameplayTagQuery authoring and query matching"), TEXT("handle or nil") },
					{ TEXT("soundscape_active_color(path) / soundscape_active_palette(path)"), TEXT("Spawn Soundscape runtime agents and inspect Play/Stop IsPlaying state"), TEXT("handle or nil") }
				},
				FLuaBindingFunc::CreateStatic(&BindSoundscapeLua));
		}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(SoundscapeExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildSoundscapeAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_SoundscapeModule, NSAI_Soundscape_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAISoundscapeIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAISoundscapeIntegrationUnavailableModule, NSAI_Soundscape_Integration)
#endif
