// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAccountProjects.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeAccountProjects"

namespace NeoStackNativeChat
{
bool FNativeProjectLinkContext::IsAvailable() const
{
	return bSignedIn && !bOffline && !UserId.IsEmpty() && !OrganizationId.IsEmpty() && !DeviceId.IsEmpty() && !WorkspaceId.IsEmpty();
}
bool FNativeProjectLinkContext::Matches(const FNativeProjectLinkContext& Other) const
{
	return bSignedIn == Other.bSignedIn && bOffline == Other.bOffline
		&& UserId.Equals(Other.UserId, ESearchCase::CaseSensitive) && OrganizationId.Equals(Other.OrganizationId, ESearchCase::CaseSensitive)
		&& DeviceId.Equals(Other.DeviceId, ESearchCase::CaseSensitive) && WorkspaceId.Equals(Other.WorkspaceId, ESearchCase::CaseSensitive);
}
namespace
{
bool ReadString(const FJsonObject& Object, const TCHAR* Key, FString& Out, int32 Limit, bool bRequired)
{
	const auto Value = Object.TryGetField(Key);
	if (!Value || Value->Type == EJson::Null) return !bRequired;
	if (Value->Type != EJson::String || !Value->TryGetString(Out) || Out.Len() > Limit || (bRequired && Out.IsEmpty())) return false;
	for (TCHAR Character : Out) if (Character < TEXT(' ') || Character == TCHAR(127)) return false;
	return true;
}
bool HasProject(const FNativeProjectCatalog& Catalog, const FString& Id)
{
	return Id.IsEmpty() || Catalog.Projects.ContainsByPredicate([&](const auto& Row) { return Row->Id.Equals(Id, ESearchCase::CaseSensitive); });
}
}
bool ParseNativeProjectCatalog(const TSharedPtr<FJsonObject>& Body, const FNativeProjectLinkContext& Context,
	FNativeProjectCatalog& Out, FString& Error)
{
	Out = {}; Error = LOCTEXT("TheProjectListCouldNotBeReadReloadProjectsToRetry142250", "The project list could not be read. Reload projects to retry.").ToString();
	const TArray<TSharedPtr<FJsonValue>> *Projects = nullptr, *Workspaces = nullptr;
	if (!Body || !Body->TryGetArrayField(TEXT("projects"), Projects) || !Body->TryGetArrayField(TEXT("workspaces"), Workspaces)
		|| !Projects || !Workspaces || Projects->Num() > 512 || Workspaces->Num() > 4096) return false;
	FNativeProjectCatalog Parsed;
	TSet<FString> Ids;
	for (const auto& Value : *Projects)
	{
		if (!Value || Value->Type != EJson::Object) return false;
		const auto Object = Value->AsObject(); auto Project = MakeShared<FNativeAccountProject>();
		if (!Object) return false;
		FString Slug;
		if (!ReadString(*Object, TEXT("id"), Project->Id, 256, true) || Ids.Contains(Project->Id)
			|| !ReadString(*Object, TEXT("name"), Project->Name, 512, false) || !ReadString(*Object, TEXT("slug"), Slug, 512, false)) return false;
		Ids.Add(Project->Id);
		if (Project->Name.IsEmpty()) Project->Name = Slug.IsEmpty() ? Project->Id : Slug;
		Parsed.Projects.Add(MoveTemp(Project));
	}
	for (const auto& Value : *Workspaces)
	{
		if (!Value || Value->Type != EJson::Object) return false;
		const auto Object = Value->AsObject(); FString Device, Workspace;
		if (!Object) return false;
		if (!ReadString(*Object, TEXT("deviceId"), Device, 256, true) || !ReadString(*Object, TEXT("localWorkspaceId"), Workspace, 256, true)) return false;
		if (!Device.Equals(Context.DeviceId, ESearchCase::CaseSensitive) || !Workspace.Equals(Context.WorkspaceId, ESearchCase::CaseSensitive)) continue;
		if (Parsed.bWorkspaceRegistered || !Object->HasField(TEXT("projectId"))
			|| !ReadString(*Object, TEXT("projectId"), Parsed.CurrentProjectId, 256, false)) return false;
		Parsed.bWorkspaceRegistered = true;
	}
	Out = MoveTemp(Parsed); Error.Reset(); return true;
}

FNativeAccountProjects::FNativeAccountProjects(FNativeProjectLinkTransport InTransport) : Transport(MoveTemp(InTransport))
{ State.Status = LOCTEXT("SignInToLinkThisWorkspaceToAProject75a557", "Sign in to link this workspace to a project."); }
bool FNativeAccountProjects::ObserveContext()
{
	const auto KeepAlive = AsShared();
	if (bClosed) return false;
	const auto Next = Transport.ReadContext();
	if (Context.Matches(Next)) return false;
	++Generation; Context = Next; State = {}; RequestedProjectId.Reset();
	State.Status = !Context.bSignedIn ? LOCTEXT("SignInToLinkThisWorkspaceToAProject75a557", "Sign in to link this workspace to a project.")
		: Context.bOffline ? LOCTEXT("ProjectLinkingIsUnavailableWhileOfflineReconnectThb29278", "Project linking is unavailable while offline. Reconnect, then reload projects.")
		: Context.OrganizationId.IsEmpty() ? LOCTEXT("ChooseAnOrganizationBeforeLoadingProjectsf7ffec", "Choose an organization before loading projects.")
		: !Context.IsAvailable() ? LOCTEXT("ThisEditorSWorkspaceIdentityIsUnavailableReopenSetd0995b", "This editor's workspace identity is unavailable. Reopen Settings after connecting.")
		: LOCTEXT("LoadProjectsToSeeThisWorkspaceSCurrentLink226465", "Load projects to see this workspace's current link.");
	OnChanged.Broadcast(); return true;
}
bool FNativeAccountProjects::IsAvailable() const { return !bClosed && Context.IsAvailable() && Context.Matches(Transport.ReadContext()); }
bool FNativeAccountProjects::IsCurrent(uint64 Ticket) const { return !bClosed && Generation == Ticket && State.IsPending() && IsAvailable(); }
bool FNativeAccountProjects::Reload()
{
	const auto KeepAlive = AsShared();
	if (bClosed) return false;
	ObserveContext();
	if (State.IsPending() || !IsAvailable()) return false;
	Fetch(ENativeProjectLinkStage::Loading); return true;
}
bool FNativeAccountProjects::Select(const FString& Id)
{
	const auto KeepAlive = AsShared();
	if (!IsAvailable() || State.IsPending() || !State.bCurrentSnapshot || !HasProject(State.Catalog, Id)) return false;
	State.Selection = Id; OnChanged.Broadcast(); return true;
}
bool FNativeAccountProjects::CanApply() const
{
	return IsAvailable() && !State.IsPending() && State.bCurrentSnapshot && State.Catalog.bWorkspaceRegistered
		&& HasProject(State.Catalog, State.Selection) && !State.Selection.Equals(State.Catalog.CurrentProjectId, ESearchCase::CaseSensitive);
}
bool FNativeAccountProjects::ApplySelection()
{
	const auto KeepAlive = AsShared();
	if (!CanApply()) return false;
	RequestedProjectId = State.Selection;
	Fetch(ENativeProjectLinkStage::Checking); return true;
}
void FNativeAccountProjects::Fetch(ENativeProjectLinkStage Stage)
{
	const auto KeepAlive = AsShared(); const uint64 Ticket = ++Generation;
	State.Stage = Stage; State.bCurrentSnapshot = false;
	State.Status = Stage == ENativeProjectLinkStage::Checking ? LOCTEXT("CheckingProjectAccessAndTheCurrentWorkspaceLinka32c2e", "Checking project access and the current workspace link…")
		: Stage == ENativeProjectLinkStage::Verifying ? LOCTEXT("VerifyingTheSavedWorkspaceLinke818c0", "Verifying the saved workspace link…") : LOCTEXT("LoadingProjects5a04ad", "Loading projects…");
	OnChanged.Broadcast();
	if (!IsCurrent(Ticket)) return;
	const TWeakPtr<FNativeAccountProjects> Weak = AsShared();
	Transport.Fetch([Weak, Ticket](bool bOk, TSharedPtr<FJsonObject> Body, const FString& Error)
	{ if (auto Self = Weak.Pin()) Self->OnCatalog(Ticket, bOk, MoveTemp(Body), Error); });
}
void FNativeAccountProjects::OnCatalog(uint64 Ticket, bool bOk, TSharedPtr<FJsonObject> Body, const FString&)
{
	if (!IsCurrent(Ticket)) { ObserveContext(); return; }
	const auto Stage = State.Stage;
	FNativeProjectCatalog Parsed; FString ParseError;
	if (!bOk || !ParseNativeProjectCatalog(Body, Context, Parsed, ParseError))
	{
		Fail(Stage == ENativeProjectLinkStage::Verifying ? LOCTEXT("TheLinkCouldNotBeConfirmedReloadProjectsBeforeRetre8fe74", "The link could not be confirmed. Reload projects before retrying.")
			: !bOk ? LOCTEXT("ProjectsCouldNotBeLoadedCheckYourConnectionAndAcce743599", "Projects could not be loaded. Check your connection and access, then reload projects.") : FText::FromString(ParseError),
			Stage == ENativeProjectLinkStage::Verifying || State.bUnconfirmed); return;
	}
	State.Catalog = MoveTemp(Parsed); State.bHasSnapshot = true;
	if (Stage == ENativeProjectLinkStage::Checking)
	{
		if (!State.Catalog.bWorkspaceRegistered) { Fail(LOCTEXT("ThisWorkspaceIsNotRegisteredYetReconnectRemoteContbcc838", "This workspace is not registered yet. Reconnect remote control, then reload projects."), false); return; }
		if (!HasProject(State.Catalog, RequestedProjectId)) { Fail(LOCTEXT("TheSelectedProjectIsNoLongerAvailableInThisOrganiz9c272f", "The selected project is no longer available in this organization. Reload projects and choose another."), false); return; }
		if (!State.Catalog.CurrentProjectId.Equals(RequestedProjectId, ESearchCase::CaseSensitive)) { BeginLink(); return; }
	}
	if (Stage == ENativeProjectLinkStage::Verifying && (!State.Catalog.bWorkspaceRegistered
		|| !State.Catalog.CurrentProjectId.Equals(RequestedProjectId, ESearchCase::CaseSensitive)))
	{ Fail(LOCTEXT("TheWorkspaceReportsADifferentLinkReloadProjectsBef69e206", "The workspace reports a different link. Reload projects before retrying."), true); return; }
	State.Stage = ENativeProjectLinkStage::Idle; State.bCurrentSnapshot = true; State.bUnconfirmed = false;
	State.Selection = State.Catalog.CurrentProjectId;
	State.Status = !State.Catalog.bWorkspaceRegistered ? LOCTEXT("ThisWorkspaceIsNotRegisteredYetReconnectRemoteContbcc838", "This workspace is not registered yet. Reconnect remote control, then reload projects.")
		: State.Catalog.Projects.IsEmpty() ? LOCTEXT("NoProjectsAreAvailableInThisOrganizationCreateAPro0964c7", "No projects are available in this organization. Create a project in NeoStack, then reload.")
		: Stage == ENativeProjectLinkStage::Verifying || Stage == ENativeProjectLinkStage::Checking
			? State.Selection.IsEmpty() ? LOCTEXT("WorkspaceUnlinkedChatsAreGroupedByFolderName56e66b", "Workspace unlinked. Chats are grouped by folder name.") : LOCTEXT("WorkspaceLinkConfirmedExistingWorkspaceChatsFollow843427", "Workspace link confirmed. Existing workspace chats follow this project.")
			: LOCTEXT("ChooseAProjectAndApplyTheLinkExistingWorkspaceChatf07959", "Choose a project and apply the link. Existing workspace chats follow the selected project.");
	OnChanged.Broadcast();
}
void FNativeAccountProjects::BeginLink()
{
	const auto KeepAlive = AsShared(); const uint64 Ticket = ++Generation;
	State.Stage = ENativeProjectLinkStage::Linking; State.bUnconfirmed = true;
	State.Status = RequestedProjectId.IsEmpty() ? LOCTEXT("UnlinkingWorkspacefe9969", "Unlinking workspace…") : LOCTEXT("LinkingWorkspace45c425", "Linking workspace…");
	OnChanged.Broadcast();
	if (!IsCurrent(Ticket)) return;
	const TWeakPtr<FNativeAccountProjects> Weak = AsShared();
	Transport.Link(RequestedProjectId, [Weak, Ticket] { const auto Self = Weak.Pin(); return Self && Self->IsCurrent(Ticket); },
		[Weak, Ticket](bool bOk, const FString&)
		{
			const auto Self = Weak.Pin(); if (!Self) return;
			if (!Self->IsCurrent(Ticket)) { Self->ObserveContext(); return; }
			if (!bOk) { Self->Fail(LOCTEXT("TheLinkWasNotConfirmedReloadProjectsToCheckItsCurr47823e", "The link was not confirmed. Reload projects to check its current state before retrying."), true); return; }
			Self->Fetch(ENativeProjectLinkStage::Verifying);
		});
}
void FNativeAccountProjects::Fail(FText Error, bool bUnconfirmed)
{
	++Generation; State.Stage = ENativeProjectLinkStage::Idle; State.bCurrentSnapshot = false;
	State.bUnconfirmed = bUnconfirmed; State.Status = Error; OnChanged.Broadcast();
}
void FNativeAccountProjects::Timeout()
{
	const auto KeepAlive = AsShared();
	if (!State.IsPending() || bClosed) return;
	Fail(State.bUnconfirmed ? LOCTEXT("TheLinkRequestTimedOutItsOutcomeIsUnknownReloadPro67e232", "The link request timed out; its outcome is unknown. Reload projects before retrying.")
		: LOCTEXT("LoadingProjectsTimedOutReloadProjectsToRetry270045", "Loading projects timed out. Reload projects to retry."), State.bUnconfirmed);
}
void FNativeAccountProjects::Shutdown()
{
	if (bClosed) return;
	bClosed = true; ++Generation; State = {}; OnChanged.Clear();
}
}

#undef LOCTEXT_NAMESPACE
