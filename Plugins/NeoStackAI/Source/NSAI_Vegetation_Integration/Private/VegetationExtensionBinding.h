#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }
class FNeoStackExtensionRegistrar;

namespace NSAIVegetationExtension
{
	/** Class path of the PVE export node settings (UPVExportSettings is not exported; reflection only). */
	const TCHAR* ExportSettingsClassPath();

	const TArray<FLuaFunctionDoc>& GetVegetationLuaDocs();
	void BindVegetationLua(sol::state& Lua, FLuaSessionData& Session);

	/** Registers the ProceduralVegetation asset capability (_enrich_vegetation + inner-graph resolver). */
	void RegisterCapabilities(FNeoStackExtensionRegistrar& Registrar, const FString& ExtensionId);
}
