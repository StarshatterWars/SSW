// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Small exported surface of the Chooser Lua binding so sibling integration
// modules (PoseSearch's FPoseSearchColumn support) can reuse its binding
// parser and parameter-binding logic instead of duplicating it.

#pragma once

#include "CoreMinimal.h"

#ifndef SOL_ALL_SAFETIES_ON
#define SOL_ALL_SAFETIES_ON 1
#endif
#include <sol/sol.hpp>

class UChooserTable;
class UScriptStruct;
struct FInstancedStruct;

struct FNSAIChooserBindingRequest
{
	/** Zero-based context index. */
	int32 ContextIndex = INDEX_NONE;
	TArray<FName> PropertyChain;
	bool bRoot = false;
	FString DisplayName;
};

namespace NSAIChooserBindingApi
{
	/** Parses {context=, property=|path=, root=, display_name=} (same shape as add_column's binding table). */
	NSAI_CHOOSER_INTEGRATION_API bool ParseSpec(const sol::table& Table, FNSAIChooserBindingRequest& OutSpec, FString& OutError);

	/**
	 * Binds a chooser parameter FInstancedStruct (an input or an output parameter of any column type)
	 * to a context property. ParameterType is a FChooserParameterBase-derived struct such as
	 * FFloatContextProperty. bIsOutput enforces the Write/ReadWrite context direction.
	 */
	NSAI_CHOOSER_INTEGRATION_API bool ApplyParameterBinding(FInstancedStruct& Parameter, const UScriptStruct* ParameterType, UChooserTable* CT,
		const FNSAIChooserBindingRequest& Spec, bool bIsOutput, FString& OutError);

	/** Adds is_bound / binding_type / context / property fields describing a parameter binding. */
	NSAI_CHOOSER_INTEGRATION_API void DescribeParameterBinding(sol::table& Entry, const FInstancedStruct& Parameter);
}
