// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FNeoStackToolRegistry;
class FNeoStackToolBase;

namespace UE::NeoStack
{
	/** The tool agents use to repair a licence refusal: sign in, verify a Fab
	 *  order, pick an organization, link the open project. Exempt from the
	 *  registry's entitlement gate. */
	inline const TCHAR* AccountToolName = TEXT("neostack_account");

	void RegisterAccountTool(FNeoStackToolRegistry& Registry);
	bool IsOwnedAccountTool(const FNeoStackToolBase* Tool);
}
