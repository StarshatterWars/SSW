// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "EntitlementClient.h"
#include "Misc/AutomationTest.h"

/**
 * Every refusal carries a stable code the agent can act on, and the copy
 * behind each code keeps the rule: only a real "not entitled"
 * verdict may send anyone to billing or sign-in; transient states must read
 * as transient. The codes are part of the agent contract (NeoStackAgentRules.h
 * and the neostack_account tool description name them), so they are locked
 * here.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEntitlementRefusalCodeTest,
	"NeoStack.Entitlement.RefusalCodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEntitlementRefusalCodeTest::RunTest(const FString&)
{
	struct FCase { EEntitlementRefusal Refusal; const TCHAR* Token; bool bMayMentionBilling; bool bMaySayNoAction; };
	const FCase Cases[] = {
		{ EEntitlementRefusal::SignInRequired, TEXT("sign_in_required"), false, false },
		{ EEntitlementRefusal::VerificationPending, TEXT("verification_pending"), false, true },
		{ EEntitlementRefusal::OrgRequired, TEXT("org_required"), false, false },
		{ EEntitlementRefusal::NotEntitled, TEXT("not_entitled"), true, false },
		{ EEntitlementRefusal::OfflineNoLease, TEXT("offline_no_lease"), false, true },
		{ EEntitlementRefusal::OfflineLeaseExpired, TEXT("offline_lease_expired"), false, true },
		{ EEntitlementRefusal::VerificationLocked, TEXT("verification_locked"), false, true },
	};
	for (const FCase& Case : Cases)
	{
		const FEntitlementRefusalMessage Message = FEntitlementClient::RefusalFor(Case.Refusal);
		TestEqual(FString::Printf(TEXT("%s token"), Case.Token), Message.Code, FString(Case.Token));
		TestTrue(FString::Printf(TEXT("%s output carries the prefixed code"), Case.Token),
			Message.Output.StartsWith(FString::Printf(TEXT("neostack.entitlement.%s: "), Case.Token)));
		TestTrue(FString::Printf(TEXT("%s has a sentence after the code"), Case.Token),
			Message.Output.Len() > FCString::Strlen(Case.Token) + 30);
		if (!Case.bMayMentionBilling)
		{
			TestFalse(FString::Printf(TEXT("%s never mentions billing"), Case.Token),
				Message.Output.Contains(TEXT("billing"), ESearchCase::IgnoreCase));
		}
	}

	TestEqual(TEXT("None has no token"), FString(FEntitlementClient::RefusalCodeToken(EEntitlementRefusal::None)), FString());
	TestFalse(TEXT("None has no prefix"), FEntitlementClient::RefusalFor(EEntitlementRefusal::None).Output.StartsWith(TEXT("neostack.entitlement.")));

	// The actionable codes name the exact tool action the agent must call.
	const FString SignIn = FEntitlementClient::RefusalText(EEntitlementRefusal::SignInRequired);
	TestTrue(TEXT("sign_in_required names the tool"), SignIn.Contains(TEXT("neostack_account")));
	TestTrue(TEXT("sign_in_required names the action"), SignIn.Contains(TEXT("sign_in")));
	TestTrue(TEXT("sign_in_required says once then retry once"), SignIn.Contains(TEXT("once")));
	const FString Org = FEntitlementClient::RefusalText(EEntitlementRefusal::OrgRequired);
	TestTrue(TEXT("org_required names list_orgs"), Org.Contains(TEXT("list_orgs")));
	TestTrue(TEXT("org_required names select_org"), Org.Contains(TEXT("select_org")));
	TestFalse(TEXT("org_required is not a network fault"), Org.Contains(TEXT("could not be reached")));
	const FString NotEntitled = FEntitlementClient::RefusalText(EEntitlementRefusal::NotEntitled);
	TestTrue(TEXT("not_entitled still points at billing"), NotEntitled.Contains(TEXT("neostack.dev/billing")));
	TestTrue(TEXT("not_entitled still offers sign-in"), NotEntitled.Contains(TEXT("Sign in")));
	TestTrue(TEXT("not_entitled offers Fab order verification"), NotEntitled.Contains(TEXT("verify_order")));
	TestTrue(TEXT("not_entitled describes the order id shape"), NotEntitled.Contains(TEXT("16 digits")));

	// Offline and pending never instruct the agent to sign in or verify.
	for (const EEntitlementRefusal Transient : { EEntitlementRefusal::OfflineNoLease, EEntitlementRefusal::OfflineLeaseExpired, EEntitlementRefusal::VerificationPending })
	{
		const FString Text = FEntitlementClient::RefusalText(Transient);
		TestFalse(TEXT("Transient refusal never says Sign in"), Text.Contains(TEXT("Sign in"), ESearchCase::IgnoreCase));
		TestFalse(TEXT("Transient refusal never names verify_order"), Text.Contains(TEXT("verify_order")));
	}
	TestTrue(TEXT("verification_locked tells the agent to stop"),
		FEntitlementClient::RefusalText(EEntitlementRefusal::VerificationLocked).Contains(TEXT("Do not retry")));

	// The legacy adapter maps raw results onto the same coded outputs.
	TestTrue(TEXT("Pending maps to verification_pending"),
		FEntitlementClient::RefusalMessage(EEntitlementResult::NotEntitled, true).StartsWith(TEXT("neostack.entitlement.verification_pending:")));
	TestTrue(TEXT("NetworkError maps to offline_no_lease"),
		FEntitlementClient::RefusalMessage(EEntitlementResult::NetworkError, false).StartsWith(TEXT("neostack.entitlement.offline_no_lease:")));
	TestTrue(TEXT("NotEntitled maps to not_entitled"),
		FEntitlementClient::RefusalMessage(EEntitlementResult::NotEntitled, false).StartsWith(TEXT("neostack.entitlement.not_entitled:")));
	TestTrue(TEXT("Unknown maps to verification_pending"),
		FEntitlementClient::RefusalMessage(EEntitlementResult::Unknown, false).StartsWith(TEXT("neostack.entitlement.verification_pending:")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
