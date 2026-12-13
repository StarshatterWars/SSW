// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatWorkspace.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "CoreGlobals.h"
#include "Misc/ConfigCacheIni.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStackNativeWorkspace"
namespace NeoStackNativeChat
{
class SNativeChatWorkspace final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeChatWorkspace) {} SLATE_END_ARGS()
	void Construct(const FArguments&, FNativeWorkspaceFactories InFactories)
	{
		Factories = MoveTemp(InFactories);
		const TWeakPtr<SNativeChatWorkspace> Weak = SharedThis(this);
		ReadVisibility();
		const auto& Style = FNativeChatStyle::Get();
		Chat = Factories.Chat(true);
		check(Chat.Widget);
		ChildSlot
		[SNew(SBorder).BorderImage(&Style.Panel).Padding(0)
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[SNew(SBorder).BorderImage(&Style.Sidebar).Padding(FMargin(6, 3))
		[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()[SurfaceButton(ENativeWorkspaceSurface::Chat, LOCTEXT("Chat", "Chat"))]
		+ SHorizontalBox::Slot().AutoWidth()[SurfaceButton(ENativeWorkspaceSurface::Studio, LOCTEXT("Studio", "Studio"))]
		+ SHorizontalBox::Slot().AutoWidth()[SurfaceButton(ENativeWorkspaceSurface::Terminal, LOCTEXT("Terminal", "Terminal"))]
		+ SHorizontalBox::Slot().FillWidth(1)[SNullWidget::NullWidget]
		+ SHorizontalBox::Slot().AutoWidth()
		[SNew(SButton).Tag("NativeWorkspace.Split").ButtonStyle(&Style.QuietButton)
			.ContentPadding(FMargin(7, 5)).Visibility_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->Active == ENativeWorkspaceSurface::Chat ? EVisibility::Visible : EVisibility::Collapsed; })
			.ToolTipText_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && Self->bSplit ? LOCTEXT("HideSplit", "Hide second chat pane; its draft is kept") : LOCTEXT("ShowSplit", "Show a second chat pane"); })
			.OnClicked_Lambda([Weak] { if (const auto Self = Weak.Pin()) Self->SetSplit(!Self->bSplit); return FReply::Handled(); })
			[SNew(SImage).Image(FAppStyle::GetBrush("Icons.Layout")).DesiredSizeOverride(FVector2D(14,14))]]
		+ SHorizontalBox::Slot().AutoWidth()
		[SNew(SButton).Tag("NativeWorkspace.Settings").ButtonStyle(&Style.QuietButton)
			.ContentPadding(FMargin(7,5)).ToolTipText(LOCTEXT("Settings", "NeoStack settings"))
			.OnClicked_Lambda([Weak] { if (const auto Self = Weak.Pin()) if (!Self->bStopped) { const auto Open = Self->Chat.OpenSettings; Open.ExecuteIfBound(); } return FReply::Handled(); })
			[SNew(SImage).Image(FAppStyle::GetBrush("Icons.Settings")).DesiredSizeOverride(FVector2D(14,14))]]
		]]
		+ SVerticalBox::Slot().FillHeight(1)
		[SAssignNew(Switcher,SWidgetSwitcher)
		+ SWidgetSwitcher::Slot()
		[SAssignNew(ChatLayout,SSplitter).PhysicalSplitterHandleSize(1).HitDetectionSplitterHandleSize(7)
		+ SSplitter::Slot().Value(1.0f).MinSize(140)[Chat.Widget.ToSharedRef()]]
		+ SWidgetSwitcher::Slot()[SAssignNew(StudioHost,SBox)]
		+ SWidgetSwitcher::Slot()[SAssignNew(TerminalHost,SBox)]]
		]];
		SetPaneActive(Chat, true);
		PreferenceHandle = OnNativeChatPreferencesChanged().AddSP(this, &SNativeChatWorkspace::ReadVisibility);
		GeneralPreferenceHandle = OnNativeGeneralPreferenceChanged().AddSP(this, &SNativeChatWorkspace::GeneralPreferenceChanged);
	}
	~SNativeChatWorkspace() override { Shutdown(); }
	bool SupportsKeyboardFocus() const override { return true; }
	FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event) override
	{
		if (bStopped || Event.IsRepeat() || Event.IsAltDown() || Event.IsShiftDown() || (!Event.IsControlDown() && !Event.IsCommandDown())) return FReply::Unhandled();
		if (Event.GetKey() == EKeys::One) Select(ENativeWorkspaceSurface::Chat);
		else if (Event.GetKey() == EKeys::Two && Available(ENativeWorkspaceSurface::Studio)) Select(ENativeWorkspaceSurface::Studio);
		else if (Event.GetKey() == EKeys::Three && Available(ENativeWorkspaceSurface::Terminal)) Select(ENativeWorkspaceSurface::Terminal);
		else if (Event.GetKey() == EKeys::Comma) Chat.OpenSettings.ExecuteIfBound();
		else return FReply::Unhandled();
		return FReply::Handled();
	}
	void Tick(const FGeometry& Geometry, double Now, float Delta) override
	{
		SCompoundWidget::Tick(Geometry, Now, Delta);
		// Retain the panes/widgets when changing orientation; no draft or scroll rebuild.
		const EOrientation Orientation = Geometry.GetLocalSize().X < 760 ? Orient_Vertical : Orient_Horizontal;
		if (ChatLayout && ChatLayout->GetOrientation() != Orientation) ChatLayout->SetOrientation(Orientation);
	}
	void Select(ENativeWorkspaceSurface Surface)
	{
		if (!Available(Surface) || Surface == Active) return;
		const auto KeepAlive = SharedThis(this);
		const uint64 Epoch = ++SelectionEpoch;
		const auto HasFocus = [](const FNativeWorkspacePane& Pane) { return Pane.Widget && (Pane.Widget->HasKeyboardFocus() || Pane.Widget->HasFocusedDescendants()); };
		if (FSlateApplication::IsInitialized() && (HasFocus(PaneFor(Active)) || (Active == ENativeWorkspaceSurface::Chat && bSplit && HasFocus(SecondChat))))
			Focused[static_cast<int32>(Active)] = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (Surface == ENativeWorkspaceSurface::Studio && !Studio.Widget)
		{
			const auto Build = Factories.Studio; auto Created = Build ? Build() : FNativeWorkspacePane();
			if (bStopped || Epoch != SelectionEpoch || !Available(Surface))
			{ SetPaneActive(Created, false); Created.Shutdown.ExecuteIfBound(); return; }
			Studio = MoveTemp(Created); if (Studio.Widget) StudioHost->SetContent(Studio.Widget.ToSharedRef());
		}
		if (Surface == ENativeWorkspaceSurface::Terminal && !Terminal.Widget)
		{
			const auto Build = Factories.Terminal; auto Created = Build ? Build() : FNativeWorkspacePane();
			if (bStopped || Epoch != SelectionEpoch || !Available(Surface))
			{ SetPaneActive(Created, false); Created.Shutdown.ExecuteIfBound(); return; }
			Terminal = MoveTemp(Created); if (Terminal.Widget) TerminalHost->SetContent(Terminal.Widget.ToSharedRef());
		}
		if (Surface == ENativeWorkspaceSurface::Studio && !Studio.Widget) return;
		if (Surface == ENativeWorkspaceSurface::Terminal && !Terminal.Widget) return;
		Active = Surface;
		Switcher->SetActiveWidgetIndex(static_cast<int32>(Surface));
		SetPaneActive(Chat, Surface == ENativeWorkspaceSurface::Chat);
		if (bStopped || Epoch != SelectionEpoch) return;
		SetPaneActive(SecondChat, Surface == ENativeWorkspaceSurface::Chat && bSplit);
		if (bStopped || Epoch != SelectionEpoch) return;
		SetPaneActive(Studio, Surface == ENativeWorkspaceSurface::Studio);
		if (bStopped || Epoch != SelectionEpoch) return;
		SetPaneActive(Terminal, Surface == ENativeWorkspaceSurface::Terminal);
		if (bStopped || Epoch != SelectionEpoch) return;
		if (FSlateApplication::IsInitialized())
		{
			if (const auto Previous = Focused[static_cast<int32>(Surface)].Pin())
			{
				if (Previous->GetVisibility().IsVisible() && FSlateApplication::Get().FindWidgetWindow(Previous.ToSharedRef()))
				{ FSlateApplication::Get().SetKeyboardFocus(Previous, EFocusCause::SetDirectly); return; }
			}
			if (PaneFor(Surface).Focus.IsBound()) PaneFor(Surface).Focus.Execute();
			else FSlateApplication::Get().SetKeyboardFocus(SharedThis(this), EFocusCause::SetDirectly);
		}
	}
	void SetSplit(bool bShow)
	{
		if (bStopped || bSplit == bShow) return;
		if (bShow)
		{
			if (!SecondChat.Widget) SecondChat = Factories.Chat(false);
			if (!SecondChat.Widget) return;
			ChatLayout->SlotAt(0).SetSizeValue(0.5f);
			ChatLayout->AddSlot().Value(0.5f).MinSize(140)[SecondChat.Widget.ToSharedRef()];
		}
		else
		{
			const bool bHadFocus = SecondChat.Widget && (SecondChat.Widget->HasKeyboardFocus() || SecondChat.Widget->HasFocusedDescendants());
			ChatLayout->RemoveAt(1);
			ChatLayout->SlotAt(0).SetSizeValue(1.0f);
			if (bHadFocus) Chat.Focus.ExecuteIfBound();
		}
		bSplit = bShow;
		SetPaneActive(SecondChat, bShow && Active == ENativeWorkspaceSurface::Chat);
		// At most two chat views are retained, including a hidden second pane.
		// Hiding the split does not terminate its agent or discard its draft.
	}
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; ++SelectionEpoch;
		OnNativeChatPreferencesChanged().Remove(PreferenceHandle);
		OnNativeGeneralPreferenceChanged().Remove(GeneralPreferenceHandle);
		for (auto* Pane : {&Chat, &SecondChat, &Studio, &Terminal})
		{ SetPaneActive(*Pane, false); Pane->Shutdown.ExecuteIfBound(); }
		Factories = {};
	}
	bool Available(ENativeWorkspaceSurface Surface) const
	{
		return !bStopped && (Surface == ENativeWorkspaceSurface::Chat || (Surface == ENativeWorkspaceSurface::Studio && bShowStudio)
			|| (Surface == ENativeWorkspaceSurface::Terminal && bShowTerminal));
	}
	void ApplyVisibility(const FNativeChatPreferences& Preferences)
	{
		if (bStopped) return;
		bShowStudio = Preferences.bShowStudio; bShowTerminal = Preferences.bShowTerminal;
		if (!Available(Active)) Select(ENativeWorkspaceSurface::Chat);
		Invalidate(EInvalidateWidgetReason::Layout);
	}
	int32 PaneCount() const { return int32(bool(Chat.Widget)) + int32(bool(SecondChat.Widget)) + int32(bool(Studio.Widget)) + int32(bool(Terminal.Widget)); }
	ENativeWorkspaceSurface GetSurface() const { return Active; }
	TSharedPtr<SWidget> GetSurfaceWidget(ENativeWorkspaceSurface Surface) { return PaneFor(Surface).Widget; }
	bool Reveal(const TSharedRef<SWidget>& Widget)
	{
		if (bStopped) return false;
		if (Chat.Widget == Widget || SecondChat.Widget == Widget)
		{
			Select(ENativeWorkspaceSurface::Chat);
			if (SecondChat.Widget == Widget) SetSplit(true);
			return true;
		}
		return false;
	}
private:
	void GeneralPreferenceChanged(ENativePreferenceWrite Preference, bool Value)
	{
		if (bStopped || Preference == ENativePreferenceWrite::AllowAgentIssueReports) return;
		FNativeChatPreferences Next; Next.bShowStudio = bShowStudio; Next.bShowTerminal = bShowTerminal;
		if (Preference == ENativePreferenceWrite::ShowStudio) Next.bShowStudio = Value;
		else if (Preference == ENativePreferenceWrite::ShowTerminal) Next.bShowTerminal = Value;
		else return;
		ApplyVisibility(Next);
	}
	void ReadVisibility()
	{
		if (bStopped) return;
		FNativeChatPreferences Preferences;
#if WITH_DEV_AUTOMATION_TESTS
		if (Factories.PreferencesForTest) { ApplyVisibility(*Factories.PreferencesForTest); return; }
#endif
		// Already loaded UE config only. No filesystem reads or work from a paint.
		if (GConfig)
		{
			GConfig->GetBool(TEXT("NeoStack.NativeChat"), TEXT("ShowStudio"), Preferences.bShowStudio, GEditorPerProjectIni);
			GConfig->GetBool(TEXT("NeoStack.NativeChat"), TEXT("ShowTerminal"), Preferences.bShowTerminal, GEditorPerProjectIni);
		}
		ApplyVisibility(Preferences);
	}
	TSharedRef<SWidget> SurfaceButton(ENativeWorkspaceSurface Surface, FText Label)
	{
		const auto& Style = FNativeChatStyle::Get();
		const TWeakPtr<SNativeChatWorkspace> Weak = SharedThis(this);
		const FName ButtonTag = Surface == ENativeWorkspaceSurface::Chat ? FName("NativeWorkspace.Chat")
			: Surface == ENativeWorkspaceSurface::Studio ? FName("NativeWorkspace.Studio") : FName("NativeWorkspace.Terminal");
		return SNew(SButton).Tag(ButtonTag).IsFocusable(false)
			.ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(9,0))
			.Visibility_Lambda([Weak,Surface] { const auto Self = Weak.Pin(); return Self && Self->Available(Surface) ? EVisibility::Visible : EVisibility::Collapsed; })
			.ToolTipText(FText::Format(LOCTEXT("SurfaceShortcut", "{0} (Ctrl+{1})"), Label, FText::AsNumber(static_cast<int32>(Surface) + 1)))
			.OnClicked_Lambda([Weak,Surface] { if (const auto Self = Weak.Pin()) Self->Select(Surface); return FReply::Handled(); })
			[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0,5)[SNew(STextBlock).Text(Label).Font(Style.LabelFont)
				.ColorAndOpacity_Lambda([Weak,Surface] { const auto Self = Weak.Pin(); return Self && Self->Active == Surface ? FSlateColor(FStyleColors::Foreground) : FSlateColor(FStyleColors::ForegroundHeader); })]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(2)
				[SNew(SImage).Image(FAppStyle::GetBrush("WhiteBrush"))
					.ColorAndOpacity_Lambda([Weak,Surface] { const auto Self = Weak.Pin(); return Self && Self->Active == Surface ? FSlateColor(FStyleColors::Primary) : FSlateColor(FLinearColor::Transparent); })]]];
	}
	static void SetPaneActive(FNativeWorkspacePane& Pane, bool bActive) { if (Pane.Widget && Pane.SetActive) Pane.SetActive(bActive); }
	FNativeWorkspacePane& PaneFor(ENativeWorkspaceSurface Surface) { return Surface == ENativeWorkspaceSurface::Studio ? Studio : Surface == ENativeWorkspaceSurface::Terminal ? Terminal : Chat; }
	FDelegateHandle PreferenceHandle, GeneralPreferenceHandle;
	uint64 SelectionEpoch = 0;
	bool bShowStudio = true, bShowTerminal = true;
	FNativeWorkspaceFactories Factories;
	FNativeWorkspacePane Chat, SecondChat, Studio, Terminal;
	TSharedPtr<SWidgetSwitcher> Switcher;
	TSharedPtr<SSplitter> ChatLayout;
	TSharedPtr<SBox> StudioHost, TerminalHost;
	TWeakPtr<SWidget> Focused[3];
	ENativeWorkspaceSurface Active = ENativeWorkspaceSurface::Chat;
	bool bSplit = false, bStopped = false;
};
TSharedRef<SWidget> BuildNativeChatWorkspace(FNativeWorkspaceFactories Factories) { return SNew(SNativeChatWorkspace,MoveTemp(Factories)); }
void ShutdownNativeChatWorkspace(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatWorkspace>(Widget)->Shutdown(); }
bool IsNativeWorkspaceSurfaceAvailable(const TSharedRef<SWidget>& Widget, ENativeWorkspaceSurface Surface) { return StaticCastSharedRef<SNativeChatWorkspace>(Widget)->Available(Surface); }
bool TrySelectNativeWorkspaceSurface(const TSharedRef<SWidget>& Widget, ENativeWorkspaceSurface Surface) { const auto Workspace = StaticCastSharedRef<SNativeChatWorkspace>(Widget); Workspace->Select(Surface); return Workspace->Available(Surface) && Workspace->GetSurface() == Surface; }
void SelectNativeWorkspaceSurface(const TSharedRef<SWidget>& Widget, ENativeWorkspaceSurface Surface) { StaticCastSharedRef<SNativeChatWorkspace>(Widget)->Select(Surface); }
bool RevealNativeWorkspacePane(const TSharedRef<SWidget>& Workspace, const TSharedRef<SWidget>& Pane) { return StaticCastSharedRef<SNativeChatWorkspace>(Workspace)->Reveal(Pane); }
TSharedPtr<SWidget> NativeWorkspaceSurfaceWidget(const TSharedRef<SWidget>& Workspace, ENativeWorkspaceSurface Surface) { return StaticCastSharedRef<SNativeChatWorkspace>(Workspace)->GetSurfaceWidget(Surface); }
#if WITH_DEV_AUTOMATION_TESTS
void ApplyNativeWorkspacePreferencesForTest(const TSharedRef<SWidget>& Widget, const FNativeChatPreferences& Preferences) { StaticCastSharedRef<SNativeChatWorkspace>(Widget)->ApplyVisibility(Preferences); }
void SetNativeWorkspaceSplitForTest(const TSharedRef<SWidget>& Widget,bool bSplit) { StaticCastSharedRef<SNativeChatWorkspace>(Widget)->SetSplit(bSplit); }
int32 NativeWorkspacePaneCountForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatWorkspace>(Widget)->PaneCount(); }
ENativeWorkspaceSurface NativeWorkspaceSurfaceForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatWorkspace>(Widget)->GetSurface(); }
#endif
}
#undef LOCTEXT_NAMESPACE
