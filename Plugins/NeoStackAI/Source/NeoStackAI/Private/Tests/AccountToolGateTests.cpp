// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "EntitlementClient.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tools/AccountTool.h"
#include "Tools/NeoStackToolRegistry.h"

namespace
{
class FGatedFixture final : public FNeoStackToolBase
{
public:
	explicit FGatedFixture(FString InName) : Name(MoveTemp(InName)) {}
	FString GetName() const override { return Name; }
	FString GetDescription() const override { return TEXT("Gate fixture; no editor changes."); }
	TSharedPtr<FJsonObject> GetInputSchema() const override { return MakeShared<FJsonObject>(); }
	bool IsReadOnly() const override { return true; }
	void Execute(const TSharedPtr<FJsonObject>&, const FResultCallback& Callback) override { ++Calls; Callback(FToolResult::Ok(TEXT("ran"))); }
	FString Name;
	int32 Calls = 0;
};
TSharedPtr<FJsonObject> Args(const TCHAR* Action, const TCHAR* Field = nullptr, const TCHAR* Value = nullptr)
{
	const auto Object = MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("action"), Action);
	if (Field) Object->SetStringField(Field, Value);
	return Object;
}
}

/**
 * The registry refuses every tool but neostack_account while the editor is
 * not entitled, and the refusal carries the code the agent acts on. The
 * account tool itself answers (with the same code in its snapshot) so the
 * repair loop has something to call.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackAccountToolGateTest, "NeoStack.Tools.Registry.AccountBypassesGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackAccountToolGateTest::RunTest(const FString&)
{
	auto& Registry = FNeoStackToolRegistry::Get();
	if (!TestNotNull(TEXT("The account tool is registered"), Registry.GetTool(UE::NeoStack::AccountToolName))) return false;
	TestTrue(TEXT("The registered account tool is the owned instance"), UE::NeoStack::IsOwnedAccountTool(Registry.GetTool(UE::NeoStack::AccountToolName)));
	TestFalse(TEXT("The account tool opts out of the gate"), Registry.GetTool(UE::NeoStack::AccountToolName)->RequiresEntitlement());
	TestTrue(TEXT("Other tools require entitlement"), Registry.GetTool(TEXT("execute_script")) == nullptr || Registry.GetTool(TEXT("execute_script"))->RequiresEntitlement());

	const FString Owner = TEXT("account-gate-fixture-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const auto Fixture = MakeShared<FGatedFixture>(Owner + TEXT("-tool"));
	Registry.RegisterOwned(Owner, Fixture);
	ON_SCOPE_EXIT { Registry.UnregisterAllForOwner(Owner); };

	FEntitlementVerdict Denied;
	Denied.Result = EEntitlementResult::NotEntitled;
	Denied.Reason = TEXT("signed_out");
	Denied.Refusal = EEntitlementRefusal::SignInRequired;
	FEntitlementClient::FScopedOverride Override(Denied);

	// A plain tool is refused with the code and never runs.
	{
		TOptional<FToolResult> Result;
		Registry.Execute(Fixture->Name, MakeShared<FJsonObject>(), [&](const FToolResult& R) { Result = R; });
		if (!TestTrue(TEXT("Refusal is delivered inline on the game thread"), Result.IsSet())) return false;
		TestFalse(TEXT("Refused result is a failure"), Result->bSuccess);
		TestEqual(TEXT("Refused result carries the code"), Result->Code, FString(TEXT("sign_in_required")));
		TestTrue(TEXT("Refused output is prefixed for the agent"), Result->Output.StartsWith(TEXT("neostack.entitlement.sign_in_required: ")));
		TestEqual(TEXT("The gated tool never ran"), Fixture->Calls, 0);
	}
	// The account tool answers through the gate.
	{
		TOptional<FToolResult> Result;
		Registry.Execute(UE::NeoStack::AccountToolName, Args(TEXT("status")), [&](const FToolResult& R) { Result = R; });
		if (!TestTrue(TEXT("status answers inline"), Result.IsSet())) return false;
		TestTrue(TEXT("status reports the snapshot JSON"), Result->Output.Contains(TEXT("\"state\":")) && Result->Output.Contains(TEXT("\"entitled\":false")));
		TestEqual(TEXT("status carries the refusal code"), Result->Code, FString(TEXT("sign_in_required")));
		TestTrue(TEXT("status names the source"), Result->Output.Contains(TEXT("\"source\":\"none\"")));
	}
	{
		TOptional<FToolResult> Result;
		Registry.Execute(UE::NeoStack::AccountToolName, Args(TEXT("verify_order"), TEXT("order_id"), TEXT("B123")), [&](const FToolResult& R) { Result = R; });
		if (!TestTrue(TEXT("verify_order answers inline for a bad id"), Result.IsSet())) return false;
		TestEqual(TEXT("A malformed order id is rejected locally"), Result->Code, FString(TEXT("invalid_order_id")));
		TestTrue(TEXT("The rejection tells the agent not to guess"), Result->Output.Contains(TEXT("do not guess")));
	}
	{
		TOptional<FToolResult> Result;
		Registry.Execute(UE::NeoStack::AccountToolName, Args(TEXT("select_org")), [&](const FToolResult& R) { Result = R; });
		if (!TestTrue(TEXT("select_org answers inline without an id"), Result.IsSet())) return false;
		TestTrue(TEXT("select_org needs org_id"), !Result->bSuccess && Result->Output.Contains(TEXT("org_id is required")));
	}
	{
		TOptional<FToolResult> Result;
		Registry.Execute(UE::NeoStack::AccountToolName, Args(TEXT("dance")), [&](const FToolResult& R) { Result = R; });
		if (!TestTrue(TEXT("unknown action answers inline"), Result.IsSet())) return false;
		TestTrue(TEXT("unknown action lists the valid ones"), !Result->bSuccess && Result->Output.Contains(TEXT("list_projects")));
	}
	{
		const auto WaitArgs = Args(TEXT("status"));
		WaitArgs->SetNumberField(TEXT("wait_seconds"), 2);
		TOptional<FToolResult> Result;
		Registry.Execute(UE::NeoStack::AccountToolName, WaitArgs, [&](const FToolResult& R) { Result = R; });
		if (!TestTrue(TEXT("wait_seconds below the minimum is rejected inline"), Result.IsSet())) return false;
		TestTrue(TEXT("wait bounds are named"), Result->Output.Contains(TEXT("wait_seconds must be between")));
	}
	// The schema advertises every action and the order id shape.
	{
		const TSharedPtr<FJsonObject> Schema = Registry.GetTool(UE::NeoStack::AccountToolName)->GetInputSchema();
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		const TSharedPtr<FJsonObject>* OrderId = nullptr;
		if (TestTrue(TEXT("schema has properties"), Schema.IsValid() && Schema->TryGetObjectField(TEXT("properties"), Properties))
			&& TestTrue(TEXT("schema has order_id"), (*Properties)->TryGetObjectField(TEXT("order_id"), OrderId)))
		{
			FString Pattern;
			(*OrderId)->TryGetStringField(TEXT("pattern"), Pattern);
			TestEqual(TEXT("order id pattern"), Pattern, FString(TEXT("^A[0-9]{16}$")));
		}
		const FString Description = Registry.GetTool(UE::NeoStack::AccountToolName)->GetDescription();
		for (const TCHAR* Action : { TEXT("sign_in"), TEXT("verify_order"), TEXT("list_orgs"), TEXT("select_org"), TEXT("list_projects"), TEXT("link_project") })
			TestTrue(FString::Printf(TEXT("description names %s"), Action), Description.Contains(Action));
		TestTrue(TEXT("description forbids guessing order ids"), Description.Contains(TEXT("never guess")));
	}
	return true;
}
#endif
