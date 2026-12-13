// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatProviderSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPSettings.h"
#include "UObject/StrongObjectPtr.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Layout/SBox.h"
#include "Chat/ChatModelRegistry.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NativeChatProviders"
namespace NeoStackNativeChat
{
bool ValidateProviderEndpoint(const FString& Value, bool bAllowEmpty, FString& Error)
{
 FText Message;
 const bool Success = ValidateProviderEndpoint(Value, bAllowEmpty, Message);
 Error = Message.ToString(); return Success;
}

bool ValidateProviderEndpoint(const FString& Value, bool bAllowEmpty, FText& Error)
{
	Error = FText();
	const FString Url = Value.TrimStartAndEnd();
	if (Url.IsEmpty()) { if (bAllowEmpty) return true; Error = LOCTEXT("EnterAnEndpointUrlfb938d", "Enter an endpoint URL."); return false; }
	int32 Prefix = Url.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase) ? 8 : Url.StartsWith(TEXT("http://"), ESearchCase::IgnoreCase) ? 7 : 0;
	if (!Prefix) { Error = LOCTEXT("UseAnHttpOrHttpsEndpointcb3508", "Use an http:// or https:// endpoint."); return false; }
	for (TCHAR Character : Url) if (FChar::IsWhitespace(Character) || Character < 32 || Character == TEXT('\\'))
		{ Error = LOCTEXT("TheEndpointContainsInvalidWhitespaceOrPathSeparatorsdd7688", "The endpoint contains invalid whitespace or path separators."); return false; }
	FString Authority = Url.Mid(Prefix); int32 Slash; if (Authority.FindChar(TEXT('/'), Slash)) Authority = Authority.Left(Slash);
	if (Authority.IsEmpty() || Authority.Contains(TEXT("@")) || Url.Contains(TEXT("?")) || Url.Contains(TEXT("#")))
		{ Error = LOCTEXT("UseAHostAndOptionalPathCredentialsQueryParametersAndFragd10ee0", "Use a host and optional path; credentials, query parameters and fragments do not belong in the endpoint."); return false; }
	FString Host = Authority, Port; int32 Colon = INDEX_NONE;
	if (Authority.FindChar(TEXT(':'), Colon)) { Host = Authority.Left(Colon); Port = Authority.Mid(Colon + 1); }
	if (Host.IsEmpty() || Host.StartsWith(TEXT(".")) || Host.EndsWith(TEXT(".")) || Host.Contains(TEXT("..")))
		{ Error = LOCTEXT("EnterAValidHostnameOrIpv4Address0dfc58", "Enter a valid hostname or IPv4 address."); return false; }
	TArray<FString> Labels; Host.ParseIntoArray(Labels, TEXT("."));
	bool bNumericHost = true;
	for (TCHAR C : Host) bNumericHost &= (C >= '0' && C <= '9') || C == '.';
	if (bNumericHost)
	{
		if (Labels.Num() != 4) { Error = LOCTEXT("EnterACompleteIpv4Address24500b", "Enter a complete IPv4 address."); return false; }
		for (const FString& Part : Labels) if (Part.Len() > 3 || FCString::Atoi(*Part) > 255) { Error = LOCTEXT("InvalidIpv4Address6044ba", "Invalid IPv4 address."); return false; }
	}
	for (const FString& Label : Labels)
	{
		if (Label.Len() > 63 || Label.StartsWith(TEXT("-")) || Label.EndsWith(TEXT("-"))) { Error = LOCTEXT("InvalidHostnameLabel818e72", "Invalid hostname label."); return false; }
		for (TCHAR C : Label) if (!((C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '-'))
			{ Error = LOCTEXT("UseAnAsciiHostnameOrIpv4AddressIpv6EndpointsAreNotSuppor9d6ccf", "Use an ASCII hostname or IPv4 address; IPv6 endpoints are not supported by this form yet."); return false; }
	}
	if (Colon != INDEX_NONE)
	{
		if (Port.IsEmpty() || Port.Len() > 5) { Error = LOCTEXT("PortMustBeBetween1And655354ad288", "Port must be between 1 and 65535."); return false; }
		for (TCHAR C : Port) if (C < '0' || C > '9') { Error = LOCTEXT("PortMustBeNumeric603427", "Port must be numeric."); return false; }
		const int32 Number = FCString::Atoi(*Port); if (Number < 1 || Number > 65535) { Error = LOCTEXT("PortMustBeBetween1And655354ad288", "Port must be between 1 and 65535."); return false; }
	}
	return true;
}

class SNativeProviderSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeProviderSettings) : _Settings(nullptr) {}
		SLATE_ARGUMENT(UACPSettings*, Settings)
		SLATE_ARGUMENT(TSharedPtr<FChatModelRegistry>, Registry)
		SLATE_ARGUMENT(FString, InitialProvider)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		SettingsService.Reset(Args._Settings ? Args._Settings : UACPSettings::Get());
		RegistryOwner = Args._Registry; Registry = RegistryOwner ? RegistryOwner.Get() : &FChatModelRegistry::Get();
		Selected = Args._InitialProvider;
		const auto& D = FNativeChatDesign::Get();
		const TWeakPtr<SNativeProviderSettings> Weak = SharedThis(this);
		const auto Picker = SNew(SComboButton).ComboButtonStyle(&FNativeChatStyle::Get().ComboButton)
			.ContentPadding(FMargin(10,6)).Tag("NativeSettings.Provider.Picker").OnGetMenuContent(this, &SNativeProviderSettings::ProviderMenu)
			.ButtonContent()[SNew(STextBlock).Font(D.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([Weak] { const auto Self = Weak.Pin(); if (!Self) return FText(); const auto P = Self->Registry->FindProvider(Self->Selected); return P ? FText::FromString(P->GetDisplayName()) : LOCTEXT("Choose", "Choose provider"); })];
		const auto NewProvider = Action(LOCTEXT("New", "New"),
			FOnClicked::CreateSPLambda(this, [this] { Select(FString()); return FReply::Handled(); }), ENativeDesignEmphasis::Secondary, LOCTEXT("NewHint", "Create a custom provider."), "NativeSettings.Provider.New");
		const auto Reload = Action(LOCTEXT("ReloadSaved", "Reload"), FOnClicked::CreateSPLambda(this, [this]
		{
			FString Error;
			if (!SettingsService->LoadProviderPreferencesChecked(Error)) { SetStatus(LOCTEXT("Failed", "Failed"), FText::FromString(Error), ENativeDesignIcon::Warning); return FReply::Handled(); }
			Registry->SyncUserProviders();
			for (const auto& Provider : Registry->GetAllProviders())
				if (!SettingsService->FindUserChatProvider(Provider->GetId())) Registry->RefreshProvider(Provider->GetId(), true);
			Rebuild(); SetStatus(LOCTEXT("ReloadedShort", "Reloaded"), LOCTEXT("Reloaded", "Saved settings reloaded; unsaved drafts are retained."), ENativeDesignIcon::Check); return FReply::Handled();
		}), ENativeDesignEmphasis::Secondary, LOCTEXT("ReloadSavedHint", "Load saved settings while keeping unsaved drafts."), "NativeSettings.Provider.Reload");
		ChildSlot[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignHeading(LOCTEXT("Title", "Chat providers"))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SectionGap,0,10)
			[SNew(STextBlock).Text(LOCTEXT("ProvidersSection", "Providers")).Font(D.SectionFont)]
		+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignGroup({
			MakeNativeDesignSettingRow(LOCTEXT("ProviderLabel", "Provider"), LOCTEXT("ProviderHint", "Choose a connection to manage."), Picker, ENativeDesignIcon::Globe, ENativeDesignSettingLayout::SingleLineHorizontal),
			MakeNativeDesignSettingRow(LOCTEXT("NewLabel", "Custom provider"), LOCTEXT("NewHint", "Create a custom provider."), NewProvider, ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal),
			MakeNativeDesignSettingRow(LOCTEXT("ReloadLabel", "Saved settings"), LOCTEXT("ReloadHint", "Reload without losing drafts."), Reload, ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal)})]
		+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Body, SVerticalBox)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0).HAlign(HAlign_Left)[MakeNativeDesignStatusChip(SAssignNew(Status, STextBlock).Tag("NativeSettings.Provider.Status")
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis).Font(D.BodyFont).ColorAndOpacity(D.Text), TAttribute<ENativeDesignIcon>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self ? Self->StatusIcon : ENativeDesignIcon::Info; }))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SectionGap,0,0)[MakeNativeDesignDetails(SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText)
				.Text(LOCTEXT("ProviderDetails", "Default endpoints apply when an override is empty; saved API keys are never displayed."))
				.ToolTipText(LOCTEXT("ProviderDetails", "Default endpoints apply when an override is empty; saved API keys are never displayed."))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SNew(STextBlock).Font(D.HelperFont).ColorAndOpacity(D.MutedText)
				.Text_Lambda([Weak] { const auto Self = Weak.Pin(); return Self ? Self->StatusDetail : FText(); })
				.ToolTipText_Lambda([Weak] { const auto Self = Weak.Pin(); return Self ? Self->StatusDetail : FText(); })
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)], "NativeSettings.Provider.Details")]];
		Status->SetToolTipText(TAttribute<FText>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self ? Self->StatusDetail : FText(); }));
		Rebuild();
		Handle = Registry->OnChanged.AddSP(this, &SNativeProviderSettings::RegistryChanged);
	}
	~SNativeProviderSettings() { Wake.Stop(); Registry->OnChanged.Remove(Handle); }
private:
	TSharedRef<SWidget> ProviderMenu()
	{
		const auto Options = SNew(SVerticalBox);
		for (const auto& P : Registry->GetAllProviders())
		{
			FNativeDesignAction Choice; Choice.Label = FText::FromString(P->GetDisplayName());
			Choice.ToolTip = FText::FromString(P->GetDescription()); Choice.Tag = "NativeSettings.Provider.Option";
			Choice.OnClicked = FOnClicked::CreateSPLambda(this, [this, Id=P->GetId()]
			{ Select(Id); FSlateApplication::Get().DismissAllMenus(); return FReply::Handled(); });
			const ENativeDesignIcon Icon = P->GetId() == TEXT("neostack") ? ENativeDesignIcon::Sparkles
				: SettingsService->FindUserChatProvider(P->GetId()) ? ENativeDesignIcon::Settings : ENativeDesignIcon::Globe;
			const FText ChoiceLabel = Choice.Label, Description = Choice.ToolTip;
			Options->AddSlot().AutoHeight()[MakeNativeDesignCardAction(MakeNativeDesignOptionCopy(ChoiceLabel,
				Description, NativeDesignIconBrush(Icon)), MoveTemp(Choice))];
		}
		return SNew(SBox).WidthOverride(280).MaxDesiredHeight(360)
			[SNew(SScrollBox) + SScrollBox::Slot()[Options]];
	}
	void Select(FString Id) { CaptureDraft(); if (Key) Key->SetText(FText::GetEmpty()); SecretDraft = FText::GetEmpty(); Selected = MoveTemp(Id); ModelPage = 0; Rebuild(false); }
	bool Persisted()
	{
		const FString& Error = SettingsService->GetProviderPersistenceError();
		if (!Error.IsEmpty()) { SetStatus(LOCTEXT("Failed", "Failed"), FText::FromString(Error), ENativeDesignIcon::Warning); return false; }
		return true;
	}
	void CaptureDraft()
	{
		if (Key) SecretDraft = Key->GetText();
		if (Url) { auto& Draft = Drafts.FindOrAdd(Selected); Draft.Url = Url->GetText(); if (Name) Draft.Name = Name->GetText(); }
	}
	void RegistryChanged(const FChatModelRegistryChange& Change)
	{
		Wake.Request();
		if (!Selected.IsEmpty() && (Change.ProviderId.IsEmpty() || Change.ProviderId == Selected))
			UpdateDiscoveryStatus();
	}
	void UpdateDiscoveryStatus()
	{
		if (!Persisted()) return;
		const auto State = Registry->GetDiscoveryStatus(Selected);
		const auto Provider = Registry->FindProvider(Selected);
		const auto Count = FText::AsNumber(Registry->GetModels(Selected).Num());
		const FText Detail = State.bPending ? LOCTEXT("Discovering", "Refreshing models…")
			: State.bHasCompleted && !State.bSucceeded ? FText::Format(LOCTEXT("DiscoveryFailed", "Model refresh failed: {0}"), FText::FromString(State.Error))
			: State.bHasCompleted ? FText::Format(LOCTEXT("Discovered", "{0} models available."), Count)
			: Provider && Provider->SupportsModelDiscovery() ? FText::Format(LOCTEXT("Cached", "{0} cached models. Refresh to check the endpoint."), Count)
			: FText::Format(LOCTEXT("StaticModels", "{0} configured models. This provider does not use model discovery."), Count);
		SetStatus(State.bPending ? LOCTEXT("RefreshingShort", "Refreshing")
			: State.bHasCompleted && !State.bSucceeded ? LOCTEXT("RefreshFailedShort", "Refresh failed")
			: FText::Format(LOCTEXT("ModelsShort", "{0} models"), Count), Detail,
			State.bHasCompleted && !State.bSucceeded ? ENativeDesignIcon::Warning : ENativeDesignIcon::Info);
	}
	void SetStatus(const FText& Label, const FText& Detail = FText(), ENativeDesignIcon Icon = ENativeDesignIcon::Info)
	{
		StatusDetail = Detail.IsEmpty() ? Label : Detail; StatusIcon = Icon;
		if (Status) Status->SetText(Label);
		Wake.Request();
	}
	TSharedRef<SButton> Action(const FText& Text, FOnClicked Clicked,
		ENativeDesignEmphasis Emphasis = ENativeDesignEmphasis::Secondary, const FText& Hint = FText(), FName WidgetTag = NAME_None)
	{
		FNativeDesignAction A; A.Label = Text; A.ToolTip = Hint; A.OnClicked = MoveTemp(Clicked); A.Emphasis = Emphasis; A.Tag = WidgetTag;
		const TWeakPtr<SNativeProviderSettings> Weak = SharedThis(this);
		A.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { return Weak.IsValid(); });
		return MakeNativeDesignAction(MoveTemp(A));
	}
	struct FGroup
	{
		TSharedPtr<SBox> Container;
		TArray<TSharedRef<SWidget>> Rows;
	};
	TArray<TSharedRef<FGroup>> Groups;
	TSharedRef<FGroup> Section(const FText& Title, const FText& Description = FText())
	{
		const auto& D = FNativeChatDesign::Get();
		const auto Group = MakeShared<FGroup>();
		Body->AddSlot().AutoHeight().Padding(0,D.SectionGap,0,10)
			[SNew(STextBlock).Text(Title).ToolTipText(Title).Font(D.SectionFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)];
		Body->AddSlot().AutoHeight()[SAssignNew(Group->Container, SBox)];
		if (!Description.IsEmpty()) Group->Rows.Add(MakeNativeDesignSettingRow(Title, Description, SNullWidget::NullWidget,
			ENativeDesignIcon::Info, ENativeDesignSettingLayout::SingleLineHorizontal));
		Groups.Add(Group);
		return Group;
	}
	void Field(const TSharedRef<FGroup>& Group, const FText& Label, const TSharedRef<SWidget>& Control, const FText& Description = FText())
	{
		Group->Rows.Add(MakeNativeDesignSettingRow(Label, Description, Control,
			ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal));
	}
	void Rebuild(bool bCapture = true)
	{
		const TWeakPtr<SNativeProviderSettings> Weak = SharedThis(this);
		if (bCapture) CaptureDraft();
		const FText PendingKey = SecretDraft;
		Body->ClearChildren(); Groups.Reset();
		ON_SCOPE_EXIT { for (const auto& Group : Groups) Group->Container->SetContent(MakeNativeDesignGroup(MoveTemp(Group->Rows))); Groups.Reset(); };
		Key.Reset(); Name.Reset(); Url.Reset(); ModelId.Reset(); ModelName.Reset();
		if (Status) SetStatus(LOCTEXT("NotChecked", "Not checked"));
		auto* Settings = SettingsService.Get();
		const auto Provider = Registry->FindProvider(Selected);
		const auto* Custom = Settings->FindUserChatProvider(Selected);
		const bool Creating = Selected.IsEmpty();
		if (!Creating && !Provider) { Section(LOCTEXT("Gone", "Provider unavailable")); return; }
		if (!Creating)
		{
			FNativeDesignSwitch Toggle; Toggle.Label = LOCTEXT("Enabled", "Enabled"); Toggle.Tag = "NativeSettings.Provider.Enabled";
			Toggle.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { return Weak.IsValid(); });
			Toggle.IsChecked = TAttribute<ECheckBoxState>::CreateLambda([Weak] { const auto Self = Weak.Pin(); if (!Self) return ECheckBoxState::Unchecked; const auto* Row = Self->SettingsService->FindChatProviderSettings(Self->Selected); return !Row || Row->bEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; });
			Toggle.OnChanged = FOnCheckStateChanged::CreateSPLambda(this, [this](ECheckBoxState State) { SettingsService->SetChatProviderEnabled(Selected, State == ECheckBoxState::Checked); Persisted(); });
			Field(Section(LOCTEXT("AvailabilityTitle", "Availability")), LOCTEXT("Enabled", "Enabled"), MakeNativeDesignSwitch(MoveTemp(Toggle)), LOCTEXT("EnabledHint", "Make this provider available in chat."));
		}
		if (Selected == TEXT("neostack")) { Section(LOCTEXT("CloudTitle", "NeoStack Cloud"), LOCTEXT("Cloud", "Manage your signed-in account in Account & usage.")); return; }
		const auto Connection = Section(Creating ? LOCTEXT("NewTitle", "Custom provider") : LOCTEXT("ConnectionTitle", "Connection"));
		if (Creating || Custom)
			Field(Connection, LOCTEXT("Name", "Provider name"), SAssignNew(Name, SEditableTextBox).MinDesiredWidth(420).Font(FNativeChatDesign::Get().BodyFont).Padding(FMargin(8,6)).Text(Drafts.Contains(Selected) ? Drafts[Selected].Name : FText::FromString(Custom ? Custom->DisplayName : FString())), LOCTEXT("NameHint", "Name shown in the provider list."));
		Field(Connection, Creating || Custom ? LOCTEXT("Endpoint", "Endpoint URL") : LOCTEXT("Override", "Endpoint override"),
			SAssignNew(Url, SEditableTextBox).MinDesiredWidth(420).Font(FNativeChatDesign::Get().BodyFont).Padding(FMargin(8,6)).Tag("NativeSettings.Provider.Endpoint").Text(Drafts.Contains(Selected) ? Drafts[Selected].Url : FText::FromString(Custom ? Custom->BaseUrl : Settings->GetChatProviderBaseUrlOverride(Selected))), Creating || Custom ? LOCTEXT("CustomEndpointHint", "Enter the OpenAI-compatible API URL.") : LOCTEXT("EndpointHint", "Leave blank to use the provider default."));
		Url->SetToolTipText(TAttribute<FText>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && Self->Url ? Self->Url->GetText() : FText(); }));
		Field(Connection, LOCTEXT("SaveConnection", "Save connection"), Action(Creating ? LOCTEXT("Create", "Create") : LOCTEXT("Save", "Save"),
			FOnClicked::CreateSP(this, &SNativeProviderSettings::SaveEndpoint), ENativeDesignEmphasis::Primary, FText(), "NativeSettings.Provider.Save"), LOCTEXT("SaveConnectionHint", "Apply this endpoint draft."));
		if (Creating) return;
		if (Provider->RequiresApiKey())
		{
			const auto Access = Section(LOCTEXT("AccessTitle", "Access"));
			Field(Access, LOCTEXT("KeyLabel", "API key"), SAssignNew(Key, SEditableTextBox).MinDesiredWidth(420).Tag("NativeSettings.Provider.Key").Font(FNativeChatDesign::Get().BodyFont).Padding(FMargin(8,6)).IsPassword(true).Text(PendingKey), LOCTEXT("KeyHint", "Enter a replacement key."));
			Field(Access, LOCTEXT("ReplaceLabel", "Replace saved key"), Action(LOCTEXT("Replace", "Replace key"), FOnClicked::CreateSPLambda(this, [this] {
				const FString Replacement = Key->GetText().ToString().TrimStartAndEnd();
				if (Replacement.IsEmpty()) { SetStatus(LOCTEXT("EmptyKeyShort", "Key required"), LOCTEXT("EmptyKey", "Enter a replacement key, or use Clear saved key."), ENativeDesignIcon::Warning); return FReply::Handled(); }
				SettingsService->SetChatProviderApiKey(Selected, Replacement); if (!Persisted()) return FReply::Handled(); Key->SetText(FText::GetEmpty()); SecretDraft = FText::GetEmpty();
				Registry->RefreshProvider(Selected, true); SetStatus(LOCTEXT("KeySavedShort", "Key saved"), LOCTEXT("KeySaved", "Key replaced. Model refresh requested."), ENativeDesignIcon::Check); return FReply::Handled(); })), LOCTEXT("ReplaceHint", "Save the new key explicitly."));
			Field(Access, LOCTEXT("ClearLabel", "Remove saved key"), Action(LOCTEXT("Clear", "Clear"), FOnClicked::CreateSPLambda(this, [this] {
				SettingsService->SetChatProviderApiKey(Selected, FString()); if (!Persisted()) return FReply::Handled(); Key->SetText(FText::GetEmpty()); SecretDraft = FText::GetEmpty();
				Registry->RefreshProvider(Selected, true); SetStatus(LOCTEXT("ClearedShort", "Key removed"), LOCTEXT("Cleared", "Saved key cleared."), ENativeDesignIcon::Check); return FReply::Handled(); }), ENativeDesignEmphasis::Secondary), LOCTEXT("ClearHint", "Remove this provider credential."));
		}
		if (Custom)
		{
			TArray<TSharedRef<SWidget>> Options;
			FNativeDesignSwitch Requires; Requires.Tag = "NativeSettings.Provider.RequiresKey"; Requires.Label = LOCTEXT("Requires", "Requires API key");
			Requires.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { return Weak.IsValid(); });
			Requires.IsChecked = TAttribute<ECheckBoxState>::CreateLambda([Weak] { const auto Self = Weak.Pin(); if (!Self) return ECheckBoxState::Unchecked; const auto* P = Self->SettingsService->FindUserChatProvider(Self->Selected); return P && P->bRequiresApiKey ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; });
			Requires.OnChanged = FOnCheckStateChanged::CreateSPLambda(this, [this](ECheckBoxState S) { SettingsService->UpdateUserChatProvider(Selected, [S](FUserChatProvider& P) { P.bRequiresApiKey = S == ECheckBoxState::Checked; }); if (!Persisted()) return; Registry->SyncUserProviders(); Rebuild(); });
			Options.Add(MakeNativeDesignSettingRow(LOCTEXT("Requires", "Requires API key"), LOCTEXT("RequiresHint", "Require authentication for requests."), MakeNativeDesignSwitch(MoveTemp(Requires)), ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal));
			FNativeDesignSwitch Discovery; Discovery.Tag = "NativeSettings.Provider.Discovery"; Discovery.Label = LOCTEXT("Discovery", "Model discovery");
			Discovery.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { return Weak.IsValid(); });
			Discovery.IsChecked = TAttribute<ECheckBoxState>::CreateLambda([Weak] { const auto Self = Weak.Pin(); if (!Self) return ECheckBoxState::Unchecked; const auto* P = Self->SettingsService->FindUserChatProvider(Self->Selected); return P && P->bEnableDiscovery ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; });
			Discovery.OnChanged = FOnCheckStateChanged::CreateSPLambda(this, [this](ECheckBoxState S) { SettingsService->UpdateUserChatProvider(Selected, [S](FUserChatProvider& P) { P.bEnableDiscovery = S == ECheckBoxState::Checked; }); if (!Persisted()) return; Registry->SyncUserProviders(); });
			Options.Add(MakeNativeDesignSettingRow(LOCTEXT("Discovery", "Model discovery"), LOCTEXT("DiscoveryHint", "Read models from the endpoint."), MakeNativeDesignSwitch(MoveTemp(Discovery)), ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal));
			const auto ProviderOptions = Section(LOCTEXT("OptionsTitle", "Options")); ProviderOptions->Rows = MoveTemp(Options);
			const auto Models = Section(LOCTEXT("ModelsTitle", "Manual models"));
			Field(Models, LOCTEXT("ModelId", "Model ID"), SAssignNew(ModelId, SEditableTextBox).Tag("NativeSettings.Provider.ModelId").MinDesiredWidth(420).Font(FNativeChatDesign::Get().BodyFont).Padding(FMargin(8,6)), LOCTEXT("ModelIdHint", "Identifier accepted by the provider."));
			Field(Models, LOCTEXT("ModelName", "Display name"), SAssignNew(ModelName, SEditableTextBox).Tag("NativeSettings.Provider.ModelName").MinDesiredWidth(420).Font(FNativeChatDesign::Get().BodyFont).Padding(FMargin(8,6)), LOCTEXT("ModelNameHint", "Optional name shown in chat."));
			Field(Models, LOCTEXT("SaveModelLabel", "Save model"), Action(LOCTEXT("AddModel", "Save model"), FOnClicked::CreateSPLambda(this, [this] {
				FChatModelEntry Entry; Entry.ModelId = ModelId->GetText().ToString().TrimStartAndEnd(); Entry.DisplayName = ModelName->GetText().ToString().TrimStartAndEnd();
				if (Entry.ModelId.IsEmpty()) { SetStatus(LOCTEXT("NoModelShort", "Model ID required"), LOCTEXT("NoModel", "Enter a model ID."), ENativeDesignIcon::Warning); return FReply::Handled(); }
				if (Entry.DisplayName.IsEmpty()) Entry.DisplayName = Entry.ModelId;
				SettingsService->UpdateUserChatProvider(Selected, [&Entry](FUserChatProvider& P) {
					if (auto* Existing = P.StaticModels.FindByPredicate([&Entry](const FChatModelEntry& M) { return M.ModelId == Entry.ModelId; })) Existing->DisplayName = Entry.DisplayName;
					else P.StaticModels.Add(Entry);
				}); if (!Persisted()) return FReply::Handled(); Registry->SyncUserProviders(); Rebuild(); SetStatus(LOCTEXT("ModelSaved", "Model saved"), FText(), ENativeDesignIcon::Check); return FReply::Handled(); }), ENativeDesignEmphasis::Secondary, FText(), "NativeSettings.Provider.SaveModel"), LOCTEXT("ModelHint", "Update the name for a matching model ID."));
			constexpr int32 PageSize = 12;
			ModelPage = FMath::Clamp(ModelPage, 0, FMath::Max(0, (Custom->StaticModels.Num() - 1) / PageSize));
			for (int32 Index = ModelPage * PageSize; Index < FMath::Min(Custom->StaticModels.Num(), (ModelPage + 1) * PageSize); ++Index)
			{
				const auto& Model = Custom->StaticModels[Index];
				Models->Rows.Add(MakeNativeDesignSettingRow(FText::FromString(Model.ModelId), FText::FromString(Model.DisplayName),
					Action(LOCTEXT("RemoveModel", "Remove"), FOnClicked::CreateSPLambda(this, [this, Id=Model.ModelId] {
					SettingsService->RemoveUserChatProviderModel(Selected, Id); if (!Persisted()) return FReply::Handled(); Registry->SyncUserProviders(); Rebuild(); return FReply::Handled(); }), ENativeDesignEmphasis::Secondary), ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal));
				Models->Rows.Last()->SetTag("NativeSettings.Provider.ModelRow");
			}
			if (Custom->StaticModels.Num() > PageSize)
			{
				auto Previous = Action(LOCTEXT("PreviousModels", "Previous"), FOnClicked::CreateSPLambda(this, [this] { --ModelPage; Rebuild(); return FReply::Handled(); }), ENativeDesignEmphasis::Quiet);
				auto Next = Action(LOCTEXT("NextModels", "Next"), FOnClicked::CreateSPLambda(this, [this] { ++ModelPage; Rebuild(); return FReply::Handled(); }), ENativeDesignEmphasis::Quiet, FText(), "NativeSettings.Provider.NextModels");
				Previous->SetEnabled(TAttribute<bool>::CreateLambda([Weak, Enabled=ModelPage > 0] { return Weak.IsValid() && Enabled; }));
				Next->SetEnabled(TAttribute<bool>::CreateLambda([Weak, Enabled=(ModelPage + 1) * PageSize < Custom->StaticModels.Num()] { return Weak.IsValid() && Enabled; }));
				Field(Models, LOCTEXT("Pages", "Model pages"), SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1)[Previous] + SHorizontalBox::Slot().FillWidth(1).Padding(6,0,0,0)[Next],
					LOCTEXT("PageHint", "Show up to 12 models per page."));
			}
			Field(ProviderOptions, LOCTEXT("DeleteLabel", "Delete provider"), Action(LOCTEXT("Delete", "Delete"), FOnClicked::CreateSPLambda(this, [this] {
				SettingsService->DeleteUserChatProvider(Selected); if (!Persisted()) return FReply::Handled(); Drafts.Remove(Selected); Registry->SyncUserProviders(); Select(FString()); return FReply::Handled(); }), ENativeDesignEmphasis::Secondary), LOCTEXT("DeleteHint", "Remove the custom provider and its models."));
		}
		FNativeDesignAction RefreshModels; RefreshModels.Label = LOCTEXT("Refresh", "Refresh models");
		RefreshModels.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); if (!Self) return false; auto Current = Self->Registry->FindProvider(Self->Selected); return Current && Current->SupportsModelDiscovery(); });
		RefreshModels.OnClicked = FOnClicked::CreateSPLambda(this, [this] { Registry->RefreshProvider(Selected); UpdateDiscoveryStatus(); return FReply::Handled(); });
		Field(Section(LOCTEXT("DiscoveryTitle", "Model catalog")), LOCTEXT("RefreshLabel", "Refresh models"), MakeNativeDesignAction(MoveTemp(RefreshModels)), LOCTEXT("RefreshHint", "Check the endpoint for available models."));
	}
	FReply SaveEndpoint()
	{
		auto* Settings = SettingsService.Get(); const bool Creating = Selected.IsEmpty(); const bool Custom = Settings->FindUserChatProvider(Selected) != nullptr;
		const FString Endpoint = Url->GetText().ToString().TrimStartAndEnd(); FString Error;
		FText EndpointError;
		if (!ValidateProviderEndpoint(Endpoint, !Creating && !Custom, EndpointError)) { SetStatus(LOCTEXT("Failed", "Failed"), EndpointError, ENativeDesignIcon::Warning); return FReply::Handled(); }
		const FString DisplayName = Name ? Name->GetText().ToString().TrimStartAndEnd() : FString();
		if ((Creating || Custom) && DisplayName.IsEmpty()) { SetStatus(LOCTEXT("NoNameShort", "Name required"), LOCTEXT("NoName", "Enter a provider name."), ENativeDesignIcon::Warning); return FReply::Handled(); }
		if (Creating) Selected = Settings->CreateUserChatProvider(DisplayName, Endpoint);
		else if (Custom) Settings->UpdateUserChatProvider(Selected, [&](FUserChatProvider& P) { P.DisplayName = DisplayName; P.BaseUrl = Endpoint; });
		else Settings->SetChatProviderBaseUrlOverride(Selected, Endpoint);
		if (!Persisted()) return FReply::Handled();
		if (Creating || Custom) { Registry->SyncUserProviders(); Rebuild(); }
		else Registry->RefreshProvider(Selected, true); SetStatus(LOCTEXT("SavedShort", "Saved"), LOCTEXT("Saved", "Provider saved. Model refresh requested where supported."), ENativeDesignIcon::Check); return FReply::Handled();
	}
	TStrongObjectPtr<UACPSettings> SettingsService;
	TSharedPtr<FChatModelRegistry> RegistryOwner;
	FChatModelRegistry* Registry = nullptr;
	struct FProviderDraft { FText Name, Url; };
	TMap<FString, FProviderDraft> Drafts;
	FText SecretDraft;
	FString Selected;
	FNativeSettingsWake Wake{*this};
	int32 ModelPage = 0;
	TSharedPtr<SVerticalBox> Body;
	FText StatusDetail; ENativeDesignIcon StatusIcon = ENativeDesignIcon::Info;
	TSharedPtr<STextBlock> Status;
	TSharedPtr<SEditableTextBox> Name, Url, Key, ModelId, ModelName;
	FDelegateHandle Handle;
};
TSharedRef<SWidget> BuildNativeChatProviderSettings() { return SNew(SNativeProviderSettings); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeChatProviderSettingsForTest(UACPSettings* Settings, TSharedRef<FChatModelRegistry> Registry, FString ProviderId)
{ return SNew(SNativeProviderSettings).Settings(Settings).Registry(Registry).InitialProvider(MoveTemp(ProviderId)); }
#endif
}
#undef LOCTEXT_NAMESPACE
