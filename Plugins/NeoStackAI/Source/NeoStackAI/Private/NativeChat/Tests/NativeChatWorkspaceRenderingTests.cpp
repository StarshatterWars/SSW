// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatWorkspace.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "ImageCore.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindWorkspaceControl(const TSharedRef<SWidget>& Root,FName Tag)
{
	if(!Root->GetVisibility().IsVisible())return nullptr;
	if(Root->GetTag()==Tag)return Root;
	auto* Children=Root->GetChildren();
	for(int32 I=0;I<Children->Num();++I)if(auto Found=FindWorkspaceControl(Children->GetChildAt(I),Tag))return Found;
	return nullptr;
}
struct FWorkspaceRenderPane
{
	TSharedPtr<SEditableTextBox> Draft;
	TSharedPtr<SWidget> Root;
	bool bActive=false;
	int32 Closed=0;
	bool Focused()const{return Draft && (Draft->HasKeyboardFocus() || Draft->HasFocusedDescendants());}
};
class FWorkspaceRenderCheck final : public IAutomationLatentCommand
{
public:
	explicit FWorkspaceRenderCheck(FAutomationTestBase* InTest):Test(InTest)
	{
		PreviousFocus=FSlateApplication::Get().GetKeyboardFocusedWidget();
		FNativeWorkspaceFactories Factories;
		Factories.PreferencesForTest = FNativeChatPreferences();
		Factories.Chat=[this](bool bPrimary){++ChatCount;return MakePane(bPrimary?First:Second,bPrimary?TEXT("Primary chat draft"):TEXT("Independent second draft"));};
		Factories.Studio=[this]{++StudioCount;return MakePane(Studio,TEXT("Studio fixture: no network"));};
		Factories.Terminal=[this]{++TerminalCount;return MakePane(Terminal,TEXT("Terminal fixture: no shell"));};
		Workspace=BuildNativeChatWorkspace(MoveTemp(Factories));
		Window=SNew(SWindow).Title(FText::FromString(TEXT("Native workspace routed controls test"))).ClientSize(FVector2D(1280,640))[Workspace.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());Resize(FVector2D(1280,640));
	}
	~FWorkspaceRenderCheck(){Cleanup();}
	bool Update()override
	{
		if(bFailed)return Stop();
		const double Now=FPlatformTime::Seconds();
		if(Now-Started>25){Test->AddError(FString::Printf(TEXT("Workspace rendering timed out at step %d."),Step));Capture(TEXT("workspace-failure.png"));Cleanup();return true;}
		if(Now-Changed<.2)return false;
		if(Reported!=Step){Reported=Step;Test->AddInfo(FString::Printf(TEXT("Workspace routed rendering step %d"),Step));}
		if(Step==0)
		{
			if(!SizeReady(Now))return false;
			Test->TestEqual(TEXT("Initially only primary chat is constructed"),ChatCount,1);
			Test->TestEqual(TEXT("Studio construction is lazy"),StudioCount,0);Test->TestEqual(TEXT("Terminal construction is lazy"),TerminalCount,0);
			FSlateApplication::Get().SetKeyboardFocus(First.Draft,EFocusCause::SetDirectly);Type(TEXT("alpha"));
			Test->TestEqual(TEXT("Routed characters update primary draft"),First.Draft->GetText().ToString(),FString(TEXT("alpha")));
			if(!Press("NativeWorkspace.Split"))return Stop();Next(Now);return false;
		}
		if(Step==1)
		{
			if(!Test->TestTrue(TEXT("Real split button constructs second pane"),Second.Draft.IsValid()))return Stop();
			FSlateApplication::Get().SetKeyboardFocus(Second.Draft,EFocusCause::SetDirectly);Type(TEXT("beta"));
			Test->TestEqual(TEXT("Second draft receives its own keyboard input"),Second.Draft->GetText().ToString(),FString(TEXT("beta")));
			Test->TestEqual(TEXT("Primary remains independent"),First.Draft->GetText().ToString(),FString(TEXT("alpha")));
			if(!Press("NativeWorkspace.Studio"))return Stop();Next(Now);return false;
		}
		if(Step==2)
		{
			Test->TestEqual(TEXT("Studio constructed on first navigation"),StudioCount,1);
			Test->TestTrue(TEXT("Focus moved to the visible Studio pane"),Studio.Focused() && !First.Focused() && !Second.Focused());
			Test->TestTrue(TEXT("Only Studio has active interest"),Studio.bActive && !First.bActive && !Second.bActive && !Terminal.bActive);
			Type(TEXT("studio"));if(!Press("NativeWorkspace.Terminal"))return Stop();Next(Now);return false;
		}
		if(Step==3)
		{
			Test->TestEqual(TEXT("Terminal constructed on first navigation"),TerminalCount,1);
			Test->TestTrue(TEXT("Focus moved to the visible terminal fixture"),Terminal.Focused() && !Studio.Focused());
			Type(TEXT("terminal"));if(!Press("NativeWorkspace.Chat"))return Stop();Next(Now);return false;
		}
		if(Step==4)
		{
			Test->TestTrue(TEXT("Returning to chat restores the previously focused second draft"),Second.Focused() && !Studio.Focused() && !Terminal.Focused());
			if(!Press("NativeWorkspace.Split"))return Stop();Next(Now);return false;
		}
		if(Step==5)
		{
			Test->TestTrue(TEXT("Hiding a focused split focuses the visible primary pane"),First.Focused() && !Second.Focused());
			Test->TestFalse(TEXT("Hidden second pane loses active interest"),Second.bActive);Test->TestEqual(TEXT("Hidden pane is retained"),Second.Closed,0);
			if(!Press("NativeWorkspace.Split"))return Stop();Next(Now);return false;
		}
		if(Step==6)
		{
			Test->TestEqual(TEXT("Showing split reuses its existing view"),ChatCount,2);
			CheckDrafts();CheckBounds();Capture(TEXT("workspace-1280.png"));Resize(FVector2D(320,640));Next(Now);return false;
		}
		if(Step==7)
		{
			if(!SizeReady(Now))return false;
			CheckDrafts();CheckBounds();
			Test->TestTrue(TEXT("Narrow resize retains a visible focused pane"),First.Focused() || Second.Focused());
			const auto A=First.Root->GetCachedGeometry(),B=Second.Root->GetCachedGeometry();
			Test->TestTrue(TEXT("Narrow split stacks the retained drafts vertically"),B.GetAbsolutePosition().Y>A.GetAbsolutePosition().Y+A.GetAbsoluteSize().Y-2);
			Capture(TEXT("workspace-320.png"));
			if(!Press("NativeWorkspace.Studio"))return Stop();Next(Now);return false;
		}
		if(Step==8)
		{
			Test->TestEqual(TEXT("Revisiting Studio reuses its pane"),StudioCount,1);Test->TestEqual(TEXT("Studio fixture draft retained"),Studio.Draft->GetText().ToString(),FString(TEXT("studio")));
			Test->TestTrue(TEXT("Restored Studio focus belongs to a visible pane"),Studio.Focused() && !First.Focused() && !Second.Focused());
			Test->TestEqual(TEXT("Terminal fixture draft retained without any shell"),Terminal.Draft->GetText().ToString(),FString(TEXT("terminal")));
			Test->TestEqual(TEXT("Retained pane count bounded"),NativeWorkspacePaneCountForTest(Workspace.ToSharedRef()),4);
			FNativeChatPreferences Hidden; Hidden.bShowStudio=false; Hidden.bShowTerminal=false;
			ApplyNativeWorkspacePreferencesForTest(Workspace.ToSharedRef(),Hidden);Next(Now);return false;
		}
		if(Step==9)
		{
			Test->TestEqual(TEXT("Hiding active Studio restores Chat"),NativeWorkspaceSurfaceForTest(Workspace.ToSharedRef()),ENativeWorkspaceSurface::Chat);
			Test->TestTrue(TEXT("Focus returns to retained visible chat"),First.Focused() || Second.Focused());
			Test->TestFalse(TEXT("Hidden Studio tab is absent from the visible control tree"),FindWorkspaceControl(Workspace.ToSharedRef(),"NativeWorkspace.Studio").IsValid());
			Test->TestFalse(TEXT("Hidden Terminal tab is absent from the visible control tree"),FindWorkspaceControl(Workspace.ToSharedRef(),"NativeWorkspace.Terminal").IsValid());
			const FModifierKeysState Control(false,false,true,false,false,false,false,false,false);
			for(const FKey Key:{EKeys::Two,EKeys::Three}) Test->TestFalse(TEXT("Hidden pane shortcut is not intercepted"),
				Workspace->OnPreviewKeyDown(Workspace->GetCachedGeometry(),FKeyEvent(Key,Control,0,false,0,0)).IsEventHandled());
			Test->TestTrue(TEXT("Hidden panes retain work without shutdown"),Studio.Closed==0 && Terminal.Closed==0 && !Studio.bActive && !Terminal.bActive);
			CheckDrafts();Capture(TEXT("workspace-hidden-320.png"));
			ApplyNativeWorkspacePreferencesForTest(Workspace.ToSharedRef(),FNativeChatPreferences());
			Test->TestTrue(TEXT("Restored preferences synchronously admit both optional panes"),
				IsNativeWorkspaceSurfaceAvailable(Workspace.ToSharedRef(),ENativeWorkspaceSurface::Studio)
				&& IsNativeWorkspaceSurfaceAvailable(Workspace.ToSharedRef(),ENativeWorkspaceSurface::Terminal));
			// Visibility is a cached Slate attribute. Return to the normal frame
			// before requiring the restored tab's actual visible geometry/input.
			Next(Now);return false;
		}
		if(Step==10)
		{
			CheckBounds();
			if(!Press("NativeWorkspace.Terminal"))return Stop();Next(Now);return false;
		}
		if(Step==11)
		{
			Test->TestTrue(TEXT("Re-enabled Terminal focuses actual retained output surface"),Terminal.Focused() && Terminal.bActive);
			Test->TestEqual(TEXT("Re-enabled Terminal does not launch another pane"),TerminalCount,1);
			Test->TestEqual(TEXT("Re-enabled Terminal keeps its output/draft"),Terminal.Draft->GetText().ToString(),FString(TEXT("terminal")));
			Capture(TEXT("workspace-restored-320.png"));
			Cleanup();for(const auto* P:{&First,&Second,&Studio,&Terminal}){Test->TestEqual(TEXT("Each pane shut down exactly once"),P->Closed,1);Test->TestFalse(TEXT("Shutdown clears all active interest"),P->bActive);}return true;
		}
		return false;
	}
private:
	FNativeWorkspacePane MakePane(FWorkspaceRenderPane& Probe,const TCHAR* Label)
	{
		FNativeWorkspacePane Pane;
		Pane.Widget=SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)
		[SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)[SNew(STextBlock).Text(FText::FromString(Label)).Font(FNativeChatStyle::Get().LabelFont)]
		+SVerticalBox::Slot().AutoHeight()[SAssignNew(Probe.Draft,SEditableTextBox).SelectAllTextWhenFocused(false).Font(FNativeChatStyle::Get().BodyFont)]];
		Probe.Root=Pane.Widget;
		Pane.SetActive=[&Probe](bool Value){Probe.bActive=Value;};Pane.Shutdown=FSimpleDelegate::CreateLambda([&Probe]{++Probe.Closed;});
		Pane.Focus=FSimpleDelegate::CreateLambda([&Probe]{FSlateApplication::Get().SetKeyboardFocus(Probe.Draft,EFocusCause::SetDirectly);});return Pane;
	}
	bool Press(FName Tag)
	{
		const auto Button=FindWorkspaceControl(Workspace.ToSharedRef(),Tag);if(!Test->TestTrue(TEXT("Real workspace button exists: ")+Tag.ToString(),Button.IsValid()))return false;
		if(Tag==FName("NativeWorkspace.Chat") || Tag==FName("NativeWorkspace.Studio") || Tag==FName("NativeWorkspace.Terminal"))
		{
			// Route the real workspace shortcuts from the currently focused text
			// editor. The navigation tab itself deliberately does not take focus.
			const FKey Key=Tag==FName("NativeWorkspace.Chat")?EKeys::One:Tag==FName("NativeWorkspace.Studio")?EKeys::Two:EKeys::Three;
			const FModifierKeysState Control(false,false,true,false,false,false,false,false,false);
			const bool Handled=FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(Key,Control,0,false,0,0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(Key,Control,0,false,0,0));
			return Test->TestTrue(TEXT("Production workspace shortcut routed from the focused pane"),Handled);
		}
		// Exercise the actual split button delegate without changing the focused
		// draft first, so hiding a focused pane tests the focus recovery branch.
		const FKeyEvent Key(EKeys::Enter,FModifierKeysState(),0,false,0,0);
		const bool Down=Button->OnKeyDown(Button->GetCachedGeometry(),Key).IsEventHandled();
		const bool Up=Button->OnKeyUp(Button->GetCachedGeometry(),Key).IsEventHandled();
		return Test->TestTrue(TEXT("Production button handler consumed activation"),Down && Up);
	}
	void Type(const FString& Text){for(TCHAR C:Text)FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(C,FModifierKeysState(),0,false));}
	void CheckDrafts()
	{
		Test->TestEqual(TEXT("Primary draft survives navigation, split and resize"),First.Draft->GetText().ToString(),FString(TEXT("alpha")));
		Test->TestEqual(TEXT("Second draft survives navigation, split and resize"),Second.Draft->GetText().ToString(),FString(TEXT("beta")));
	}
	void CheckBounds()
	{
		const auto Root=Workspace->GetCachedGeometry();const auto Origin=Root.GetAbsolutePosition(),Size=Root.GetAbsoluteSize();
		TArray<TSharedPtr<SWidget>> Controls{First.Root,Second.Root};
		for(FName Tag:{FName("NativeWorkspace.Chat"),FName("NativeWorkspace.Studio"),FName("NativeWorkspace.Terminal"),FName("NativeWorkspace.Split"),FName("NativeWorkspace.Settings")})Controls.Add(FindWorkspaceControl(Workspace.ToSharedRef(),Tag));
		for(const auto& Control:Controls)
		{
			if(!Test->TestTrue(TEXT("Visible workspace control exists"),Control.IsValid()))continue;
			const auto G=Control->GetCachedGeometry();const FVector2D P=G.GetAbsolutePosition()-Origin,S=G.GetAbsoluteSize();
			Test->TestTrue(TEXT("Visible controls have positive layout and fit within workspace"),S.X>0 && S.Y>0 && P.X>=-2 && P.Y>=-2 && P.X+S.X<=Size.X+2 && P.Y+S.Y<=Size.Y+2);
		}
	}
	void Resize(FVector2D Size){Desired=Size;Adjustments=0;Scale=FSlateApplication::Get().GetApplicationScale()*Window->GetDPIScaleFactor();Window->Resize(Size*Scale);Changed=FPlatformTime::Seconds();}
	bool SizeReady(double Now)
	{
		const auto Actual=Workspace->GetCachedGeometry().GetLocalSize();if(Actual.Equals(Desired,4))return true;
		if(++Adjustments<=3){Window->Resize(FVector2D(Window->GetSizeInScreen())+(Desired-Actual)*Scale);Changed=Now;return false;}
		Test->AddError(TEXT("Workspace window did not settle at the requested logical size."));bFailed=true;return false;
	}
	void Capture(const TCHAR* Name)
	{
		TArray<FColor> Pixels;FIntVector Size;
		if(!Test->TestTrue(TEXT("Capture actual workspace pixels"),FSlateApplication::Get().TakeScreenshot(Workspace.ToSharedRef(),Pixels,Size)) || Pixels.IsEmpty())return;
		const FString Path=FPaths::ProjectSavedDir()/TEXT("NativeChat")/Name;IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
		Test->TestTrue(TEXT("Save routed workspace capture"),FImageUtils::SaveImageByExtension(*Path,FImageView(Pixels.GetData(),Size.X,Size.Y)));
	}
	void Next(double Now){++Step;Changed=Now;}
	bool Stop(){Cleanup();return true;}
	void Cleanup()
	{
		if(bClosed)return;bClosed=true;if(Workspace)ShutdownNativeChatWorkspace(Workspace.ToSharedRef());
		if(Window){Window->SetContent(SNullWidget::NullWidget);Window->RequestDestroyWindow();Window.Reset();}Workspace.Reset();
		if(const auto Focus=PreviousFocus.Pin())if(FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef()))FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	FWorkspaceRenderPane First,Second,Studio,Terminal;
	TSharedPtr<SWidget> Workspace;TSharedPtr<SWindow> Window;TWeakPtr<SWidget> PreviousFocus;
	int32 ChatCount=0,StudioCount=0,TerminalCount=0,Step=0,Reported=INDEX_NONE,Adjustments=0;
	double Started=FPlatformTime::Seconds(),Changed=Started;float Scale=1;FVector2D Desired{1280,640};bool bClosed=false,bFailed=false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWorkspaceRenderingTest,"NeoStack.NativeChat.Workspace.RoutedControlsRendering",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FNativeWorkspaceRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if(!TestTrue(TEXT("Slate initialized"),FSlateApplication::IsInitialized()))return false;
	ADD_LATENT_AUTOMATION_COMMAND(FWorkspaceRenderCheck(this));return true;
}
}
#endif
