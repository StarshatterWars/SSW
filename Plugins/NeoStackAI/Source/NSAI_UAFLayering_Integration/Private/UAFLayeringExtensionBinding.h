// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIUAFLayeringExtension
{
	const TArray<FLuaFunctionDoc>& GetUAFLayeringLuaDocs();
	void BindUAFLayeringLua(sol::state& Lua, FLuaSessionData& Session);

	// Native helpers shared with the automation tests.
	// True when /Script/UAFLayering.UAFLayerStack resolves (plugin loaded).
	bool IsLayerStackClassAvailable();
	// Create a UUAFLayerStack through the engine factory (UUAFLayerStackFactory is found by
	// SupportedClass, exactly like core create_asset). PackagePath is e.g. /Game/_BindingTests.
	UObject* CreateLayerStackAsset(const FString& PackagePath, const FString& AssetName, FString& OutError);
}
