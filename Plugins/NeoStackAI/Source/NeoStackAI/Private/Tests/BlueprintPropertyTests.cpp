// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#include "Blueprint/BlueprintUtils.h"
#include "Misc/AutomationTest.h"
#include "Tests/BlueprintPropertyTestObject.h"
#include "Tools/NeoStackToolUtils.h"

UNeoStackBlueprintPropertyTestObject::UNeoStackBlueprintPropertyTestObject()
{
	StaticNumbers[0] = 11;
	StaticNumbers[1] = 22;
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackBlueprintNumericAccessorTest,
	"NeoStackAI.Blueprint.NumericPropertyAccessorReadback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackBlueprintNumericAccessorTest::RunTest(const FString& Parameters)
{
	UNeoStackBlueprintPropertyTestObject* Fixture =
		NewObject<UNeoStackBlueprintPropertyTestObject>();
	TestNotNull(TEXT("fixture"), Fixture);
	if (!Fixture)
	{
		return false;
	}
	TestEqual(
		TEXT("fixture starts with deliberately divergent raw backing"),
		Fixture->GetBackingClampedValue(), -1.0f);
	TestEqual(
		TEXT("fixture getter exposes the effective initial value"),
		Fixture->GetClampedValue(), 0.25f);

	FString Error;
	TestFalse(
		TEXT("clamped accessor write reports mismatch"),
		NeoBlueprint::SetObjectProperty(
			Fixture, TEXT("ClampedValue"), TEXT("2.0"), Error));
	TestTrue(
		TEXT("mismatch error is explicit"),
		Error.Contains(TEXT("write/readback mismatch")));
	TestEqual(
		TEXT("rollback restores effective accessor value"),
		Fixture->GetClampedValue(), 0.25f);
	TestEqual(
		TEXT("rollback setter replaces divergent raw backing with getter value"),
		Fixture->GetBackingClampedValue(), 0.25f);
	TestEqual(
		TEXT("rollback invokes the native setter"),
		Fixture->GetSetterCallCount(), 2);

	Error.Reset();
	TestTrue(
		TEXT("in-range accessor write succeeds"),
		NeoBlueprint::SetObjectProperty(
			Fixture, TEXT("ClampedValue"), TEXT("0.75"), Error));
	TestEqual(
		TEXT("successful write reads through native getter"),
		Fixture->GetClampedValue(), 0.75f);
	TestEqual(
		TEXT("successful in-range backing agrees with getter"),
		Fixture->GetBackingClampedValue(), 0.75f);
	TestEqual(
		TEXT("successful write invokes native setter once"),
		Fixture->GetSetterCallCount(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackBlueprintStaticNumericArrayTest,
	"NeoStackAI.Blueprint.StaticNumericArraySafety",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackBlueprintStaticNumericArrayTest::RunTest(const FString& Parameters)
{
	UNeoStackBlueprintPropertyTestObject* Fixture =
		NewObject<UNeoStackBlueprintPropertyTestObject>();
	TestNotNull(TEXT("fixture"), Fixture);
	if (!Fixture)
	{
		return false;
	}

	FString Error;
	TestTrue(
		TEXT("static arrays retain generic first-element text-import semantics"),
		NeoBlueprint::SetObjectProperty(
			Fixture, TEXT("StaticNumbers"), TEXT("99"), Error));
	TestEqual(
		TEXT("generic import updates only static array element 0"),
		Fixture->GetStaticNumber(0), 99);
	TestEqual(
		TEXT("scalar fast path cannot over-copy into static array element 1"),
		Fixture->GetStaticNumber(1), 22);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackPropertyNumericTextTest,
	"NeoStackAI.Blueprint.NumericPropertyText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackPropertyNumericTextTest::RunTest(const FString& Parameters)
{
	UNeoStackBlueprintPropertyTestObject* Fixture =
		NewObject<UNeoStackBlueprintPropertyTestObject>();
	TestNotNull(TEXT("fixture"), Fixture);
	if (!Fixture)
	{
		return false;
	}

	FString Error;
	TestTrue(
		TEXT("fixture element can be set to numeric zero"),
		NeoBlueprint::SetObjectProperty(
			Fixture, TEXT("StaticNumbers"), TEXT("0"), Error));
	FProperty* StaticNumbers = Fixture->GetClass()->FindPropertyByName(
		TEXT("StaticNumbers"));
	TestNotNull(TEXT("static numeric property"), StaticNumbers);
	if (StaticNumbers)
	{
		TestEqual(
			TEXT("numeric zero serializes explicitly"),
			NeoStackToolUtils::GetPropertyValueAsString(
				Fixture, StaticNumbers, Fixture),
			FString(TEXT("0")));
	}

	FProperty* ClampedValue = Fixture->GetClass()->FindPropertyByName(
		TEXT("ClampedValue"));
	TestNotNull(TEXT("accessor-backed numeric property"), ClampedValue);
	if (ClampedValue)
	{
		TestEqual(
			TEXT("numeric text preserves prior raw backing semantics"),
			NeoStackToolUtils::GetPropertyValueAsString(
				Fixture, ClampedValue, Fixture),
			FString(TEXT("-1.000000")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
