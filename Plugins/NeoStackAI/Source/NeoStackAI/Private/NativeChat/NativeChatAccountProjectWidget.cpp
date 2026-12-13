// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAccountProjects.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeSettingsWake.h"
#include "NeoGatewayClient.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "NeoStackDeviceLink.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatAccountProjectWidget"

namespace NeoStackNativeChat
{
FNativeProjectLinkContext ReadNativeProjectLinkContext()
{
	const auto& Auth = FNeoStackAIModule::GetAuthManager(); const auto& State = Auth.GetState();
	FNativeProjectLinkContext Context;
	Context.UserId = State.User.Id; Context.OrganizationId = Auth.GetActiveOrgId();
	Context.bSignedIn = State.Status == ENeoStackAuthStatus::SignedIn; Context.bOffline = State.bUnreachable;
	if (Context.bSignedIn)
	{
		Context.DeviceId = FNeoStackDeviceLink::Get().GetDeviceId();
		Context.WorkspaceId = FNeoGatewayClient::LocalWorkspaceId();
	}
	return Context;
}
namespace
{
FNativeProjectLinkContext ReadProjectContext() { return ReadNativeProjectLinkContext(); }
FText ProjectName(const FNativeProjectCatalog& Catalog, const FString& Id)
{
	if (Id.IsEmpty()) return LOCTEXT("NoProject", "No project");
	for (const auto& Project : Catalog.Projects) if (Project->Id.Equals(Id, ESearchCase::CaseSensitive)) return FText::FromString(Project->Name);
	return FText::Format(LOCTEXT("UnavailableProject", "Unavailable project · {Id}"), FFormatNamedArguments{{TEXT("Id"), FText::FromString(Id)}});
}
}

class SNativeAccountProjectLinking final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeAccountProjectLinking) {} SLATE_ARGUMENT(TSharedPtr<FNativeAccountProjects>, Model) SLATE_ARGUMENT(TFunction<void(TSharedRef<SWidget>)>, AddDetails) SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Model = Args._Model;
		NoProject = MakeShared<FNativeAccountProject>(); NoProject->Name = TEXT("No project");
		const auto& Design = FNativeChatDesign::Get();
		const TWeakPtr<SNativeAccountProjectLinking> Weak = SharedThis(this);
		const TAttribute<FText> ApplyText = TAttribute<FText>::CreateLambda([Weak]
		{
			const auto Self = Weak.Pin();
			return Self ? (Self->Model->GetState().Selection.IsEmpty() ? LOCTEXT("Unlink", "Unlink") : LOCTEXT("Link", "Link")) : FText();
		});
		FNativeDesignAction ApplyArgs;
		ApplyArgs.Label = ApplyText.Get(); ApplyArgs.Tag = "NativeSettings.ProjectLink.Apply";
		ApplyArgs.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->Model->CanApply(); });
		ApplyArgs.OnClicked = FOnClicked::CreateSPLambda(this, [this] { Model->ApplySelection(); return FReply::Handled(); });
		const auto Apply = MakeNativeDesignAction(MoveTemp(ApplyArgs));
		// Keep the shared button's input/focus/style and its existing dynamic
		// Link/Unlink verb. Only the stable content and label attributes differ.
		Apply->SetContent(SNew(SBox).MinDesiredHeight(Design.SecondaryHeight).VAlign(VAlign_Center)
			[SNew(STextBlock).Text(ApplyText).Font(Design.LabelFont).ColorAndOpacity(FSlateColor::UseForeground())]);
		Apply->SetToolTipText(ApplyText);
#if WITH_ACCESSIBILITY
		Apply->SetAccessibleBehavior(EAccessibleBehavior::Custom, ApplyText);
#endif
		FNativeDesignAction ReloadArgs;
		ReloadArgs.Label = LOCTEXT("Reloadcce715", "Reload"); ReloadArgs.Tag = "NativeSettings.ProjectLink.Reload";
		ReloadArgs.Emphasis = ENativeDesignEmphasis::Secondary;
		ReloadArgs.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->Model->IsAvailable() && !Self->Model->GetState().IsPending(); });
		ReloadArgs.OnClicked = FOnClicked::CreateSPLambda(this, [this] { Model->Reload(); return FReply::Handled(); });
		const auto PickerControl = SNew(SBox).WidthOverride(112)
		[SAssignNew(Picker, SComboBox<TSharedPtr<FNativeAccountProject>>).Tag("NativeSettings.ProjectLink.Picker")
			.OptionsSource(&Rows).MaxListHeight(220)
			.IsEnabled_Lambda([this] { const auto& State = Model->GetState(); return !bStopped && Model->IsAvailable() && State.bCurrentSnapshot && State.Catalog.bWorkspaceRegistered && !State.IsPending(); })
			.OnGenerateWidget_Lambda([](TSharedPtr<FNativeAccountProject> Row)
			{
				return SNew(SBox).WidthOverride(240)[SNew(STextBlock).Font(FNativeChatDesign::Get().BodyFont)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text((Row ? (Row->Id.IsEmpty() ? LOCTEXT("NoProject", "No project") : FText::FromString(Row->Name)) : FText()))
					.ToolTipText((Row ? (Row->Id.IsEmpty() ? LOCTEXT("NoProject", "No project") : FText::FromString(Row->Name)) : FText()))];
			})
			.OnSelectionChanged_Lambda([this](TSharedPtr<FNativeAccountProject> Row, ESelectInfo::Type)
			{ if (Row && !bReconcilingSelection && !bStopped) Model->Select(Row->Id); })
			[SAssignNew(Selection, STextBlock).Font(Design.BodyFont).ColorAndOpacity(Design.Text).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]];
		ChildSlot[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,12)[MakeNativeDesignHeading(LOCTEXT("Workspace4ca0a7", "Workspace"))]
		+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignGroup({
			MakeNativeDesignSettingRow(LOCTEXT("CurrentProjectabfb80", "Current project"), LOCTEXT("ConfirmedCloudConnection67416e", "Confirmed cloud connection"),
				SNew(SBox).WidthOverride(112)[SAssignNew(Current, STextBlock).Tag("NativeSettings.ProjectLink.Current").Font(Design.BodyFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)], ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal),
			MakeNativeDesignSettingRow(LOCTEXT("Projectf6f4da", "Project"), LOCTEXT("ChooseACloudProjectaa2e4b", "Choose a cloud project"), PickerControl, ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal),
			MakeNativeDesignSettingRow(LOCTEXT("Connection6512ee", "Connection"), LOCTEXT("ApplyYourProjectChoice754d8e", "Apply your project choice"), Apply, ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal),
			MakeNativeDesignSettingRow(LOCTEXT("ProjectListc60dfc", "Project list"), LOCTEXT("CheckAvailableProjects72610d", "Check available projects"), MakeNativeDesignAction(MoveTemp(ReloadArgs)), ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal),
			MakeNativeDesignSettingRow(LOCTEXT("Statusbae7d5", "Status"), LOCTEXT("ConnectionVerificationfc841f", "Connection verification"),
				MakeNativeDesignStatusChip(SNew(SBox).WidthOverride(76)[SAssignNew(Status, STextBlock).Tag("NativeSettings.ProjectLink.Status").Font(Design.BodyFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)], ENativeDesignIcon::Info), ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal) })]];
		if (Args._AddDetails)
			Args._AddDetails(SNew(STextBlock).Font(Design.HelperFont).AutoWrapText(true).Text_Lambda([Weak]
			{ const auto Self = Weak.Pin(); return Self ? FText::Format(LOCTEXT("ProjectHelp", "No project groups chats by their local folder name.\n{Status}"), FFormatNamedArguments{{TEXT("Status"), Self->Model->GetState().Status}}) : FText(); }));
		Model->OnChanged.AddSP(this, &SNativeAccountProjectLinking::Refresh);
		RefreshContext();
	}
	~SNativeAccountProjectLinking() { Shutdown(); }
	void RefreshContext()
	{
		if (bStopped) return;
		const bool bChanged = Model->ObserveContext();
		if (bChanged && Model->IsAvailable() && !Model->GetState().IsPending()) Model->Reload();
		Refresh();
	}
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; StopDeadline(); Wake.Stop();
		if (Model) { Model->OnChanged.RemoveAll(this); Model->Shutdown(); }
	}

	bool HasPendingTimer() const { return HasActiveTimers(); }
private:
	void StopDeadline()
	{
		if (const auto Timer = Deadline.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
		Deadline.Reset();
	}
	void Refresh()
	{
		if (bStopped) return;
		const auto& State = Model->GetState();
		bool bRowsChanged = Rows.Num() != State.Catalog.Projects.Num() + 1;
		if (!bRowsChanged) for (int32 I = 0; I < State.Catalog.Projects.Num(); ++I)
			if (Rows[I + 1] != State.Catalog.Projects[I]) { bRowsChanged = true; break; }
		if (bRowsChanged) { Rows = State.Catalog.Projects; Rows.Insert(NoProject, 0); Picker->RefreshOptions(); }
		TSharedPtr<FNativeAccountProject> Selected;
		for (const auto& Row : Rows) if (Row->Id.Equals(State.Selection, ESearchCase::CaseSensitive)) { Selected = Row; break; }
		// Closed-combo keyboard navigation also uses Direct. Suppress only our
		// own reconciliation; an actual keyboard choice must update the draft.
		{
			TGuardValue<bool> Reconciling(bReconcilingSelection, true);
			Picker->SetSelectedItem(Selected);
		}
		const FText SelectedName = State.bHasSnapshot ? ProjectName(State.Catalog, State.Selection) : LOCTEXT("LoadProjects", "Load projects to choose");
		Selection->SetText(SelectedName); Selection->SetToolTipText(SelectedName);
        const FText CurrentName = !State.bHasSnapshot ? LOCTEXT("CurrentNotLoaded", "Current project: Not loaded")
            : !State.Catalog.bWorkspaceRegistered ? LOCTEXT("CurrentNotRegistered", "Current project: Workspace not registered")
            : FText::Format(State.bCurrentSnapshot ? LOCTEXT("CurrentNamed", "Current project: {Project}") : LOCTEXT("LastNamed", "Last observed project: {Project}"),
                FFormatNamedArguments{{TEXT("Project"), ProjectName(State.Catalog, State.Catalog.CurrentProjectId)}});
        Current->SetText(!State.bHasSnapshot ? LOCTEXT("NotChecked", "Not checked") : !State.Catalog.bWorkspaceRegistered ? LOCTEXT("NotRegistered", "Not registered") : ProjectName(State.Catalog, State.Catalog.CurrentProjectId));
        Current->SetToolTipText(CurrentName);
        const FText ShortStatus = State.Stage == ENativeProjectLinkStage::Loading ? LOCTEXT("Loading", "Loading")
            : State.Stage == ENativeProjectLinkStage::Checking ? LOCTEXT("Checking", "Checking")
            : State.Stage == ENativeProjectLinkStage::Linking ? LOCTEXT("Connecting", "Connecting")
            : State.Stage == ENativeProjectLinkStage::Verifying ? LOCTEXT("Verifying", "Verifying")
            : State.bUnconfirmed ? LOCTEXT("NotChecked", "Not checked")
            : State.bCurrentSnapshot && State.Catalog.bWorkspaceRegistered ? LOCTEXT("Ready", "Ready") : LOCTEXT("NotChecked", "Not checked");
        Status->SetText(ShortStatus); Status->SetToolTipText(State.Status);
		if (ObservedStage != State.Stage)
		{
			StopDeadline(); ObservedStage = State.Stage;
			if (State.IsPending())
			{
				const TWeakPtr<SNativeAccountProjectLinking> Weak = SharedThis(this);
				Deadline = RegisterActiveTimer(30.f, FWidgetActiveTimerDelegate::CreateLambda([Weak](double, float)
				{
					if (auto Self = Weak.Pin()) { Self->Deadline.Reset(); Self->Model->Timeout(); }
					return EActiveTimerReturnType::Stop;
				}));
			}
		}
		Wake.Request();
	}
	TSharedPtr<FNativeAccountProjects> Model;
	TSharedPtr<FNativeAccountProject> NoProject;
	TArray<TSharedPtr<FNativeAccountProject>> Rows;
	TSharedPtr<SComboBox<TSharedPtr<FNativeAccountProject>>> Picker;
	TSharedPtr<STextBlock> Current, Selection, Status;
	TWeakPtr<FActiveTimerHandle> Deadline;
	FNativeSettingsWake Wake{*this};
	ENativeProjectLinkStage ObservedStage = ENativeProjectLinkStage::Idle;
	bool bStopped = false;
	bool bReconcilingSelection = false;
};

TSharedRef<SWidget> BuildNativeAccountProjectLinking(TFunction<void(TSharedRef<SWidget>)> AddDetails)
{
	FNativeProjectLinkTransport Transport;
	Transport.ReadContext = ReadProjectContext;
	Transport.Fetch = [](FNativeProjectLinkTransport::FCatalogDone Done)
	{
		FNeoGatewayClient::Get().FetchWorkspaceCatalog([Done = MoveTemp(Done)](bool bOk, TSharedPtr<FJsonObject> Body, const FString& Error, const FString&)
		{ Done(bOk, MoveTemp(Body), Error); });
	};
	Transport.Link = [](const FString& Project, TFunction<bool()> Eligible, FNativeProjectLinkTransport::FLinkDone Done)
	{ FNeoGatewayClient::Get().LinkWorkspace(Project, MoveTemp(Done), MoveTemp(Eligible)); };
	return SNew(SNativeAccountProjectLinking).Model(MakeShared<FNativeAccountProjects>(MoveTemp(Transport))).AddDetails(MoveTemp(AddDetails));
}
void RefreshNativeAccountProjectLinking(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeAccountProjectLinking>(Widget)->RefreshContext(); }
void ShutdownNativeAccountProjectLinking(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeAccountProjectLinking>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeAccountProjectLinkingForTest(TSharedRef<FNativeAccountProjects> Model)
{ return SNew(SNativeAccountProjectLinking).Model(Model); }
bool NativeAccountProjectLinkingHasTimerForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeAccountProjectLinking>(Widget)->HasPendingTimer(); }
#endif
}

#undef LOCTEXT_NAMESPACE
