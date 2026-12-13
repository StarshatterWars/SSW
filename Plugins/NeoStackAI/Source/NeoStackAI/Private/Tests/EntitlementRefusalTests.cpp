// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "EntitlementClient.h"
#include "Misc/AutomationTest.h"

/** Only a real NotEntitled verdict may send the user to billing or sign-in; every other state must read as transient. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEntitlementRefusalTest,
	"NeoStack.Entitlement.RefusalMessage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEntitlementRefusalTest::RunTest(const FString& Parameters)
{
	// The states that must never accuse the user of a licensing problem.
	const TArray<TPair<EEntitlementResult, FString>> Transient = {
		{ EEntitlementResult::NetworkError, TEXT("NetworkError") },
		{ EEntitlementResult::Unknown,      TEXT("Unknown") },
	};

	for (const TPair<EEntitlementResult, FString>& Case : Transient)
	{
		const FString Message = FEntitlementClient::RefusalMessage(Case.Key, false);
		TestFalse(*FString::Printf(TEXT("%s never mentions billing"), *Case.Value),
			Message.Contains(TEXT("billing"), ESearchCase::IgnoreCase));
		TestFalse(*FString::Printf(TEXT("%s never tells the user to sign in"), *Case.Value),
			Message.Contains(TEXT("Sign in"), ESearchCase::IgnoreCase));
		TestFalse(*FString::Printf(TEXT("%s is not empty"), *Case.Value), Message.IsEmpty());
	}

	// A request still in flight is transient regardless of the stale result it
	// carries — pending must win over whatever the previous verdict was.
	const FString Pending = FEntitlementClient::RefusalMessage(EEntitlementResult::NotEntitled, true);
	TestFalse(TEXT("A pending check never mentions billing"),
		Pending.Contains(TEXT("billing"), ESearchCase::IgnoreCase));

	// ...and the one state that genuinely needs the user still says so, or the
	// fix above would have quietly hidden real upgrade prompts.
	const FString NotEntitled = FEntitlementClient::RefusalMessage(EEntitlementResult::NotEntitled, false);
	TestTrue(TEXT("NotEntitled still points at billing"),
		NotEntitled.Contains(TEXT("neostack.dev/billing"), ESearchCase::IgnoreCase));
	TestTrue(TEXT("NotEntitled still offers sign-in"),
		NotEntitled.Contains(TEXT("Sign in"), ESearchCase::IgnoreCase));

	// Entitled states never produce a refusal that reads as denial; they are
	// only reachable here if a caller asks out of turn.
	TestFalse(TEXT("Lifetime does not accuse the user"),
		FEntitlementClient::RefusalMessage(EEntitlementResult::Lifetime, false)
			.Contains(TEXT("billing"), ESearchCase::IgnoreCase));
	TestFalse(TEXT("ActiveSubscription does not accuse the user"),
		FEntitlementClient::RefusalMessage(EEntitlementResult::ActiveSubscription, false)
			.Contains(TEXT("billing"), ESearchCase::IgnoreCase));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
