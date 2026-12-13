// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Lua/LuaBindingRegistry.h"
#include "Tools/GuidedCheckTool.h"
#include "MCPGuidedCheck.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
void GuidedString(lua_State* L, const char* Key, const FString& Value)
{ const FTCHARToUTF8 Utf8(*Value); lua_pushlstring(L, Utf8.Get(), Utf8.Length()); lua_setfield(L, -2, Key); }
void GuidedNumber(lua_State* L, const char* Key, int32 Value)
{ lua_pushinteger(L, Value); lua_setfield(L, -2, Key); }
void GuidedBool(lua_State* L, const char* Key, bool Value)
{ lua_pushboolean(L, Value); lua_setfield(L, -2, Key); }
int GuidedFailure(lua_State* L, const FString& Error)
{ lua_pushnil(L); const FTCHARToUTF8 Utf8(*Error); lua_pushlstring(L, Utf8.Get(), Utf8.Length()); return 2; }
int GuidedCheck(lua_State* L)
{
	check(IsInGameThread());
	if (lua_gettop(L) != 1 || lua_type(L, 1) != LUA_TSTRING)
		return GuidedFailure(L, TEXT("guided_check expects exactly one fixed operation string."));
	size_t Bytes = 0; const char* Raw = lua_tolstring(L, 1, &Bytes);
	bool ContainsNul = false; if (Bytes <= 32) for (size_t Index = 0; Index < Bytes; ++Index) ContainsNul |= Raw[Index] == 0;
	if (Bytes > 32 || ContainsNul) return GuidedFailure(L, TEXT("Unknown guided check operation."));
	const FUTF8ToTCHAR Converted(Raw, static_cast<int32>(Bytes)); const FString Op(Converted.Length(), Converted.Get());
	if (Op.Equals(TEXT("verify_connection"), ESearchCase::CaseSensitive))
	{
		// Inspect this actual Lua state. Do not recursively create/execute another runner.
		NeoStackGuidedCheck::FToolEvidence Evidence; Evidence.ChallengeId = FGuid::NewGuid();
		lua_getglobal(L, "_VERSION"); size_t Length = 0;
		const char* Version = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &Length) : nullptr;
		if (Version && Length <= NeoStackGuidedCheck::MaxLuaVersionChars)
		{ const FUTF8ToTCHAR Text(Version, static_cast<int32>(Length)); Evidence.Checks.LuaVersion = FString(Text.Length(), Text.Get()); }
		lua_pop(L, 1); lua_getglobal(L, "help"); Evidence.Checks.bHelpAvailable = lua_isfunction(L, -1); lua_pop(L, 1);
		lua_getglobal(L, "open_asset"); Evidence.Checks.bAssetReadAvailable = lua_isfunction(L, -1); lua_pop(L, 1);
		if (!NeoStackGuidedCheck::ValidateEvidence(Evidence)) return GuidedFailure(L, TEXT("The Lua runtime or read-only bindings are unavailable."));
		lua_newtable(L); GuidedString(L, "lua_version", Evidence.Checks.LuaVersion);
		GuidedBool(L, "help_available", true); GuidedBool(L, "asset_read_available", true); return 1;
	}
	if (!Op.Equals(TEXT("inspect_open_level"), ESearchCase::CaseSensitive)) return GuidedFailure(L, TEXT("Unknown guided check operation."));
	NeoStackGuidedCheck::FLevel Level; FString Error;
	if (!UE::NeoStack::InspectCurrentGuidedEditorLevel(Level, Error)) return GuidedFailure(L, Error);
	lua_newtable(L); GuidedString(L, "worldType", TEXT("Editor")); GuidedString(L, "worldPackage", Level.WorldPackage);
	GuidedString(L, "currentLevelPackage", Level.CurrentLevelPackage); GuidedString(L, "scope", TEXT("current_editor_level_loaded_actor_sample"));
	GuidedNumber(L, "actorSlotsTotal", Level.ActorSlotsTotal); GuidedNumber(L, "slotsScanned", Level.SlotsScanned);
	GuidedNumber(L, "validActorsSeen", Level.ValidActorsSeen); GuidedBool(L, "sampleTruncated", Level.bSampleTruncated);
	lua_newtable(L); int32 Index = 0;
	for (const auto& Actor : Level.Actors)
	{ lua_newtable(L); GuidedString(L, "name", Actor.Name); GuidedString(L, "className", Actor.ClassName); lua_rawseti(L, -2, ++Index); }
	lua_setfield(L, -2, "actors"); return 1;
}
}
static TArray<FLuaFunctionDoc> GuidedCheckDocs = {
	{ TEXT("guided_check(operation)"), TEXT("Read-only: verify_connection checks this Lua state and core read bindings; inspect_open_level samples at most 512 actor slots and 16 names from the loaded current editor level, never PIE. Returns nil,error on unavailable editor/invalid operation. Does not load, edit or save. This Lua API never verifies an external client or completes onboarding."), TEXT("table or nil,error") }
};
REGISTER_LUA_BINDING(GuidedCheck, GuidedCheckDocs,
[](sol::state& Lua, FLuaSessionData&)
{ lua_pushcclosure(Lua.lua_state(), &GuidedCheck, 0); lua_setglobal(Lua.lua_state(), "guided_check"); });
