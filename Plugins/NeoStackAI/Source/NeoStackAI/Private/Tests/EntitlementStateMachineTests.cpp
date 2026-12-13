// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Auth/LicenceLease.h"
#include "EntitlementClient.h"
#include "Misc/AutomationTest.h"

/** Entitlement verdict precedence: live verdicts beat leases and grace; leases beat grace; an unreachable gateway with neither yields an offline code. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackEntitlementStateMachineTest,
	"NeoStack.Entitlement.StateMachine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackEntitlementStateMachineTest::RunTest(const FString&)
{
	auto Binary = []
	{
		FEntitlementEvaluateInputs In;
		In.bBinaryBuild = true;
		return In;
	};
	auto Expect = [&](const TCHAR* Row, const FEntitlementEvaluateInputs& In, bool bEntitled, ELicenceSource Source, EEntitlementRefusal Refusal)
	{
		const FEntitlementVerdict V = FEntitlementClient::Evaluate(In);
		TestEqual(FString::Printf(TEXT("%s: entitled"), Row), V.bEntitled, bEntitled);
		TestEqual(FString::Printf(TEXT("%s: source"), Row), int32(V.Source), int32(Source));
		TestEqual(FString::Printf(TEXT("%s: refusal"), Row), int32(V.Refusal), int32(Refusal));
		return V;
	};

	// A source build is entitled on its own.
	{
		FEntitlementEvaluateInputs In;
		In.bBinaryBuild = false;
		Expect(TEXT("row 0 source build"), In, true, ELicenceSource::SourceBuild, EEntitlementRefusal::None);
	}
	// First check still pending: a lease or grace carries it; neither is a pending refusal.
	{
		FEntitlementEvaluateInputs In = Binary();
		In.bPending = true;
		In.bLeasePresent = In.bLeaseValid = true;
		Expect(TEXT("row 1 pending + lease"), In, true, ELicenceSource::Lease, EEntitlementRefusal::None);
		In.bLeasePresent = In.bLeaseValid = false;
		In.bGraceActive = true;
		Expect(TEXT("row 2 pending + grace"), In, true, ELicenceSource::Grace, EEntitlementRefusal::None);
		In.bGraceActive = false;
		const FEntitlementVerdict V = Expect(TEXT("row 3 pending + nothing"), In, false, ELicenceSource::None, EEntitlementRefusal::VerificationPending);
		TestTrue(TEXT("row 3 reports pending"), V.bPending);
	}
	// A live entitled verdict wins over everything.
	{
		FEntitlementEvaluateInputs In = Binary();
		In.bChecked = true;
		In.Result = EEntitlementResult::Lifetime;
		In.bSignedOut = false;
		Expect(TEXT("row 4 live lifetime"), In, true, ELicenceSource::Live, EEntitlementRefusal::None);
		In.Result = EEntitlementResult::ActiveSubscription;
		In.bLeasePresent = In.bLeaseValid = true;
		Expect(TEXT("row 4 live subscription (lease present)"), In, true, ELicenceSource::Live, EEntitlementRefusal::None);
	}
	// Live denied, by reason; a lease does not rescue it.
	{
		FEntitlementEvaluateInputs In = Binary();
		In.bChecked = true;
		In.Result = EEntitlementResult::NotEntitled;
		In.bLeasePresent = In.bLeaseValid = true;
		In.bGraceActive = true;
		In.Reason = TEXT("signed_out");
		Expect(TEXT("row 5 signed out"), In, false, ELicenceSource::None, EEntitlementRefusal::SignInRequired);
		In.bSignedOut = false;
		In.Reason = TEXT("org_required");
		Expect(TEXT("row 6 org required"), In, false, ELicenceSource::None, EEntitlementRefusal::OrgRequired);
		In.Reason = TEXT("no_subscription");
		Expect(TEXT("row 7 no plan"), In, false, ELicenceSource::None, EEntitlementRefusal::NotEntitled);
		In.Reason.Empty();
		Expect(TEXT("row 7 no plan, no reason"), In, false, ELicenceSource::None, EEntitlementRefusal::NotEntitled);
	}
	// Signing in: a stale denial never outranks a lease or grace.
	{
		FEntitlementEvaluateInputs In = Binary();
		In.bSignedOut = false;
		In.bSigningIn = true;
		In.bPending = true;
		In.bChecked = true;
		In.Result = EEntitlementResult::NotEntitled; // stale result from before the browser opened
		In.Reason = TEXT("signed_out");
		In.bLeasePresent = In.bLeaseValid = true;
		Expect(TEXT("row 8 signing in + lease"), In, true, ELicenceSource::Lease, EEntitlementRefusal::None);
		In.bLeasePresent = In.bLeaseValid = false;
		In.bGraceActive = true;
		Expect(TEXT("row 9 signing in + grace"), In, true, ELicenceSource::Grace, EEntitlementRefusal::None);
		In.bGraceActive = false;
		Expect(TEXT("row 10 signing in + nothing"), In, false, ELicenceSource::None, EEntitlementRefusal::VerificationPending);
	}
	// Unreachable gateway, three ways of knowing it.
	{
		for (int32 Way = 0; Way < 3; ++Way)
		{
			FEntitlementEvaluateInputs In = Binary();
			In.bChecked = true;
			if (Way == 0) { In.bUnreachable = true; In.Result = EEntitlementResult::NetworkError; }
			else if (Way == 1) { In.bSignedOut = true; In.bProbeUnreachable = true; In.Result = EEntitlementResult::NotEntitled; In.Reason = TEXT("signed_out"); }
			else { In.Result = EEntitlementResult::NetworkError; In.bSignedOut = false; }
			const FString Tag = FString::Printf(TEXT("unreachable way %d"), Way);
			In.bLeasePresent = In.bLeaseValid = true;
			Expect(*FString::Printf(TEXT("row 11 %s + lease"), *Tag), In, true, ELicenceSource::Lease, EEntitlementRefusal::None);
			In.bLeaseValid = false;
			Expect(*FString::Printf(TEXT("row 12 %s + expired lease"), *Tag), In, false, ELicenceSource::None, EEntitlementRefusal::OfflineLeaseExpired);
			In.bLeasePresent = false;
			In.bGraceActive = true;
			Expect(*FString::Printf(TEXT("row 13 %s + grace"), *Tag), In, true, ELicenceSource::Grace, EEntitlementRefusal::None);
			In.bGraceActive = false;
			const FEntitlementVerdict V = Expect(*FString::Printf(TEXT("row 14 %s + nothing"), *Tag), In, false, ELicenceSource::None, EEntitlementRefusal::OfflineNoLease);
			TestFalse(TEXT("row 14 is not pending"), V.bPending);
		}
	}
	// A refresh in flight never unseats the last live answer.
	{
		FEntitlementEvaluateInputs In = Binary();
		In.bChecked = true;
		In.bSignedOut = false;
		In.bPending = true;
		In.Result = EEntitlementResult::Lifetime;
		Expect(TEXT("refresh in flight keeps live entitled"), In, true, ELicenceSource::Live, EEntitlementRefusal::None);
		In.Result = EEntitlementResult::NotEntitled;
		In.Reason = TEXT("no_subscription");
		Expect(TEXT("refresh in flight keeps live denied"), In, false, ELicenceSource::None, EEntitlementRefusal::NotEntitled);
	}
	// A fresh install with no credential: the synthetic signed-out verdict
	// plus a failed probe is grace; plus a reachable gateway is sign-in.
	{
		FEntitlementEvaluateInputs In = Binary();
		In.bChecked = true;
		In.bSignedOut = true;
		In.Result = EEntitlementResult::NotEntitled;
		In.Reason = TEXT("signed_out");
		In.bGraceActive = true;
		In.bProbeUnreachable = true;
		const FEntitlementVerdict Offline = Expect(TEXT("fresh install offline uses grace"), In, true, ELicenceSource::Grace, EEntitlementRefusal::None);
		TestTrue(TEXT("fresh install offline reports unreachable"), Offline.bUnreachable);
		In.bProbeUnreachable = false;
		const FEntitlementVerdict Online = Expect(TEXT("fresh install online asks for sign-in"), In, false, ELicenceSource::None, EEntitlementRefusal::SignInRequired);
		TestFalse(TEXT("fresh install online is reachable"), Online.bUnreachable);
	}
	// A probe that says "unreachable" does not matter once signed in.
	{
		FEntitlementEvaluateInputs In = Binary();
		In.bChecked = true;
		In.bSignedOut = false;
		In.bProbeUnreachable = true;
		In.Result = EEntitlementResult::ActiveSubscription;
		Expect(TEXT("probe ignored when signed in"), In, true, ELicenceSource::Live, EEntitlementRefusal::None);
	}
	// Grace ceiling: seven days from the start, closed forever by a live verdict.
	{
		NeoStackLicenceLease::FGraceRecord Grace;
		Grace.StartedAt = 1'000'000;
		TestTrue(TEXT("grace day 6"), Grace.IsActive(Grace.StartedAt + 6 * 86400));
		TestFalse(TEXT("grace day 8"), Grace.IsActive(Grace.StartedAt + 8 * 86400));
		TestEqual(TEXT("grace ends on day 7"), Grace.EndsAt(), Grace.StartedAt + 7 * 86400);
		Grace.EndedAt = Grace.StartedAt + 60;
		TestFalse(TEXT("ended grace is never active"), Grace.IsActive(Grace.StartedAt + 120));
		NeoStackLicenceLease::FGraceRecord Missing;
		TestFalse(TEXT("no grace record is not active"), Missing.IsActive(0));
	}
	// Build variant 0 = source build: the live singleton reports ELicenceSource::SourceBuild.
	TestTrue(TEXT("live verdict is entitled"), FEntitlementClient::Get().IsEntitled());
	TestEqual(TEXT("live verdict source"), int32(FEntitlementClient::Get().GetVerdict().Source), int32(ELicenceSource::SourceBuild));
	TestTrue(TEXT("live refusal is empty when entitled"), FEntitlementClient::Get().CurrentRefusal().Code.IsEmpty());
	{
		FEntitlementVerdict Forced;
		Forced.Refusal = EEntitlementRefusal::OrgRequired;
		FEntitlementClient::FScopedOverride Override(Forced);
		TestFalse(TEXT("override denies"), FEntitlementClient::Get().IsEntitled());
		TestEqual(TEXT("override refusal code"), FEntitlementClient::Get().CurrentRefusal().Code, FString(TEXT("org_required")));
	}
	TestTrue(TEXT("override is scoped"), FEntitlementClient::Get().IsEntitled());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
