// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Tests/LuaPropertyTableTestObject.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Lua/LuaPropertyTable.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTransaction.h"
#include "Editor.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoLuaPropertyAtomicityTest,
	"NeoStack.Lua.PropertyTable.AtomicNestedValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoLuaPropertyAtomicityTest::RunTest(const FString&)
{
	if (!GEditor || !GEditor->Trans) { AddError(TEXT("Requires editor Undo buffer")); return false; }
	UPackage* Package=CreatePackage(*FString::Printf(TEXT("/Temp/NeoStackPropertyAtomic_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	TStrongObjectPtr<UNeoStackLuaPropertyTableTestObject> Object(NewObject<UNeoStackLuaPropertyTableTestObject>(Package,NAME_None,RF_Transactional));
	Object->Rows.AddDefaulted(); Object->ByName.Add(TEXT("original"),FNeoStackPropertyTestRow());
	Object->Nested.Rows.AddDefaulted(); Object->Nested.ByName.Add(TEXT("original"),FNeoStackPropertyTestRow());
	Object->Names.Add(TEXT("original")); Package->SetDirtyFlag(false);
	ON_SCOPE_EXIT { Package->SetDirtyFlag(false); };
	sol::state Lua;
	auto Row=[&](int32 Count) { sol::table R=Lua.create_table(); R["Count"]=Count; R["Label"]="changed"; return R; };
	auto CheckReject=[&](const TCHAR* Name,const sol::table& Value)
	{
		FProperty* Property=FindFProperty<FProperty>(Object->GetClass(),Name);
		if (!Property) { AddError(TEXT("Missing fixture field")); return; }
		void* Dest=Property->ContainerPtrToValuePtr<void>(Object.Get());
		NeoLuaProperty::FStagedPropertyValue Before(Property,Dest);
		FString Error;
		TestFalse(FString(Name)+TEXT(" rejects invalid nested input"),NeoLuaProperty::ApplySolValueToProperty(Property,Dest,Object.Get(),sol::make_object(Lua,Value),Error));
		TestTrue(FString(Name)+TEXT(" retains complete original value"),Before.IsIdentical(Dest));
		TestFalse(FString(Name)+TEXT(" leaves package clean"),Package->IsDirty());
		TestFalse(FString(Name)+TEXT(" explains rejection"),Error.IsEmpty());
	};
	sol::table InvalidRow=Row(99); InvalidRow["UnknownNestedField"]=true;
	sol::table Rows=Lua.create_table(); Rows[1]=Row(11); Rows[2]=InvalidRow;
	CheckReject(TEXT("Rows"),Rows);
	sol::table Map=Lua.create_table(); Map["first"]=Row(11); Map["second"]=InvalidRow;
	CheckReject(TEXT("ByName"),Map);
	sol::table Nested=Lua.create_table(); Nested["Row"]=Row(42); Nested["Rows"]=Rows;
	CheckReject(TEXT("Nested"),Nested);
	Nested=Lua.create_table(); Nested["Row"]=Row(42); Nested["ByName"]=Map;
	CheckReject(TEXT("Nested"),Nested);
	sol::table Hole=Lua.create_table(); Hole[1]=Row(11); Hole[3]=Row(33);
	CheckReject(TEXT("Rows"),Hole);
	sol::table Named=Lua.create_table(); Named[1]=Row(11); Named["ignored_before"]="bad";
	CheckReject(TEXT("Rows"),Named);
	sol::table InvalidSet=Lua.create_table(); InvalidSet[1]="new"; InvalidSet[2]=Row(7);
	CheckReject(TEXT("Names"),InvalidSet);

	FProperty* Property=FindFProperty<FProperty>(Object->GetClass(),TEXT("Rows"));
	void* Dest=Property->ContainerPtrToValuePtr<void>(Object.Get());
	FString Error;
	sol::table Valid=Lua.create_table(); Valid[1]=Row(21); Valid[2]=Row(22);
	{
		FScopedTransaction Transaction(FText::FromString(TEXT("Atomic property test")));
		TestTrue(TEXT("valid array applies"),NeoLuaProperty::ApplySolValueToProperty(Property,Dest,Object.Get(),sol::make_object(Lua,Valid),Error));
	}
	TestEqual(TEXT("valid replacement count"),Object->Rows.Num(),2);
	TestTrue(TEXT("Undo succeeds"),GEditor->UndoTransaction());
	TestEqual(TEXT("Undo restores original array count"),Object->Rows.Num(),1);
	if (Object->Rows.Num()==1) TestEqual(TEXT("Undo restores original row"),Object->Rows[0].Count,7);
	TestTrue(TEXT("Redo succeeds"),GEditor->RedoTransaction());
	TestEqual(TEXT("Redo restores complete replacement"),Object->Rows.Num(),2);
	Package->SetDirtyFlag(false);
	TestTrue(TEXT("no-op applies successfully"),NeoLuaProperty::ApplySolValueToProperty(Property,Dest,Object.Get(),sol::make_object(Lua,Valid),Error));
	TestFalse(TEXT("no-op leaves package clean"),Package->IsDirty());

	// A failed import can consume/write a valid prefix before it sees bad input.
	NeoLuaProperty::FStagedPropertyValue Before(Property,Dest);
	NeoLuaProperty::FStagedPropertyValue TextStage(Property,Dest);
	// UE's numeric text parser accepts/coerces some nonnumeric tokens; do not
	// redefine its grammar. An unterminated second struct is a real parser error
	// after the first row and the second Count have already been materialized.
	TestFalse(TEXT("invalid T3D rejected before commit"),TextStage.ImportText(TEXT("((Count=42),(Count=43"),Object.Get(),Error));
	TestTrue(TEXT("engine parse diagnostic retained"),Error.Contains(TEXT("Missing closing parenthesis")));
	TestTrue(TEXT("failed T3D retains live array"),Before.IsIdentical(Dest));
	TestFalse(TEXT("failed T3D leaves package clean"),Package->IsDirty());
	NeoLuaProperty::FStagedPropertyValue TrailingStage(Property,Dest);
	TestFalse(TEXT("trailing garbage rejected"),TrailingStage.ImportText(TEXT("((Count=42)) trailing"),Object.Get(),Error));
	TestTrue(TEXT("trailing garbage leaves live array unchanged"),Before.IsIdentical(Dest));
	NeoLuaProperty::FStagedPropertyValue WhitespaceStage(Property,Dest);
	TestTrue(TEXT("trailing whitespace accepted"),WhitespaceStage.ImportText(TEXT("((Count=42))  \t"),Object.Get(),Error));

	FProperty* ReadOnly=FindFProperty<FProperty>(Object->GetClass(),TEXT("ReadOnly"));
	TestFalse(TEXT("direct string write rejects readonly before Modify"),NeoLuaProperty::ApplySolValueToProperty(ReadOnly,
		ReadOnly->ContainerPtrToValuePtr<void>(Object.Get()),Object.Get(),sol::make_object(Lua,std::string("99")),Error));
	TestEqual(TEXT("readonly value unchanged"),Object->ReadOnly,13);
	TestFalse(TEXT("readonly rejection leaves package clean"),Package->IsDirty());

	// Only this dedicated test class's CDO is touched, then restored through the
	// same propagation path before returning; overridden instances must stay put.
	UNeoStackLuaPropertyTableTestObject* Defaults=GetMutableDefault<UNeoStackLuaPropertyTableTestObject>();
	FProperty* Scalar=FindFProperty<FProperty>(Object->GetClass(),TEXT("Scalar"));
	const int32 OriginalDefault=Defaults->Scalar;
	const bool bDefaultPackageDirty=Defaults->GetOutermost()->IsDirty();
	TStrongObjectPtr<UNeoStackLuaPropertyTableTestObject> Inherited(NewObject<UNeoStackLuaPropertyTableTestObject>(Package));
	TStrongObjectPtr<UNeoStackLuaPropertyTableTestObject> Overridden(NewObject<UNeoStackLuaPropertyTableTestObject>(Package));
	Overridden->Scalar=99;
	{
		ON_SCOPE_EXIT
		{
			FString RestoreError;
			NeoLuaProperty::ApplySolValueToProperty(Scalar,Scalar->ContainerPtrToValuePtr<void>(Defaults),Defaults,
				sol::make_object(Lua,std::to_string(OriginalDefault)),RestoreError);
			Defaults->GetOutermost()->SetDirtyFlag(bDefaultPackageDirty);
		};
		TestTrue(TEXT("direct string uses archetype access path"),NeoLuaProperty::ApplySolValueToProperty(Scalar,
			Scalar->ContainerPtrToValuePtr<void>(Defaults),Defaults,sol::make_object(Lua,std::string("12")),Error));
		TestEqual(TEXT("inheriting instance updated"),Inherited->Scalar,12);
		TestEqual(TEXT("overridden instance preserved"),Overridden->Scalar,99);
	}
	return true;
}
#endif
