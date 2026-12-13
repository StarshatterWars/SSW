// Copyright 2026 Betide Studio. All Rights Reserved.

#include "MCPLaunchConfig.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMCPLaunchPortResolutionTest,
	"NeoStackAI.MCP.LaunchPortResolution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMCPLaunchPortResolutionTest::RunTest(const FString& Parameters)
{
	using UE::NeoStack::MCP::FLaunchPortResolution;
	using UE::NeoStack::MCP::ResolveLaunchPort;

	const FLaunchPortResolution Configured =
		ResolveLaunchPort(TEXT("-unattended -nullrhi"), 9444);
	TestEqual(TEXT("Configured port is used without an override"), Configured.Port, 9444);
	TestFalse(TEXT("No override is reported"), Configured.bOverridePresent);
	TestFalse(TEXT("No override is not marked valid"), Configured.bOverrideValid);

	const FLaunchPortResolution Override =
		ResolveLaunchPort(
			TEXT("-unattended -ModelContextProtocolPort=9324 -NoSplash"),
			9315);
	TestEqual(TEXT("Valid override wins"), Override.Port, 9324);
	TestTrue(TEXT("Valid override is present"), Override.bOverridePresent);
	TestTrue(TEXT("Valid override is accepted"), Override.bOverrideValid);

	const FLaunchPortResolution Minimum =
		ResolveLaunchPort(TEXT("-ModelContextProtocolPort=1"), 9315);
	const FLaunchPortResolution Maximum =
		ResolveLaunchPort(TEXT("-ModelContextProtocolPort=65535"), 9315);
	TestEqual(TEXT("Minimum TCP port is accepted"), Minimum.Port, 1);
	TestEqual(TEXT("Maximum TCP port is accepted"), Maximum.Port, 65535);

	for (const TCHAR* InvalidCommandLine : {
			TEXT("-ModelContextProtocolPort=0"),
			TEXT("-ModelContextProtocolPort=65536"),
			TEXT("-ModelContextProtocolPort=not-a-port")})
	{
		const FLaunchPortResolution Invalid =
			ResolveLaunchPort(InvalidCommandLine, 9315);
		TestTrue(TEXT("Invalid override is still detected"), Invalid.bOverridePresent);
		TestFalse(TEXT("Invalid override is rejected"), Invalid.bOverrideValid);
		TestEqual(TEXT("Invalid override falls back to configured port"), Invalid.Port, 9315);
		TestFalse(TEXT("Invalid override has an actionable diagnostic"), Invalid.Diagnostic.IsEmpty());
	}

	const FLaunchPortResolution ClampedConfig =
		ResolveLaunchPort(TEXT(""), 99999);
	TestEqual(TEXT("Configured fallback remains bounded"), ClampedConfig.Port, 65535);

	return true;
}

#endif
