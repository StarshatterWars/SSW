// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AgentUsageMonitor.h"
#include "NativeChat/NativeChatUsagePill.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace NativeClaudeUsageLimitsTestsPrivate
{
TSharedPtr<FJsonObject> ParseJson(const TCHAR* Text)
{
	TSharedPtr<FJsonObject> Object;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object);
	return Object;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClaudeUsageLimitsTest, "NeoStack.NativeChat.Usage.ClaudeScopedLimits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeClaudeUsageLimitsTest::RunTest(const FString&)
{
	using namespace NativeClaudeUsageLimitsTestsPrivate;
	const FAgentUsageMonitor& Monitor = FAgentUsageMonitor::Get();
	FAgentUsageMonitor::FRequestIdentity Identity;
	Identity.AgentName = TEXT("Claude Agent"); Identity.bClaude = true;

	// The shape api/oauth/usage returned on 2026-09-19: the named model fields are
	// null and the model's own weekly limit exists only in `limits`.
	const auto Current = Monitor.ParseClaudeUsageResponse(ParseJson(TEXT(R"({
		"five_hour": {"utilization": 5.0, "resets_at": "2026-09-19T15:50:00.582280+00:00"},
		"seven_day": {"utilization": 55.0, "resets_at": "2026-09-20T00:59:59.582308+00:00"},
		"seven_day_opus": null, "seven_day_sonnet": null,
		"limits": [
			{"kind": "session", "group": "session", "percent": 5, "resets_at": "2026-09-19T15:50:00+00:00", "scope": null},
			{"kind": "weekly_all", "group": "weekly", "percent": 55, "resets_at": "2026-09-20T00:59:59+00:00", "scope": null},
			{"kind": "weekly_scoped", "group": "weekly", "percent": 100, "severity": "critical",
			 "resets_at": "2026-09-20T01:00:00+00:00", "scope": {"model": {"id": null, "display_name": "Fable"}, "surface": null}},
			{"kind": "weekly_scoped", "group": "weekly", "percent": 12, "scope": {"model": null, "surface": {"display_name": "Cowork"}}},
			{"kind": "weekly_scoped", "group": "weekly", "percent": "high", "scope": {"model": {"display_name": "Broken"}}}
		]})")), Identity);
	TestEqual(TEXT("Session from limits"), Current.Primary.UsedPercent, 5.0);
	TestEqual(TEXT("All models from limits"), Current.Secondary.UsedPercent, 55.0);
	if (TestEqual(TEXT("Every valid scoped limit is kept"), Current.Scoped.Num(), 2))
	{
		TestEqual(TEXT("Model label"), Current.Scoped[0].Label, FString(TEXT("Fable")));
		TestEqual(TEXT("Model percent"), Current.Scoped[0].Window.UsedPercent, 100.0);
		TestEqual(TEXT("Weekly window"), Current.Scoped[0].Window.WindowDurationMinutes, 10080);
		TestTrue(TEXT("Reset parsed"), Current.Scoped[0].Window.ResetsAt != FDateTime());
		TestEqual(TEXT("Surface label"), Current.Scoped[1].Label, FString(TEXT("Cowork")));
	}
	TestFalse(TEXT("No duplicate legacy model window"), Current.ModelSpecific.bHasUsedPercent);

	const NeoStackNativeChat::FNativeUsagePillView Pill = NeoStackNativeChat::FormatNativeUsagePill(TEXT("Claude Agent"), Current, FDateTime(2026, 9, 19, 12));
	TestEqual(TEXT("The account-wide weekly limit drives the pill; one exhausted model does not read as 100% all week"), Pill.PeakPercent, 55);
	TestTrue(TEXT("The pill lists the model limit"), Pill.Windows.ContainsByPredicate([](const auto& Window)
		{ return Window.Label.ToString().Contains(TEXT("Fable only")); }));

	// Older responses without `limits` keep the named fields.
	const auto Legacy = Monitor.ParseClaudeUsageResponse(ParseJson(TEXT(R"({
		"five_hour": {"utilization": 10}, "seven_day": {"utilization": 20}, "seven_day_opus": {"utilization": 30}})")), Identity);
	TestTrue(TEXT("Legacy model window"), Legacy.ModelSpecific.bHasUsedPercent && Legacy.ModelSpecificLabel == TEXT("Opus"));
	TestTrue(TEXT("No scoped rows without limits"), Legacy.Scoped.IsEmpty());
	return true;
}
#endif
