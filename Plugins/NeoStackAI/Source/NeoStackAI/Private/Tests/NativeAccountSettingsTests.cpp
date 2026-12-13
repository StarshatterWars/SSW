// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAccountSettings.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAccountSummaryTest, "NeoStack.NativeChat.Settings.AccountSummary", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAccountSummaryTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const auto Missing = ParseNativeAccountSummary(TEXT("{}"));
	TestEqual(TEXT("Absent usage is not zero"), Missing.Usage.ToString(), FString(TEXT("Usage unavailable")));
	TestEqual(TEXT("Absent plan is not Free"), Missing.Plan.ToString(), FString(TEXT("Unavailable")));
	const auto Current = ParseNativeAccountSummary(TEXT("{\"planName\":\"Fixture\",\"usage\":{\"usedPercent\":0,\"resetsAt\":\"2026-09-14T00:00:00Z\"},\"quota\":{\"period\":{\"percent\":75}}}"));
	TestEqual(TEXT("Explicit zero is valid, current usage supersedes legacy quota"), Current.Usage.ToString(), FString(TEXT("0% used")));
	TestEqual(TEXT("Reset remains server-provided"), Current.Reset, FString(TEXT("2026-09-14T00:00:00Z")));
	TestEqual(TEXT("Plan display name preserved"), Current.Plan.ToString(), FString(TEXT("Fixture")));
	const auto Legacy = ParseNativeAccountSummary(TEXT("{\"quota\":{\"period\":{\"percent\":120},\"burst\":null}}"));
	TestTrue(TEXT("Over-limit values are not silently clamped"), Legacy.Usage.ToString().Contains(TEXT("120% used")));
	TestTrue(TEXT("Unavailable burst is explicit"), Legacy.Usage.ToString().Contains(TEXT("Burst: Unavailable")));
	TestEqual(TEXT("Malformed percentage is unavailable"), ParseNativeAccountSummary(TEXT("{\"usage\":{\"usedPercent\":\"zero\"}}" )).Usage.ToString(), FString(TEXT("Unavailable")));
	TestEqual(TEXT("Negative usage is invalid"), ParseNativeAccountSummary(TEXT("{\"usage\":{\"usedPercent\":-1}}" )).Usage.ToString(), FString(TEXT("Unavailable")));
	TestTrue(TEXT("Accounts without credit payload do not fabricate a balance"), Missing.Credits.IsEmpty());
	const auto Credits = ParseNativeAccountSummary(TEXT("{\"credits\":{\"total\":25.5,\"subscriptionBalanceUsd\":20,\"permanentBalanceUsd\":0}}"));
	TestEqual(TEXT("Reported total is retained rather than recomputed from its parts"), Credits.Credits.ToString(),
		FString(TEXT("Credits: $25.50 USD\nSubscription: $20.00 USD\nPermanent: $0.00 USD")));
	const auto PartialCredits = ParseNativeAccountSummary(TEXT("{\"credits\":{\"subscriptionBalanceUsd\":-1.5,\"permanentBalanceUsd\":\"0\"}}"));
	TestEqual(TEXT("Missing and wrong-typed balances are unavailable; a reported debit remains exact"), PartialCredits.Credits.ToString(),
		FString(TEXT("Credits: Unavailable\nSubscription: $-1.50 USD\nPermanent: Unavailable")));
	TestTrue(TEXT("Null credit payload does not create an empty balance card"), ParseNativeAccountSummary(TEXT("{\"credits\":null}")).Credits.IsEmpty());
	TestFalse(TEXT("Overflowing numeric payload never displays infinity"), ParseNativeAccountSummary(TEXT("{\"credits\":{\"total\":1e999}}")).Credits.ToString().Contains(TEXT("inf")));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAccountOrganizationsTest, "NeoStack.NativeChat.Settings.AccountOrganizations", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAccountOrganizationsTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	TArray<TSharedPtr<FJsonValue>> Values;
	TArray<TSharedPtr<FNativeAccountOrganization>> Rows;
	auto Parse = [&](const FString& Json) { Values.Reset(); return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Values) && ParseNativeAccountOrganizations(Values, Rows); };
	TestTrue(TEXT("No memberships is valid"), Parse(TEXT("[]")));
	TestTrue(TEXT("Membership identity and role parsed"), Parse(TEXT("[{\"id\":\"org_fixture\",\"slug\":\"fixture\",\"role\":\"member\"}]")));
	TestTrue(TEXT("Slug fallback displayed"), Rows.Num() == 1 && Rows[0]->Name == TEXT("fixture") && Rows[0]->Role == TEXT("member"));
	TestFalse(TEXT("Missing identity rejects whole list"), Parse(TEXT("[{\"id\":\"fixture\"},{}]")));
	TestEqual(TEXT("No partial membership list survives"), Rows.Num(), 0);
	TestFalse(TEXT("Duplicate identity rejected"), Parse(TEXT("[{\"id\":\"fixture\"},{\"id\":\"fixture\"}]")));
	TestFalse(TEXT("Non-object membership rejected"), Parse(TEXT("[null]")));
	return true;
}
#endif
