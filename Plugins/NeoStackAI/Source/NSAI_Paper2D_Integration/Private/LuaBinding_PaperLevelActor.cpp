#ifndef WITH_NSAI_PAPER2D_INTEGRATION
#define WITH_NSAI_PAPER2D_INTEGRATION 0
#endif
#if WITH_NSAI_PAPER2D_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

// Level-actor side of Paper 2D authoring. The asset side (open_asset
// enrichments) lives in LuaBinding_PaperSprite.cpp / LuaBinding_PaperTileMap.cpp;
// spawning is handled by the core level binding (open_level():add("actor",
// {class="PaperSpriteActor"})), and these verbs drive the spawned components.

#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaOwnedTransaction.h"
#include "Lua/LuaStr.h"
#include "Paper2DExtensionBinding.h"

#include "PaperSprite.h"
#include "PaperFlipbook.h"
#include "PaperTileMap.h"
#include "PaperTerrainMaterial.h"
#include "PaperSpriteComponent.h"
#include "PaperFlipbookComponent.h"
#include "PaperTileMapComponent.h"
#include "PaperGroupedSpriteComponent.h"
#include "PaperTerrainComponent.h"

#include "Editor.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

static TArray<FLuaFunctionDoc> PaperLevelActorDocs = {
	{ TEXT("paper2d_actor_configure(actor, {sprite=, flipbook=, tilemap=, terrain_material=, color={r,g,b,a}, playing=, playback_rate=})"),
	  TEXT("Drive the Paper 2D components of a placed actor (PaperSpriteActor, PaperFlipbookActor, PaperCharacter, PaperTileMapActor, PaperTerrainActor). Every key is validated before the first write, so a bad asset path changes nothing."),
	  TEXT("{changes[], changes_count} or nil on failure") },
	{ TEXT("grouped_sprite_add(actor, {sprite=, location=, rotation=, scale=, color=})"),
	  TEXT("Add one instance to the actor's UPaperGroupedSpriteComponent."),
	  TEXT("instance index (0-based) or nil") },
	{ TEXT("grouped_sprite_remove(actor, instance_index)"),
	  TEXT("Remove one instance from the actor's grouped sprite component."),
	  TEXT("true/false, nil on failure") },
	{ TEXT("grouped_sprite_update(actor, instance_index, {location=, rotation=, scale=, color=})"),
	  TEXT("Update the transform and/or color of one grouped sprite instance."),
	  TEXT("true or nil on failure") },
	{ TEXT("grouped_sprite_clear(actor)"),
	  TEXT("Remove every instance from the actor's grouped sprite component."),
	  TEXT("true or nil on failure") },
	{ TEXT("grouped_sprite_info(actor, instance_index)"),
	  TEXT("Read one grouped sprite instance: sprite path, location, rotation, scale, color."),
	  TEXT("{sprite, location, rotation, scale, color} or nil on failure") },
	{ TEXT("grouped_sprite_count(actor)"),
	  TEXT("Instance count on the actor's grouped sprite component."),
	  TEXT("integer or nil on failure") },
};

namespace
{
	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	AActor* FindLevelActor(UWorld* World, const FString& NameOrLabel)
	{
		if (!World)
		{
			return nullptr;
		}
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->GetActorLabel().Equals(NameOrLabel, ESearchCase::IgnoreCase)
				|| It->GetName().Equals(NameOrLabel, ESearchCase::IgnoreCase))
			{
				return *It;
			}
		}
		return nullptr;
	}

	// Resolves the actor and its grouped sprite component, logging the exact
	// recovery step for whichever half is missing.
	UPaperGroupedSpriteComponent* ResolveGroupedSprite(
		FLuaSessionData& Session,
		const TCHAR* Verb,
		const FString& ActorName,
		AActor*& OutActor)
	{
		OutActor = nullptr;
		UWorld* World = GetEditorWorld();
		if (!World)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> no editor world. Open a level first."), Verb));
			return nullptr;
		}
		AActor* Actor = FindLevelActor(World, ActorName);
		if (!Actor)
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] %s -> actor '%s' not found. Pass the label or name shown by open_level():list(\"actors\")."),
				Verb, *ActorName));
			return nullptr;
		}
		UPaperGroupedSpriteComponent* Grouped = Actor->FindComponentByClass<UPaperGroupedSpriteComponent>();
		if (!Grouped)
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] %s -> actor '%s' has no UPaperGroupedSpriteComponent. Add one with add_component(\"%s\", {type=\"PaperGroupedSpriteComponent\"})."),
				Verb, *ActorName, *ActorName));
			return nullptr;
		}
		OutActor = Actor;
		return Grouped;
	}

	FVector ReadVector(const sol::table& Params, const char* Key, const FVector& Default)
	{
		sol::optional<sol::table> T = Params.get<sol::optional<sol::table>>(Key);
		if (!T.has_value())
		{
			return Default;
		}
		return FVector(
			static_cast<FVector::FReal>(T.value().get_or("x", static_cast<double>(Default.X))),
			static_cast<FVector::FReal>(T.value().get_or("y", static_cast<double>(Default.Y))),
			static_cast<FVector::FReal>(T.value().get_or("z", static_cast<double>(Default.Z))));
	}

	FRotator ReadRotator(const sol::table& Params, const char* Key, const FRotator& Default = FRotator::ZeroRotator)
	{
		sol::optional<sol::table> T = Params.get<sol::optional<sol::table>>(Key);
		if (!T.has_value())
		{
			return Default;
		}
		return FRotator(
			static_cast<FRotator::FReal>(T.value().get_or("pitch", static_cast<double>(Default.Pitch))),
			static_cast<FRotator::FReal>(T.value().get_or("yaw", static_cast<double>(Default.Yaw))),
			static_cast<FRotator::FReal>(T.value().get_or("roll", static_cast<double>(Default.Roll))));
	}

	// Rejects keys the verb does not understand so a typo cannot produce a
	// partial configuration that looks successful.
	bool RejectUnknownKeys(FLuaSessionData& Session, const TCHAR* Verb, const sol::table& Params, std::initializer_list<const char*> Allowed)
	{
		TArray<FString> Unknown;
		for (const auto& Pair : Params)
		{
			if (Pair.first.get_type() != sol::type::string)
			{
				Unknown.Add(TEXT("<non-string key>"));
				continue;
			}
			const std::string Key = Pair.first.as<std::string>();
			bool bKnown = false;
			for (const char* Candidate : Allowed)
			{
				if (Key == Candidate) { bKnown = true; break; }
			}
			if (!bKnown)
			{
				Unknown.Add(NeoLuaStr::ToFString(Key));
			}
		}
		if (Unknown.IsEmpty())
		{
			return false;
		}
		TArray<FString> AllowedNames;
		for (const char* Candidate : Allowed)
		{
			AllowedNames.Add(NeoLuaStr::ToFString(Candidate));
		}
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> unknown key(s): %s. Allowed: %s. Nothing was changed."),
			Verb, *FString::Join(Unknown, TEXT(", ")), *FString::Join(AllowedNames, TEXT(", "))));
		return true;
	}

	sol::table VectorToTable(sol::state_view Lua, const FVector& V)
	{
		sol::table T = Lua.create_table();
		T["x"] = V.X; T["y"] = V.Y; T["z"] = V.Z;
		return T;
	}

	sol::table RotatorToTable(sol::state_view Lua, const FRotator& R)
	{
		sol::table T = Lua.create_table();
		T["pitch"] = R.Pitch; T["yaw"] = R.Yaw; T["roll"] = R.Roll;
		return T;
	}

	sol::table ColorToTable(sol::state_view Lua, const FLinearColor& C)
	{
		sol::table T = Lua.create_table();
		T["r"] = C.R; T["g"] = C.G; T["b"] = C.B; T["a"] = C.A;
		return T;
	}

	bool TryReadColor(const sol::table& Params, const char* Key, FLinearColor& OutColor)
	{
		sol::optional<sol::table> T = Params.get<sol::optional<sol::table>>(Key);
		if (!T.has_value())
		{
			return false;
		}
		OutColor = FLinearColor(
			static_cast<float>(T.value().get_or("r", 1.0)),
			static_cast<float>(T.value().get_or("g", 1.0)),
			static_cast<float>(T.value().get_or("b", 1.0)),
			static_cast<float>(T.value().get_or("a", 1.0)));
		return true;
	}

	// UPaperGroupedSpriteComponent (5.5-5.8) only inserts an InstanceBodies entry
	// for a new instance when the sprite has a BodySetup
	// (PaperGroupedSpriteComponent.cpp SetupNewInstanceData), but
	// UpdateInstanceTransform indexes InstanceBodies[Index] unconditionally once
	// physics state exists. Any collision-less sprite therefore asserts
	// "Array index out of bounds" on the next transform update. Recreating the
	// physics state rebuilds InstanceBodies to the full instance count
	// (CreateAllInstanceBodies stores nullptr for body-less sprites), which the
	// engine's own update path handles. Ledger: CR-058.
	void ResyncInstanceBodies(UPaperGroupedSpriteComponent* Grouped)
	{
		if (Grouped && Grouped->IsPhysicsStateCreated())
		{
			Grouped->RecreatePhysicsState();
		}
	}

	sol::table MakeChangeResult(sol::state_view Lua, const TArray<FString>& Changes)
	{
		sol::table Result = Lua.create_table();
		sol::table List = Lua.create_table();
		for (int32 Index = 0; Index < Changes.Num(); ++Index)
		{
			List[Index + 1] = TCHAR_TO_UTF8(*Changes[Index]);
		}
		Result["changes"] = List;
		Result["changes_count"] = Changes.Num();
		return Result;
	}
}

static void BindPaperLevelActor(sol::state& Lua, FLuaSessionData& Session)
{
	// paper2d_actor_configure(actor_name, params)
	// Everything is resolved and validated before the transaction opens, so a
	// rejected key leaves the actor and its package exactly as they were —
	// there is no post-write failure path to compensate for.
	Lua.set_function("paper2d_actor_configure", [&Session](const std::string& ActorName, sol::table Params, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const FString FActorName = NeoLuaStr::ToFString(ActorName);

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			Session.Log(TEXT("[FAIL] paper2d_actor_configure -> no editor world. Open a level first."));
			return sol::lua_nil;
		}
		AActor* Actor = FindLevelActor(World, FActorName);
		if (!Actor)
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] paper2d_actor_configure -> actor '%s' not found. Pass the label or name shown by open_level():list(\"actors\")."),
				*FActorName));
			return sol::lua_nil;
		}

		if (RejectUnknownKeys(Session, TEXT("paper2d_actor_configure"), Params,
			{ "sprite", "flipbook", "tilemap", "terrain_material", "color", "playing", "playback_rate" }))
		{
			return sol::lua_nil;
		}

		UPaperSpriteComponent* SpriteComp = Actor->FindComponentByClass<UPaperSpriteComponent>();
		UPaperFlipbookComponent* FlipbookComp = Actor->FindComponentByClass<UPaperFlipbookComponent>();
		UPaperTileMapComponent* TileMapComp = Actor->FindComponentByClass<UPaperTileMapComponent>();
		UPaperTerrainComponent* TerrainComp = Actor->FindComponentByClass<UPaperTerrainComponent>();

		auto MissingComponent = [&Session, &FActorName](const TCHAR* Key, const TCHAR* ComponentName) -> sol::object
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] paper2d_actor_configure -> '%s' needs a %s on actor '%s'. Spawn a Paper 2D actor class (e.g. PaperSpriteActor, PaperFlipbookActor, PaperTileMapActor) or add the component first."),
				Key, ComponentName, *FActorName));
			return sol::lua_nil;
		};

		// ---- validation pass (no writes) ----
		UPaperSprite* Sprite = nullptr;
		if (sol::optional<std::string> V = Params.get<sol::optional<std::string>>("sprite"))
		{
			if (!SpriteComp) return MissingComponent(TEXT("sprite"), TEXT("UPaperSpriteComponent"));
			const FString Path = NeoLuaStr::ToFStringOpt(V);
			Sprite = NeoLuaAsset::Resolve<UPaperSprite>(Path);
			if (!Sprite)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] paper2d_actor_configure -> sprite asset not found: %s. Pass a /Game/... UPaperSprite path."), *Path));
				return sol::lua_nil;
			}
		}

		UPaperFlipbook* Flipbook = nullptr;
		if (sol::optional<std::string> V = Params.get<sol::optional<std::string>>("flipbook"))
		{
			if (!FlipbookComp) return MissingComponent(TEXT("flipbook"), TEXT("UPaperFlipbookComponent"));
			const FString Path = NeoLuaStr::ToFStringOpt(V);
			Flipbook = NeoLuaAsset::Resolve<UPaperFlipbook>(Path);
			if (!Flipbook)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] paper2d_actor_configure -> flipbook asset not found: %s. Pass a /Game/... UPaperFlipbook path."), *Path));
				return sol::lua_nil;
			}
		}

		UPaperTileMap* TileMap = nullptr;
		if (sol::optional<std::string> V = Params.get<sol::optional<std::string>>("tilemap"))
		{
			if (!TileMapComp) return MissingComponent(TEXT("tilemap"), TEXT("UPaperTileMapComponent"));
			const FString Path = NeoLuaStr::ToFStringOpt(V);
			TileMap = NeoLuaAsset::Resolve<UPaperTileMap>(Path);
			if (!TileMap)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] paper2d_actor_configure -> tilemap asset not found: %s. Pass a /Game/... UPaperTileMap path."), *Path));
				return sol::lua_nil;
			}
		}

		UPaperTerrainMaterial* TerrainMaterial = nullptr;
		if (sol::optional<std::string> V = Params.get<sol::optional<std::string>>("terrain_material"))
		{
			if (!TerrainComp) return MissingComponent(TEXT("terrain_material"), TEXT("UPaperTerrainComponent"));
			const FString Path = NeoLuaStr::ToFStringOpt(V);
			TerrainMaterial = NeoLuaAsset::Resolve<UPaperTerrainMaterial>(Path);
			if (!TerrainMaterial)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] paper2d_actor_configure -> terrain_material asset not found: %s. Pass a /Game/... UPaperTerrainMaterial path."), *Path));
				return sol::lua_nil;
			}
		}

		FLinearColor Color = FLinearColor::White;
		const bool bHasColor = TryReadColor(Params, "color", Color);
		if (bHasColor && !SpriteComp && !FlipbookComp)
		{
			return MissingComponent(TEXT("color"), TEXT("UPaperSpriteComponent or UPaperFlipbookComponent"));
		}

		sol::optional<bool> Playing = Params.get<sol::optional<bool>>("playing");
		if (Playing.has_value() && !FlipbookComp)
		{
			return MissingComponent(TEXT("playing"), TEXT("UPaperFlipbookComponent"));
		}
		sol::optional<double> PlaybackRate = Params.get<sol::optional<double>>("playback_rate");
		if (PlaybackRate.has_value() && !FlipbookComp)
		{
			return MissingComponent(TEXT("playback_rate"), TEXT("UPaperFlipbookComponent"));
		}

		if (!Sprite && !Flipbook && !TileMap && !TerrainMaterial && !bHasColor
			&& !Playing.has_value() && !PlaybackRate.has_value())
		{
			Session.Log(TEXT("[FAIL] paper2d_actor_configure -> nothing to do. Pass at least one of: sprite, flipbook, tilemap, terrain_material, color, playing, playback_rate."));
			return sol::lua_nil;
		}

		// ---- mutation pass (transactional; Modify() before every first write) ----
		TArray<FString> Changes;
		const FNeoOwnedScopedTransaction Transaction(FText::FromString(TEXT("Lua: Configure Paper2D Actor")));
		Actor->Modify();

		if (Sprite)
		{
			SpriteComp->Modify();
			SpriteComp->SetSprite(Sprite);
			Changes.Add(TEXT("sprite"));
		}
		if (Flipbook)
		{
			FlipbookComp->Modify();
			FlipbookComp->SetFlipbook(Flipbook);
			Changes.Add(TEXT("flipbook"));
		}
		if (TileMap)
		{
			TileMapComp->Modify();
			TileMapComp->SetTileMap(TileMap);
			Changes.Add(TEXT("tilemap"));
		}
		if (TerrainMaterial)
		{
			FProperty* TerrainProp = FindFProperty<FProperty>(
				UPaperTerrainComponent::StaticClass(),
				GET_MEMBER_NAME_CHECKED(UPaperTerrainComponent, TerrainMaterial));
			TerrainComp->Modify();
			if (TerrainProp)
			{
				TerrainComp->PreEditChange(TerrainProp);
			}
			TerrainComp->TerrainMaterial = TerrainMaterial;
			if (TerrainProp)
			{
				FPropertyChangedEvent ChangedEvent(TerrainProp, EPropertyChangeType::ValueSet);
				TerrainComp->PostEditChangeProperty(ChangedEvent);
			}
			Changes.Add(TEXT("terrain_material"));
		}
		if (bHasColor)
		{
			if (SpriteComp)
			{
				SpriteComp->Modify();
				SpriteComp->SetSpriteColor(Color);
			}
			else
			{
				FlipbookComp->Modify();
				FlipbookComp->SetSpriteColor(Color);
			}
			Changes.Add(TEXT("color"));
		}
		if (Playing.has_value())
		{
			FlipbookComp->Modify();
			if (Playing.value())
			{
				FlipbookComp->Play();
			}
			else
			{
				FlipbookComp->Stop();
			}
			Changes.Add(TEXT("playing"));
		}
		if (PlaybackRate.has_value())
		{
			FlipbookComp->Modify();
			FlipbookComp->SetPlayRate(static_cast<float>(PlaybackRate.value()));
			Changes.Add(TEXT("playback_rate"));
		}

		Session.Log(FString::Printf(TEXT("[OK] paper2d_actor_configure('%s') -> %s"),
			*FActorName, *FString::Join(Changes, TEXT(", "))));
		return MakeChangeResult(LuaView, Changes);
	});

	// grouped_sprite_add(actor_name, {sprite=..., location=, rotation=, scale=, color=})
	Lua.set_function("grouped_sprite_add", [&Session](const std::string& ActorName, sol::table Params, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const FString FActorName = NeoLuaStr::ToFString(ActorName);
		AActor* Actor = nullptr;
		UPaperGroupedSpriteComponent* Grouped = ResolveGroupedSprite(Session, TEXT("grouped_sprite_add"), FActorName, Actor);
		if (!Grouped)
		{
			return sol::lua_nil;
		}

		if (RejectUnknownKeys(Session, TEXT("grouped_sprite_add"), Params, { "sprite", "location", "rotation", "scale", "color" }))
		{
			return sol::lua_nil;
		}
		const FString SpritePath = NeoLuaStr::ToFString(Params.get_or("sprite", std::string()));
		UPaperSprite* Sprite = SpritePath.IsEmpty() ? nullptr : NeoLuaAsset::Resolve<UPaperSprite>(SpritePath);
		if (!Sprite)
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] grouped_sprite_add -> sprite asset not found: '%s'. Pass {sprite=\"/Game/...\"} with a valid UPaperSprite path."),
				*SpritePath));
			return sol::lua_nil;
		}

		const FTransform InstanceTransform(
			ReadRotator(Params, "rotation"),
			ReadVector(Params, "location", FVector::ZeroVector),
			ReadVector(Params, "scale", FVector::OneVector));
		FLinearColor Color = FLinearColor::White;
		TryReadColor(Params, "color", Color);

		const FNeoOwnedScopedTransaction Transaction(FText::FromString(TEXT("Lua: Add Grouped Sprite Instance")));
		Actor->Modify();
		Grouped->Modify();
		const int32 InstanceIndex = Grouped->AddInstance(InstanceTransform, Sprite, /*bWorldSpace=*/ false, Color);
		ResyncInstanceBodies(Grouped);

		Session.Log(FString::Printf(TEXT("[OK] grouped_sprite_add('%s') -> instance %d (total=%d)"),
			*FActorName, InstanceIndex, Grouped->GetInstanceCount()));
		return sol::make_object(LuaView, InstanceIndex);
	});

	// grouped_sprite_remove(actor_name, instance_index)
	Lua.set_function("grouped_sprite_remove", [&Session](const std::string& ActorName, int Index, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const FString FActorName = NeoLuaStr::ToFString(ActorName);
		AActor* Actor = nullptr;
		UPaperGroupedSpriteComponent* Grouped = ResolveGroupedSprite(Session, TEXT("grouped_sprite_remove"), FActorName, Actor);
		if (!Grouped)
		{
			return sol::lua_nil;
		}
		if (Index < 0 || Index >= Grouped->GetInstanceCount())
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] grouped_sprite_remove -> index %d out of range (count=%d). Indices are 0-based."),
				Index, Grouped->GetInstanceCount()));
			return sol::lua_nil;
		}

		const FNeoOwnedScopedTransaction Transaction(FText::FromString(TEXT("Lua: Remove Grouped Sprite Instance")));
		Actor->Modify();
		Grouped->Modify();
		const bool bRemoved = Grouped->RemoveInstance(Index);

		Session.Log(FString::Printf(TEXT("[OK] grouped_sprite_remove('%s', %d) -> %s (remaining=%d)"),
			*FActorName, Index, bRemoved ? TEXT("removed") : TEXT("failed"), Grouped->GetInstanceCount()));
		return sol::make_object(LuaView, bRemoved);
	});

	// grouped_sprite_update(actor_name, instance_index, {location=, rotation=, scale=, color=})
	Lua.set_function("grouped_sprite_update", [&Session](const std::string& ActorName, int Index, sol::table Params, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const FString FActorName = NeoLuaStr::ToFString(ActorName);
		AActor* Actor = nullptr;
		UPaperGroupedSpriteComponent* Grouped = ResolveGroupedSprite(Session, TEXT("grouped_sprite_update"), FActorName, Actor);
		if (!Grouped)
		{
			return sol::lua_nil;
		}
		if (Index < 0 || Index >= Grouped->GetInstanceCount())
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] grouped_sprite_update -> index %d out of range (count=%d). Indices are 0-based."),
				Index, Grouped->GetInstanceCount()));
			return sol::lua_nil;
		}

		if (RejectUnknownKeys(Session, TEXT("grouped_sprite_update"), Params, { "location", "rotation", "scale", "color" }))
		{
			return sol::lua_nil;
		}
		const bool bHasTransform =
			Params.get<sol::optional<sol::table>>("location").has_value()
			|| Params.get<sol::optional<sol::table>>("rotation").has_value()
			|| Params.get<sol::optional<sol::table>>("scale").has_value();
		FLinearColor Color = FLinearColor::White;
		const bool bHasColor = TryReadColor(Params, "color", Color);
		if (!bHasTransform && !bHasColor)
		{
			Session.Log(TEXT("[FAIL] grouped_sprite_update -> nothing to do. Pass at least one of: location, rotation, scale, color."));
			return sol::lua_nil;
		}

		// Partial update: every omitted key (and every omitted axis inside a
		// supplied key) keeps the instance's current value.
		FTransform Current;
		if (bHasTransform && !Grouped->GetInstanceTransform(Index, Current, /*bWorldSpace=*/ false))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] grouped_sprite_update -> could not read instance %d. Nothing was changed."), Index));
			return sol::lua_nil;
		}

		TArray<FString> Changes;
		const FNeoOwnedScopedTransaction Transaction(FText::FromString(TEXT("Lua: Update Grouped Sprite Instance")));
		Actor->Modify();
		Grouped->Modify();

		if (bHasTransform)
		{
			const FTransform InstanceTransform(
				ReadRotator(Params, "rotation", Current.Rotator()),
				ReadVector(Params, "location", Current.GetLocation()),
				ReadVector(Params, "scale", Current.GetScale3D()));
			// Instances added outside this binding (details panel, Blueprint) can
			// leave InstanceBodies short; resync before the engine indexes it.
			ResyncInstanceBodies(Grouped);
			Grouped->UpdateInstanceTransform(Index, InstanceTransform);
			Changes.Add(TEXT("transform"));
		}
		if (bHasColor)
		{
			Grouped->UpdateInstanceColor(Index, Color);
			Changes.Add(TEXT("color"));
		}

		Session.Log(FString::Printf(TEXT("[OK] grouped_sprite_update('%s', %d) -> %s"),
			*FActorName, Index, *FString::Join(Changes, TEXT(", "))));
		return sol::make_object(LuaView, true);
	});

	// grouped_sprite_clear(actor_name)
	Lua.set_function("grouped_sprite_clear", [&Session](const std::string& ActorName, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const FString FActorName = NeoLuaStr::ToFString(ActorName);
		AActor* Actor = nullptr;
		UPaperGroupedSpriteComponent* Grouped = ResolveGroupedSprite(Session, TEXT("grouped_sprite_clear"), FActorName, Actor);
		if (!Grouped)
		{
			return sol::lua_nil;
		}

		const int32 PreviousCount = Grouped->GetInstanceCount();
		const FNeoOwnedScopedTransaction Transaction(FText::FromString(TEXT("Lua: Clear Grouped Sprite Instances")));
		Actor->Modify();
		Grouped->Modify();
		Grouped->ClearInstances();

		Session.Log(FString::Printf(TEXT("[OK] grouped_sprite_clear('%s') -> %d instances cleared"), *FActorName, PreviousCount));
		return sol::make_object(LuaView, true);
	});

	// grouped_sprite_count(actor_name) -> integer
	// grouped_sprite_info(actor_name, instance_index) -> {sprite, location, rotation, scale, color}
	Lua.set_function("grouped_sprite_info", [&Session](const std::string& ActorName, int Index, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const FString FActorName = NeoLuaStr::ToFString(ActorName);
		AActor* Actor = nullptr;
		UPaperGroupedSpriteComponent* Grouped = ResolveGroupedSprite(Session, TEXT("grouped_sprite_info"), FActorName, Actor);
		if (!Grouped)
		{
			return sol::lua_nil;
		}
		if (Index < 0 || Index >= Grouped->GetInstanceCount())
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] grouped_sprite_info -> index %d out of range (count=%d). Indices are 0-based."),
				Index, Grouped->GetInstanceCount()));
			return sol::lua_nil;
		}
		FTransform InstanceTransform;
		if (!Grouped->GetInstanceTransform(Index, InstanceTransform, /*bWorldSpace=*/ false))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] grouped_sprite_info -> could not read instance %d"), Index));
			return sol::lua_nil;
		}
		const FSpriteInstanceData& Data = Grouped->GetPerInstanceSpriteData()[Index];
		sol::table Result = LuaView.create_table();
		Result["sprite"] = Data.SourceSprite ? TCHAR_TO_UTF8(*Data.SourceSprite->GetPathName()) : "";
		Result["location"] = VectorToTable(LuaView, InstanceTransform.GetLocation());
		Result["rotation"] = RotatorToTable(LuaView, InstanceTransform.Rotator());
		Result["scale"] = VectorToTable(LuaView, InstanceTransform.GetScale3D());
		// Paper2D stores ToFColor(/*bSRGB=*/ false); FLinearColor(FColor) would re-apply the sRGB curve.
		Result["color"] = ColorToTable(LuaView, Data.VertexColor.ReinterpretAsLinear());
		return Result;
	});

	Lua.set_function("grouped_sprite_count", [&Session](const std::string& ActorName, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const FString FActorName = NeoLuaStr::ToFString(ActorName);
		AActor* Actor = nullptr;
		UPaperGroupedSpriteComponent* Grouped = ResolveGroupedSprite(Session, TEXT("grouped_sprite_count"), FActorName, Actor);
		if (!Grouped)
		{
			return sol::lua_nil;
		}
		return sol::make_object(LuaView, Grouped->GetInstanceCount());
	});
}

namespace NSAIPaper2DExtension
{
	const TArray<FLuaFunctionDoc>& GetPaperLevelActorLuaDocs()
	{
		return PaperLevelActorDocs;
	}

	void BindPaperLevelActorLua(sol::state& Lua, FLuaSessionData& Session)
	{
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("Paper2D")))
		{
			Session.Log(TEXT("[WARN] Paper2D plugin is not loaded. Enable it in Edit > Plugins to use this feature."));
			return;
		}
		BindPaperLevelActor(Lua, Session);
	}
}

#endif
