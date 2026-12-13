// Copyright 2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "NeoStackPaths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackUserDataPathsTest,
	"NeoStack.Paths.UserDataRoot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackUserDataPathsTest::RunTest(const FString& Parameters)
{
	const FString Root = FNeoStackPaths::GetUserDataRoot();
	TestFalse(TEXT("User data root is never empty"), Root.IsEmpty());

	const FString NodePath = FNeoStackPaths::GetUserDataPath(TEXT("node"));
	TestEqual(TEXT("Child categories remain directly beneath the user data root"),
		NodePath, FPaths::Combine(Root, TEXT("node")));

#if PLATFORM_WINDOWS
	const FString HomeDir = FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE"));
#else
	const FString HomeDir = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
#endif
	if (!HomeDir.IsEmpty())
	{
		TestEqual(TEXT("Available home directories use the hidden NeoStack root"),
			Root, FPaths::Combine(HomeDir, TEXT(".neostack")));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
