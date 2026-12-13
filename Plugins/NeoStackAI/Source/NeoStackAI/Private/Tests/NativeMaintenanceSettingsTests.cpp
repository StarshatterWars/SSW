// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatMaintenanceSettings.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMaintenanceCrashParseTest, "NeoStack.NativeChat.Settings.MaintenanceCrashParse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMaintenanceCrashParseTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	TArray<FMaintenanceCrash> Rows;
	TestTrue(TEXT("Empty history supported"), ParseMaintenanceCrashes(TEXT("[]"), Rows));
	TestTrue(TEXT("Synthetic record decoded"), ParseMaintenanceCrashes(TEXT("[{\"crashId\":\"fixture\",\"timestamp\":\"2026-09-07\",\"crashType\":\"Assert\",\"errorMessage\":\"fixture error\",\"callstackSummary\":\"fixture frame\",\"fullLogSent\":true}]"), Rows));
	TestTrue(TEXT("Report bookkeeping is preserved without submitting"), Rows.Num() == 1 && Rows[0].bFullLogSent && Rows[0].Detail.Contains(TEXT("fixture frame")));
	TestTrue(TEXT("Compact summary excludes file paths and stack lines"), ParseMaintenanceCrashes(TEXT("[{\"crashId\":\"summary\",\"timestamp\":\"2026-01-01T12:00:00.428Z\",\"crashType\":\"Assert\",\"errorMessage\":\"Assertion failed: Fixture [File:C:/private/source.cpp] [Line:42]\\nsecond line\",\"callstackSummary\":\"frame 1\\nframe 2\"}]"), Rows));
	if (Rows.Num() == 1)
	{
		TestEqual(TEXT("Useful first error line stays concise"), Rows[0].Summary.ToString(), FString(TEXT("Assertion failed: Fixture")));
		TestTrue(TEXT("Localized timestamp retains explicit timezone and omits subsecond precision"), Rows[0].Label.ToString().StartsWith(TEXT("Assert  |  ")) && Rows[0].Label.ToString().EndsWith(TEXT(" UTC")) && !Rows[0].Label.ToString().Contains(TEXT("00.428")));
		TestEqual(TEXT("Complete saved diagnostics remain exact"), Rows[0].Detail, FString(TEXT("Assertion failed: Fixture [File:C:/private/source.cpp] [Line:42]\nsecond line\nframe 1\nframe 2")));
	}
	TestTrue(TEXT("Minimal legacy records retain a useful fallback"), ParseMaintenanceCrashes(TEXT("[{\"crashId\":\"legacy\"}]"), Rows));
	TestTrue(TEXT("Missing type/error do not create an empty row"), Rows.Num() == 1 && Rows[0].Label.ToString() == TEXT("Crash") && Rows[0].Summary.ToString() == TEXT("No error message recorded."));
	TestFalse(TEXT("Invalid JSON rejected"), ParseMaintenanceCrashes(TEXT("not-json"), Rows));
	TestEqual(TEXT("Failure cannot leave old results visible"), Rows.Num(), 0);
	TestFalse(TEXT("Partial malformed history is rejected atomically"), ParseMaintenanceCrashes(TEXT("[{\"crashId\":\"fixture\"},{}]"), Rows));
	TestEqual(TEXT("No partially decoded records"), Rows.Num(), 0);
	return true;
}
#endif
