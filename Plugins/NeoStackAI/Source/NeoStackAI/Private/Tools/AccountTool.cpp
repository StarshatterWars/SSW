// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Tools/AccountTool.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EntitlementClient.h"
#include "NativeChat/NativeChatAccountProjects.h"
#include "NeoGatewayClient.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tools/NeoStackToolRegistry.h"

namespace UE::NeoStack
{
namespace
{
	// MCP callers time tools out at 60 s by default (MCPServer.cpp); the
	// browser sign-in easily takes longer. So one call waits at most this
	// long and hands back `sign_in_pending`, and the agent follows up with
	// bounded `status` waits instead of one open-ended call.
	constexpr int32 DefaultWaitSeconds = 50;
	constexpr int32 MinWaitSeconds = 5;
	constexpr int32 MaxWaitSeconds = 170;
	constexpr int32 VerdictWaitSeconds = 30;

	TWeakPtr<FNeoStackToolBase>& OwnedAccountTool() { static TWeakPtr<FNeoStackToolBase> Tool; return Tool; }

	const TCHAR* SourceName(ELicenceSource Source)
	{
		switch (Source)
		{
		case ELicenceSource::Live: return TEXT("live");
		case ELicenceSource::Lease: return TEXT("lease");
		case ELicenceSource::Grace: return TEXT("grace");
		case ELicenceSource::SourceBuild: return TEXT("source_build");
		case ELicenceSource::None:
		default: return TEXT("none");
		}
	}

	FString Condensed(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	TSharedRef<FJsonObject> StringProperty(const TCHAR* Description, int32 MaxLength, const TCHAR* Pattern = nullptr)
	{
		const auto P = MakeShared<FJsonObject>();
		P->SetStringField(TEXT("type"), TEXT("string"));
		P->SetStringField(TEXT("description"), Description);
		P->SetNumberField(TEXT("maxLength"), MaxLength);
		if (Pattern) P->SetStringField(TEXT("pattern"), Pattern);
		return P;
	}

	struct FSnapshot
	{
		FString State;      // signed_in | signed_out | signing_in | offline
		bool bEntitled = false;
		FString Source;
		FString Code;
		FString User;
		FString OrgId;
		FString Reason;
	};

	FSnapshot ReadSnapshot()
	{
		const FNeoStackAuthManager& Auth = FNeoStackAIModule::GetAuthManager();
		const FNeoStackAuthState& State = Auth.GetState();
		const FEntitlementVerdict Verdict = FEntitlementClient::Get().GetVerdict();
		FSnapshot Snapshot;
		Snapshot.State = State.bUnreachable ? TEXT("offline")
			: State.Status == ENeoStackAuthStatus::SigningIn ? TEXT("signing_in")
			: State.Status == ENeoStackAuthStatus::SignedIn ? TEXT("signed_in") : TEXT("signed_out");
		Snapshot.bEntitled = Verdict.bEntitled;
		Snapshot.Source = SourceName(Verdict.Source);
		Snapshot.Code = FEntitlementClient::RefusalCodeToken(Verdict.Refusal);
		Snapshot.User = State.User.Email;
		Snapshot.OrgId = Auth.GetActiveOrgId();
		Snapshot.Reason = Verdict.Reason;
		return Snapshot;
	}

	FString Describe(const FSnapshot& S, const FString& Lead, const TArray<TSharedPtr<FJsonValue>>* Orgs = nullptr,
		const TArray<TSharedPtr<FJsonValue>>* Projects = nullptr, const FString& ProjectId = FString())
	{
		const auto Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("state"), S.State);
		Json->SetBoolField(TEXT("entitled"), S.bEntitled);
		Json->SetStringField(TEXT("source"), S.Source);
		Json->SetStringField(TEXT("code"), S.Code);
		Json->SetStringField(TEXT("user"), S.User);
		Json->SetStringField(TEXT("orgId"), S.OrgId);
		if (!S.Reason.IsEmpty()) Json->SetStringField(TEXT("reason"), S.Reason);
		if (Orgs) Json->SetArrayField(TEXT("orgs"), *Orgs);
		if (Projects) Json->SetArrayField(TEXT("projects"), *Projects);
		if (!ProjectId.IsEmpty()) Json->SetStringField(TEXT("projectId"), ProjectId);
		return Lead + TEXT("\n") + Condensed(Json);
	}

	FString Sentence(const FSnapshot& S)
	{
		if (S.bEntitled)
		{
			return S.Source == TEXT("live") || S.Source == TEXT("source_build")
				? TEXT("NeoStack access is verified. Tools are available; retry the original call now.")
				: FString::Printf(TEXT("NeoStack tools are available on the saved %s while the gateway is unreachable."), *S.Source);
		}
		if (S.Code == TEXT("sign_in_required")) return TEXT("No NeoStack account is signed in on this editor.");
		if (S.Code == TEXT("org_required")) return TEXT("The account is signed in but has no active organization for this editor.");
		if (S.Code == TEXT("not_entitled")) return TEXT("The account is signed in but holds no NeoStack plan or Fab licence.");
		if (S.Code == TEXT("verification_pending")) return TEXT("NeoStack is still verifying access.");
		if (S.Code.StartsWith(TEXT("offline"))) return TEXT("NeoStack cannot be reached and no offline licence is available.");
		return TEXT("NeoStack access is not available.");
	}

	bool ReadWaitSeconds(const TSharedPtr<FJsonObject>& Args, int32 Default, int32& Out)
	{
		Out = Default;
		double Value = 0;
		if (!Args->TryGetNumberField(TEXT("wait_seconds"), Value)) return true;
		if (Value < MinWaitSeconds || Value > MaxWaitSeconds) return false;
		Out = int32(Value);
		return true;
	}

	FString NormalizeOrderId(const FString& Raw)
	{
		FString Out = Raw.TrimStartAndEnd().ToUpper();
		Out.ReplaceInline(TEXT(" "), TEXT(""));
		return Out;
	}

	bool IsOrderId(const FString& Value)
	{
		if (Value.Len() != 17 || Value[0] != TEXT('A')) return false;
		for (int32 Index = 1; Index < Value.Len(); ++Index) if (!FChar::IsDigit(Value[Index])) return false;
		return true;
	}

	class FAccountTool final : public FNeoStackToolBase
	{
	public:
		FString GetName() const override { return AccountToolName; }
		FString GetDescription() const override
		{
			return TEXT("Manage the NeoStack sign-in and licence for this editor. Use it when a NeoStack tool result "
				"starts with `neostack.entitlement.`, or when the user asks about their account. Actions: "
				"`status` (read the current state; with wait_seconds it waits while a sign-in or check is still "
				"settling), `sign_in` (opens the user's browser and waits up to wait_seconds for completion, then "
				"reports the entitlement outcome; call `status` with wait_seconds up to three more times if it "
				"returns sign_in_pending), `verify_order` (verifies one Fab purchase; requires order_id exactly as "
				"printed on the Epic Games receipt email, the letter A followed by 16 digits; ask the user for it and "
				"never guess, invent, or reuse a different one; one order per call), `list_orgs`, `select_org` "
				"(requires org_id from list_orgs; ask the user which one when there is more than one), "
				"`list_projects` (the linkable NeoStack projects for the open Unreal project), and `link_project` "
				"(requires project_id from list_projects; an unlinked project never blocks tools, it only affects "
				"where cloud sessions and captures are filed). Call each action at most once per problem, then "
				"retry the original tool once. Other tools queue while sign_in is waiting.");
		}
		bool IsReadOnly() const override { return false; }
		bool IsSynchronous() const override { return false; }
		bool RequiresEntitlement() const override { return false; }

		TSharedPtr<FJsonObject> GetInputSchema() const override
		{
			const auto S = MakeShared<FJsonObject>(), P = MakeShared<FJsonObject>(), Action = MakeShared<FJsonObject>(), Wait = MakeShared<FJsonObject>();
			S->SetStringField(TEXT("type"), TEXT("object"));
			S->SetBoolField(TEXT("additionalProperties"), false);
			Action->SetStringField(TEXT("type"), TEXT("string"));
			Action->SetArrayField(TEXT("enum"), {
				MakeShared<FJsonValueString>(TEXT("status")), MakeShared<FJsonValueString>(TEXT("sign_in")),
				MakeShared<FJsonValueString>(TEXT("verify_order")), MakeShared<FJsonValueString>(TEXT("list_orgs")),
				MakeShared<FJsonValueString>(TEXT("select_org")), MakeShared<FJsonValueString>(TEXT("list_projects")),
				MakeShared<FJsonValueString>(TEXT("link_project")) });
			Wait->SetStringField(TEXT("type"), TEXT("integer"));
			Wait->SetNumberField(TEXT("minimum"), MinWaitSeconds);
			Wait->SetNumberField(TEXT("maximum"), MaxWaitSeconds);
			Wait->SetNumberField(TEXT("default"), DefaultWaitSeconds);
			Wait->SetStringField(TEXT("description"), TEXT("How long sign_in or status may wait for the browser and the access check to settle."));
			P->SetObjectField(TEXT("action"), Action);
			P->SetObjectField(TEXT("order_id"), StringProperty(TEXT("Fab order id from the Epic Games receipt: the letter A followed by 16 digits."), 17, TEXT("^A[0-9]{16}$")));
			P->SetObjectField(TEXT("org_id"), StringProperty(TEXT("Organization id from list_orgs."), 128));
			P->SetObjectField(TEXT("project_id"), StringProperty(TEXT("Project id from list_projects."), 256));
			P->SetObjectField(TEXT("wait_seconds"), Wait);
			S->SetObjectField(TEXT("properties"), P);
			S->SetArrayField(TEXT("required"), { MakeShared<FJsonValueString>(TEXT("action")) });
			return S;
		}

		void Execute(const TSharedPtr<FJsonObject>& Args, const FResultCallback& Callback) override
		{
			ExecuteWithHandle(FGuid::NewGuid(), Args, Callback);
		}

		void ExecuteWithHandle(const FGuid& Id, const TSharedPtr<FJsonObject>& Args, const FResultCallback& Callback) override
		{
			check(IsInGameThread());
			FString Action;
			Args->TryGetStringField(TEXT("action"), Action);
			int32 WaitSeconds = DefaultWaitSeconds;
			if (!ReadWaitSeconds(Args, DefaultWaitSeconds, WaitSeconds))
			{
				Callback(FToolResult::Fail(FString::Printf(TEXT("wait_seconds must be between %d and %d."), MinWaitSeconds, MaxWaitSeconds)));
				return;
			}
			if (Action == TEXT("status")) Status(Id, Args, WaitSeconds, Callback);
			else if (Action == TEXT("sign_in")) SignIn(Id, WaitSeconds, Callback);
			else if (Action == TEXT("verify_order")) VerifyOrder(Id, Args, Callback);
			else if (Action == TEXT("list_orgs")) ListOrgs(Callback);
			else if (Action == TEXT("select_org")) SelectOrg(Id, Args, Callback);
			else if (Action == TEXT("list_projects")) ListProjects(Callback);
			else if (Action == TEXT("link_project")) LinkProject(Args, Callback);
			else Callback(FToolResult::Fail(TEXT("action must be one of status, sign_in, verify_order, list_orgs, select_org, list_projects, link_project.")));
		}

		void CancelHandle(const FGuid& Id) override
		{
			if (const TSharedPtr<FWait>* Found = Waits.Find(Id))
			{
				const TSharedPtr<FWait> Wait = *Found;
				Finish(Id, FToolResult::Cancelled());
				(void)Wait;
			}
		}

		void Cancel() override
		{
			TArray<FGuid> Ids;
			Waits.GenerateKeyArray(Ids);
			for (const FGuid& Id : Ids) Finish(Id, FToolResult::Cancelled());
		}

	private:
		struct FWait
		{
			FResultCallback Callback;
			TFunction<bool(FToolResult&)> TryResolve;
			TFunction<FToolResult()> OnDeadline;
			FDelegateHandle AuthHandle, AccountHandle;
			FTSTicker::FDelegateHandle Ticker;
		};

		// Resolve now if possible, else watch auth + entitlement changes until
		// the deadline. The callback fires exactly once on the game thread.
		void BeginWait(const FGuid& Id, const FResultCallback& Callback, int32 Seconds,
			TFunction<bool(FToolResult&)> TryResolve, TFunction<FToolResult()> OnDeadline)
		{
			FToolResult Immediate;
			if (TryResolve(Immediate)) { Callback(Immediate); return; }
			if (!Id.IsValid() || Waits.Contains(Id)) { Callback(FToolResult::Fail(TEXT("That request is already waiting."))); return; }
			const auto Wait = MakeShared<FWait>();
			Wait->Callback = Callback;
			Wait->TryResolve = MoveTemp(TryResolve);
			Wait->OnDeadline = MoveTemp(OnDeadline);
			Waits.Add(Id, Wait);
			const TWeakPtr<FNeoStackToolBase> Weak = AsWeak();
			auto Poll = [Weak, Id]()
			{
				const auto Owner = Weak.Pin();
				if (!Owner) return;
				auto* Self = static_cast<FAccountTool*>(Owner.Get());
				const TSharedPtr<FWait>* Found = Self->Waits.Find(Id);
				if (!Found) return;
				FToolResult Result;
				if ((*Found)->TryResolve(Result)) Self->Finish(Id, Result);
			};
			Wait->AuthHandle = FNeoStackAIModule::GetAuthManager().OnStateChanged.AddLambda(Poll);
			Wait->AccountHandle = FEntitlementClient::Get().OnAccountChanged().AddLambda(Poll);
			Wait->Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Id](float) -> bool
			{
				const auto Owner = Weak.Pin();
				if (!Owner) return false;
				auto* Self = static_cast<FAccountTool*>(Owner.Get());
				const TSharedPtr<FWait>* Found = Self->Waits.Find(Id);
				if (!Found) return false;
				FToolResult Result;
				if ((*Found)->TryResolve(Result)) Self->Finish(Id, Result);
				else Self->Finish(Id, (*Found)->OnDeadline());
				return false;
			}), float(Seconds));
		}

		void Finish(const FGuid& Id, const FToolResult& Result)
		{
			TSharedPtr<FWait> Wait;
			if (!Waits.RemoveAndCopyValue(Id, Wait) || !Wait) return;
			if (Wait->AuthHandle.IsValid()) FNeoStackAIModule::GetAuthManager().OnStateChanged.Remove(Wait->AuthHandle);
			if (Wait->AccountHandle.IsValid()) FEntitlementClient::Get().OnAccountChanged().Remove(Wait->AccountHandle);
			if (Wait->Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Wait->Ticker);
			const FResultCallback Callback = MoveTemp(Wait->Callback);
			if (Callback) Callback(Result);
		}

		static bool Settled()
		{
			const FNeoStackAuthManager& Auth = FNeoStackAIModule::GetAuthManager();
			const FNeoStackAuthState& State = Auth.GetState();
			if (State.Status == ENeoStackAuthStatus::SigningIn) return false;
			if (State.Status == ENeoStackAuthStatus::SignedIn && (State.EntitlementJson.IsEmpty() || Auth.IsEntitlementPending())) return false;
			return !FEntitlementClient::Get().GetVerdict().bPending;
		}

		static FToolResult VerdictResult(const FString& Lead)
		{
			const FSnapshot S = ReadSnapshot();
			const FString Text = Describe(S, Lead.IsEmpty() ? Sentence(S) : Lead + TEXT(" ") + Sentence(S));
			return S.bEntitled ? FToolResult::Ok(Text) : FToolResult::Refused(S.Code, Text);
		}

		void Status(const FGuid& Id, const TSharedPtr<FJsonObject>& Args, int32 WaitSeconds, const FResultCallback& Callback)
		{
			const bool bWait = Args->HasField(TEXT("wait_seconds"));
			if (!bWait) { Callback(VerdictResult(FString())); return; }
			BeginWait(Id, Callback, WaitSeconds,
				[](FToolResult& Out) { if (!Settled()) return false; Out = VerdictResult(FString()); return true; },
				[] { return FToolResult::Refused(TEXT("sign_in_pending"), Describe(ReadSnapshot(),
					TEXT("neostack.entitlement.sign_in_pending: NeoStack is still waiting for the browser or the access check. Call neostack_account status with wait_seconds 50 again, up to three times in total."))); });
		}

		void SignIn(const FGuid& Id, int32 WaitSeconds, const FResultCallback& Callback)
		{
			const FSnapshot Before = ReadSnapshot();
			if (Before.State == TEXT("signed_in") && Before.bEntitled && Settled())
			{
				Callback(VerdictResult(TEXT("Already signed in.")));
				return;
			}
			FNeoStackAIModule::GetAuthManager().SignIn();
			BeginWait(Id, Callback, WaitSeconds,
				[](FToolResult& Out)
				{
					const FNeoStackAuthState& State = FNeoStackAIModule::GetAuthManager().GetState();
					if (State.Status == ENeoStackAuthStatus::SignedOut && !State.LastError.IsEmpty())
					{
						Out = FToolResult::Refused(TEXT("sign_in_failed"), Describe(ReadSnapshot(),
							FString::Printf(TEXT("neostack.entitlement.sign_in_failed: The browser sign-in did not complete: %s Ask the user to try again from Settings > Account & usage."), *State.LastError.Left(300))));
						return true;
					}
					if (!Settled()) return false;
					Out = VerdictResult(TEXT("Sign-in finished."));
					return true;
				},
				[] { return FToolResult::Refused(TEXT("sign_in_pending"), Describe(ReadSnapshot(),
					TEXT("neostack.entitlement.sign_in_pending: The browser sign-in is still waiting for the user. Call neostack_account status with wait_seconds 50 again, up to three times in total; the user must finish signing in in their browser."))); });
		}

		void VerifyOrder(const FGuid& Id, const TSharedPtr<FJsonObject>& Args, const FResultCallback& Callback)
		{
			FString Raw;
			Args->TryGetStringField(TEXT("order_id"), Raw);
			const FString OrderId = NormalizeOrderId(Raw);
			if (!IsOrderId(OrderId))
			{
				Callback(FToolResult::Refused(TEXT("invalid_order_id"),
					TEXT("neostack.entitlement.invalid_order_id: order_id must be the letter A followed by 16 digits, exactly as printed on the Epic Games receipt. Ask the user to copy it; do not guess.")));
				return;
			}
			if (FNeoStackAIModule::GetAuthManager().GetState().Status != ENeoStackAuthStatus::SignedIn)
			{
				Callback(FToolResult::Refused(TEXT("sign_in_required"), Describe(ReadSnapshot(),
					TEXT("neostack.entitlement.sign_in_required: Sign in first (neostack_account sign_in), then verify the order."))));
				return;
			}
			const TWeakPtr<FNeoStackToolBase> Weak = AsWeak();
			FNeoGatewayClient::Get().VerifyFabOrder(OrderId,
				[Weak, Id, Callback, OrderId](bool bOk, TSharedPtr<FJsonObject> Body, const FString& Error, const FString& Code)
				{
					const auto Owner = Weak.Pin();
					if (!Owner) return;
					auto* Self = static_cast<FAccountTool*>(Owner.Get());
					if (!bOk)
					{
						const FString ToolCode = Code == TEXT("VERIFICATION_LOCKED") ? TEXT("verification_locked")
							: Code == TEXT("ORDER_ALREADY_CLAIMED") ? TEXT("order_already_claimed")
							: Code == TEXT("ORDER_NOT_FOUND") ? TEXT("order_not_found")
							: Code == TEXT("ORDER_NOT_NEOSTACK") ? TEXT("order_not_neostack")
							: Code == TEXT("INVALID_ORDER_ID") ? TEXT("invalid_order_id")
							: Code == TEXT("VERIFIER_UNAVAILABLE") ? TEXT("verifier_unavailable") : TEXT("verify_failed");
						const FString Advice = ToolCode == TEXT("verification_locked") ? TEXT(" Do not retry; tell the user to try later or upload the invoice on neostack.dev.")
							: ToolCode == TEXT("verifier_unavailable") ? TEXT(" Do not retry now; tell the user to try again in a few minutes.")
							: ToolCode == TEXT("order_not_found") || ToolCode == TEXT("order_not_neostack") ? TEXT(" Ask the user to check the receipt; do not try other ids.")
							: FString();
						Callback(FToolResult::Refused(ToolCode, FString::Printf(TEXT("neostack.entitlement.%s: %s%s"), *ToolCode, *Error, *Advice)));
						return;
					}
					FString Status, Product;
					if (Body.IsValid()) { Body->TryGetStringField(TEXT("status"), Status); Body->TryGetStringField(TEXT("product"), Product); }
					FNeoStackAIModule::GetAuthManager().RefreshEntitlement();
					Self->BeginWait(Id, Callback, VerdictWaitSeconds,
						[Status, Product](FToolResult& Out)
						{
							if (!Settled()) return false;
							Out = VerdictResult(FString::Printf(TEXT("Fab order %s (%s)."),
								Status == TEXT("already_verified") ? TEXT("was already registered to this account") : TEXT("verified"), *Product));
							return true;
						},
						[] { return FToolResult::Ok(Describe(ReadSnapshot(), TEXT("The Fab order was verified. NeoStack is still refreshing access; retry the original call in a few seconds."))); });
				});
		}

		void ListOrgs(const FResultCallback& Callback)
		{
			if (FNeoStackAIModule::GetAuthManager().GetState().Status != ENeoStackAuthStatus::SignedIn)
			{
				Callback(FToolResult::Refused(TEXT("sign_in_required"), Describe(ReadSnapshot(),
					TEXT("neostack.entitlement.sign_in_required: Sign in first (neostack_account sign_in), then list organizations."))));
				return;
			}
			FNeoGatewayClient::Get().FetchOrganizations([Callback](bool bOk, const TArray<TSharedPtr<FJsonValue>>& Orgs, const FString& Error, const FString&)
			{
				if (!bOk) { Callback(FToolResult::Fail(TEXT("Organizations could not be listed: ") + Error)); return; }
				TArray<TSharedPtr<FJsonValue>> Rows;
				for (const auto& Value : Orgs)
				{
					const TSharedPtr<FJsonObject>* Org = nullptr;
					if (!Value.IsValid() || !Value->TryGetObject(Org) || !Org || !Org->IsValid()) continue;
					const auto Row = MakeShared<FJsonObject>();
					FString Field;
					if ((*Org)->TryGetStringField(TEXT("id"), Field)) Row->SetStringField(TEXT("id"), Field);
					if ((*Org)->TryGetStringField(TEXT("name"), Field)) Row->SetStringField(TEXT("name"), Field);
					if ((*Org)->TryGetStringField(TEXT("slug"), Field)) Row->SetStringField(TEXT("slug"), Field);
					if ((*Org)->TryGetStringField(TEXT("role"), Field)) Row->SetStringField(TEXT("role"), Field);
					Rows.Add(MakeShared<FJsonValueObject>(Row));
				}
				const FSnapshot S = ReadSnapshot();
				const FString Lead = Rows.Num() == 0 ? TEXT("This account belongs to no organization yet. Ask the user to create or join one at neostack.dev.")
					: Rows.Num() == 1 ? TEXT("One organization is available; call select_org with its id.")
					: TEXT("Several organizations are available; ask the user which one to use, then call select_org with its id.");
				Callback(FToolResult::Ok(Describe(S, Lead, &Rows)));
			});
		}

		void SelectOrg(const FGuid& Id, const TSharedPtr<FJsonObject>& Args, const FResultCallback& Callback)
		{
			FString OrgId;
			Args->TryGetStringField(TEXT("org_id"), OrgId);
			OrgId.TrimStartAndEndInline();
			if (OrgId.IsEmpty() || OrgId.Len() > 128) { Callback(FToolResult::Fail(TEXT("org_id is required; take it from list_orgs."))); return; }
			FNeoStackAuthManager& Auth = FNeoStackAIModule::GetAuthManager();
			if (Auth.GetState().Status != ENeoStackAuthStatus::SignedIn)
			{
				Callback(FToolResult::Refused(TEXT("sign_in_required"), Describe(ReadSnapshot(),
					TEXT("neostack.entitlement.sign_in_required: Sign in first (neostack_account sign_in), then select an organization."))));
				return;
			}
			// Selecting the org that is already active still re-asks the
			// gateway: the last answer may be a stale denial for it.
			if (Auth.GetActiveOrgOverride() == OrgId || (Auth.GetActiveOrgOverride().IsEmpty() && Auth.GetActiveOrgId() == OrgId))
			{
				Auth.RefreshEntitlement();
			}
			else
			{
				Auth.SetActiveOrgOverride(OrgId);
			}
			BeginWait(Id, Callback, VerdictWaitSeconds,
				[OrgId](FToolResult& Out)
				{
					if (!Settled()) return false;
					const FSnapshot S = ReadSnapshot();
					if (S.Reason == TEXT("org_required") || S.OrgId != OrgId)
					{
						Out = FToolResult::Refused(TEXT("org_required"), Describe(S,
							TEXT("neostack.entitlement.org_required: That organization could not be activated. Call list_orgs and pick an id from that list.")));
						return true;
					}
					Out = VerdictResult(TEXT("Organization selected."));
					return true;
				},
				[] { return FToolResult::Ok(Describe(ReadSnapshot(), TEXT("The organization was selected. NeoStack is still refreshing access; retry the original call in a few seconds."))); });
		}

		void ListProjects(const FResultCallback& Callback)
		{
			const NeoStackNativeChat::FNativeProjectLinkContext Context = NeoStackNativeChat::ReadNativeProjectLinkContext();
			if (!Context.bSignedIn)
			{
				Callback(FToolResult::Refused(TEXT("sign_in_required"), Describe(ReadSnapshot(),
					TEXT("neostack.entitlement.sign_in_required: Sign in first (neostack_account sign_in), then list projects."))));
				return;
			}
			if (Context.OrganizationId.IsEmpty())
			{
				Callback(FToolResult::Refused(TEXT("org_required"), Describe(ReadSnapshot(),
					TEXT("neostack.entitlement.org_required: Select an organization first (list_orgs, select_org), then list projects."))));
				return;
			}
			FNeoGatewayClient::Get().FetchWorkspaceCatalog([Callback, Context](bool bOk, TSharedPtr<FJsonObject> Body, const FString& Error, const FString&)
			{
				if (!bOk) { Callback(FToolResult::Fail(TEXT("Projects could not be listed: ") + Error)); return; }
				NeoStackNativeChat::FNativeProjectCatalog Catalog;
				FString ParseError;
				if (!NeoStackNativeChat::ParseNativeProjectCatalog(Body, Context, Catalog, ParseError))
				{
					Callback(FToolResult::Fail(TEXT("Projects could not be read: ") + ParseError));
					return;
				}
				TArray<TSharedPtr<FJsonValue>> Rows;
				for (const auto& Project : Catalog.Projects)
				{
					if (!Project.IsValid()) continue;
					const auto Row = MakeShared<FJsonObject>();
					Row->SetStringField(TEXT("id"), Project->Id);
					Row->SetStringField(TEXT("name"), Project->Name);
					Row->SetBoolField(TEXT("linked"), Project->Id.Equals(Catalog.CurrentProjectId, ESearchCase::CaseSensitive));
					Rows.Add(MakeShared<FJsonValueObject>(Row));
				}
				const FString Lead = !Catalog.bWorkspaceRegistered
					? TEXT("This Unreal project is not registered as a workspace yet; link_project registers it first.")
					: !Catalog.CurrentProjectId.IsEmpty() ? TEXT("This Unreal project is already linked; call link_project only to change the link.")
					: Rows.Num() == 0 ? TEXT("No projects exist in this organization yet. Ask the user to create one at neostack.dev.")
					: Rows.Num() == 1 ? TEXT("One project is available; call link_project with its id if the user wants sessions filed there.")
					: TEXT("Several projects are available; ask the user which one this Unreal project belongs to, then call link_project.");
				Callback(FToolResult::Ok(Describe(ReadSnapshot(), Lead, nullptr, &Rows, Catalog.CurrentProjectId)));
			});
		}

		void LinkProject(const TSharedPtr<FJsonObject>& Args, const FResultCallback& Callback)
		{
			FString ProjectId;
			Args->TryGetStringField(TEXT("project_id"), ProjectId);
			ProjectId.TrimStartAndEndInline();
			if (ProjectId.IsEmpty() || ProjectId.Len() > 256) { Callback(FToolResult::Fail(TEXT("project_id is required; take it from list_projects."))); return; }
			const NeoStackNativeChat::FNativeProjectLinkContext Context = NeoStackNativeChat::ReadNativeProjectLinkContext();
			if (!Context.bSignedIn || Context.OrganizationId.IsEmpty())
			{
				Callback(FToolResult::Refused(Context.bSignedIn ? TEXT("org_required") : TEXT("sign_in_required"), Describe(ReadSnapshot(),
					Context.bSignedIn ? TEXT("neostack.entitlement.org_required: Select an organization first, then link the project.")
						: TEXT("neostack.entitlement.sign_in_required: Sign in first, then link the project."))));
				return;
			}
			// The workspace row must exist before it can be linked. Read the
			// catalog first: an already registered workspace links at once; an
			// unregistered one is registered (an idempotent upsert with no
			// completion callback) and linked a few seconds later, so the link
			// cannot overtake the registration and 404.
			const TWeakPtr<FNeoStackToolBase> Weak = AsWeak();
			auto Link = [Weak, Callback, ProjectId, Context]()
			{
				if (!Weak.IsValid()) { Callback(FToolResult::Cancelled()); return; }
				FNeoGatewayClient::Get().LinkWorkspace(ProjectId, [Callback, ProjectId](bool bOk, const FString& Error)
				{
					if (!bOk) { Callback(FToolResult::Fail(TEXT("The project could not be linked: ") + Error)); return; }
					Callback(FToolResult::Ok(Describe(ReadSnapshot(),
						TEXT("This Unreal project is now linked; cloud sessions and captures file under it from here on."), nullptr, nullptr, ProjectId)));
				}, [Context] { return NeoStackNativeChat::ReadNativeProjectLinkContext().Matches(Context); });
			};
			FNeoGatewayClient::Get().FetchWorkspaceCatalog([Link, Callback, Context, ProjectId](bool bOk, TSharedPtr<FJsonObject> Body, const FString& Error, const FString&)
			{
				// A catalog that cannot be read is reported as such, never
				// treated as "not registered yet".
				if (!bOk) { Callback(FToolResult::Fail(TEXT("Projects could not be read before linking: ") + Error)); return; }
				NeoStackNativeChat::FNativeProjectCatalog Catalog;
				FString ParseError;
				if (!NeoStackNativeChat::ParseNativeProjectCatalog(Body, Context, Catalog, ParseError))
				{ Callback(FToolResult::Fail(TEXT("Projects could not be read before linking: ") + ParseError)); return; }
				bool bKnownProject = false;
				for (const auto& Project : Catalog.Projects) if (Project.IsValid() && Project->Id.Equals(ProjectId, ESearchCase::CaseSensitive)) bKnownProject = true;
				if (!bKnownProject) { Callback(FToolResult::Fail(TEXT("That project id is not in this organization. Call list_projects and pick an id from that list."))); return; }
				if (Catalog.bWorkspaceRegistered) { Link(); return; }
				FNeoGatewayClient::Get().RegisterWorkspace();
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Link](float) -> bool { Link(); return false; }), 3.0f);
			});
		}

		TMap<FGuid, TSharedPtr<FWait>> Waits;
	};
}

void RegisterAccountTool(FNeoStackToolRegistry& Registry)
{
	const auto Tool = MakeShared<FAccountTool>();
	OwnedAccountTool() = Tool;
	Registry.Register(Tool);
}

bool IsOwnedAccountTool(const FNeoStackToolBase* Tool)
{
	const auto Owned = OwnedAccountTool().Pin();
	return Owned && Owned.Get() == Tool;
}
}
