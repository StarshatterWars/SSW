// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * Standing instructions every agent receives alongside the user's own system
 * prompt append (native chat, ACP session meta, and the first/every-message
 * delivery modes). They make a refused tool call self-healing: the agent acts
 * on the machine-readable code once, then retries once, instead of reading
 * the refusal aloud to the user.
 */
namespace NeoStackAgentRules
{
	inline const TCHAR* EntitlementRules = TEXT(
		"NeoStack licence handling: if a NeoStack tool result starts with `neostack.entitlement.`, "
		"read the code that follows it. For `sign_in_required` call the `neostack_account` tool with "
		"action `sign_in` and wait for it to finish. For `org_required` call `neostack_account` with "
		"`list_orgs`, ask the user which organization to use if there is more than one, then call it "
		"with `select_org`. For `not_entitled`, ask the user for the Order ID printed on their Epic "
		"Games receipt (the letter A followed by 16 digits) and call `neostack_account` with "
		"`verify_order` and that exact id; never guess, invent, or reuse an order id. Do each of "
		"these at most once, then retry the original tool call once. Stop and tell the user when the "
		"code is `verification_locked`, `offline_no_lease`, `offline_lease_expired`, or when "
		"`verification_pending` persists after one retry.");
}
