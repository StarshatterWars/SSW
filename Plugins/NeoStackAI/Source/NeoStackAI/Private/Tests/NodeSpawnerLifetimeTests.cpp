// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BlueprintFunctionNodeSpawner.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Lua/LuaBindingRegistry.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLuaSessionSpawnerLifetimeTest,
	"NeoStackAI.Blueprint.SessionSpawnerLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLuaSessionSpawnerLifetimeTest::RunTest(const FString& Parameters)
{
	UFunction* PrintStringFunction = UKismetSystemLibrary::StaticClass()->FindFunctionByName(
		GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, PrintString));
	TestNotNull(TEXT("Print String UFunction exists"), PrintStringFunction);
	if (!PrintStringFunction)
	{
		return false;
	}

	UBlueprintFunctionNodeSpawner* Spawner =
		UBlueprintFunctionNodeSpawner::Create(PrintStringFunction);
	TestNotNull(TEXT("Transient function spawner can be created"), Spawner);
	if (!Spawner)
	{
		return false;
	}

	TWeakObjectPtr<UBlueprintFunctionNodeSpawner> WeakSpawner = Spawner;
	FString SpawnerId;
	{
		FLuaSessionData Session;
		SpawnerId = Session.CacheSpawner(Spawner);
		Spawner = nullptr;

		CollectGarbage(RF_NoFlags);
		TestNotNull(
			TEXT("Per-script cache owns a discovered spawner through UObject GC"),
			Session.FindCachedSpawner(SpawnerId));
	}

	CollectGarbage(RF_NoFlags);
	TestFalse(
		TEXT("Destroying the Lua session releases its spawner ownership"),
		WeakSpawner.IsValid());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
