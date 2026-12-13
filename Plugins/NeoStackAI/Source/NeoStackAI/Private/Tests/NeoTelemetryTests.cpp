// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "NeoTelemetry.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoTelemetryEndpointPolicyTest,
	"NeoStack.Telemetry.EndpointPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoTelemetryEndpointPolicyTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Production HTTPS relay is accepted"),
		FNeoTelemetry::IsSafeEndpointUrl(TEXT("https://gateway.neostack.dev/telemetry/v1/capture")));
	TestTrue(TEXT("Custom HTTPS relay is accepted"),
		FNeoTelemetry::IsSafeEndpointUrl(TEXT("https://telemetry.example.com/capture")));
	TestTrue(TEXT("Localhost HTTP is accepted for development"),
		FNeoTelemetry::IsSafeEndpointUrl(TEXT("http://localhost:8787/telemetry/v1/capture")));
	TestTrue(TEXT("IPv4 loopback HTTP is accepted for development"),
		FNeoTelemetry::IsSafeEndpointUrl(TEXT("http://127.0.0.1:8787/telemetry/v1/capture")));
	TestTrue(TEXT("IPv6 loopback HTTP is accepted for development"),
		FNeoTelemetry::IsSafeEndpointUrl(TEXT("http://[::1]:8787/telemetry/v1/capture")));

	TestFalse(TEXT("External cleartext relay is rejected"),
		FNeoTelemetry::IsSafeEndpointUrl(TEXT("http://telemetry.example.com/capture")));
	TestFalse(TEXT("Lookalike localhost domain is rejected"),
		FNeoTelemetry::IsSafeEndpointUrl(TEXT("http://localhost.example.com/capture")));
	TestFalse(TEXT("Non-HTTP scheme is rejected"),
		FNeoTelemetry::IsSafeEndpointUrl(TEXT("ftp://localhost/capture")));
	TestFalse(TEXT("Empty relay is rejected"), FNeoTelemetry::IsSafeEndpointUrl(FString()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoTelemetryPathScrubbingTest,
	"NeoStack.Telemetry.PathScrubbing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoTelemetryPathScrubbingTest::RunTest(const FString& Parameters)
{
	const FString Input = TEXT("asset /Game/Secret/BP_Player.uasset user /Users/alice/Project/file.cpp linux /home/alice/file.cpp windows C:\\Secret\\file.cpp");
	const FString Scrubbed = FNeoTelemetry::ScrubPaths(Input);
	TestFalse(TEXT("Game asset path is removed"), Scrubbed.Contains(TEXT("/Game/Secret")));
	TestFalse(TEXT("macOS user path is removed"), Scrubbed.Contains(TEXT("/Users/alice")));
	TestFalse(TEXT("Linux user path is removed"), Scrubbed.Contains(TEXT("/home/alice")));
	TestFalse(TEXT("Windows drive path is removed"), Scrubbed.Contains(TEXT("C:\\Secret")));
	TestTrue(TEXT("Removed paths are represented generically"), Scrubbed.Contains(TEXT("<path>")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
