// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Misc/AutomationTest.h"
#include "NativeChat/NativeChatPreviewWindow.h"
#include "GenericPlatform/GenericWindow.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace NeoStackNativeChat
{
namespace
{
// Exercise exact owned platform windows. Foreground keyboard delivery is a
// separate live check: a mistaken Alt+F4 target must never close the real editor.
class FAuxiliaryCloseCheck final : public IAutomationLatentCommand
{
public:
	explicit FAuxiliaryCloseCheck(FAutomationTestBase* InTest) : Test(InTest) {}
	~FAuxiliaryCloseCheck() { Cleanup(); }

	bool Update() override
	{
		if (!FSlateApplication::IsInitialized())
		{
			Test->AddError(TEXT("Auxiliary close check requires rendered Slate."));
			return true;
		}
		auto& App = FSlateApplication::Get();
		const double Now = FPlatformTime::Seconds();
		if (!Parent)
		{
			Deadline = Now + 12.0;
			PreviousFocus = App.GetKeyboardFocusedWidget();
			ParentContent = SNew(SBorder)[SNew(STextBlock).Text(FText::FromString(TEXT("Isolated native window-close parent")))];
			Parent = SNew(SWindow).Title(FText::FromString(TEXT("Native close fixture")))
				.ClientSize(FVector2D(680, 460))[ParentContent.ToSharedRef()];
			Parent->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride::CreateLambda(
				[this](const TSharedRef<SWindow>&) { ++ParentCloseRequests; }));
			Parent->SetOnWindowClosed(FOnWindowClosed::CreateLambda(
				[this](const TSharedRef<SWindow>&) { bParentClosed = true; }));
			App.AddWindow(Parent.ToSharedRef());
			OpenChild();
			return false;
		}
		if (Now > Deadline)
		{
			Test->AddError(TEXT("Auxiliary close check exceeded its finite 12-second deadline."));
			Cleanup();
			return true;
		}
		if (bAwaitingClose)
		{
			if (!bChildClosed) return false;
			Test->TestEqual(TEXT("Closing an auxiliary window never requests its parent's close"), ParentCloseRequests, 0);
			Test->TestTrue(TEXT("The parent survives the auxiliary close"), !bParentClosed && Parent->IsVisible());
			Test->TestFalse(TEXT("The closed auxiliary is removed from its parent's children"),
				Parent->GetChildWindows().Contains(Child.ToSharedRef()));
			Child->SetOnWindowClosed(FOnWindowClosed());
			Child->SetContent(SNullWidget::NullWidget);
			Child.Reset();
			++Completed;
#if PLATFORM_WINDOWS
			const int32 Expected = 3; // Slate control, exact HWND system close, reopen/system close.
#else
			const int32 Expected = 2; // Platform-independent close and reopen control.
#endif
			if (Completed == Expected)
			{
				Test->TestEqual(TEXT("Every owned close and reopen scenario completed"), Completed, Expected);
				Cleanup();
				return true;
			}
			OpenChild();
			return false;
		}
		if (Now < CloseAfter) return false;
		if (!Test->TestTrue(TEXT("Auxiliary belongs to the isolated fixture parent"),
			Child && Child->GetParentWindow() == Parent && Child->GetNativeWindow().IsValid()))
		{
			Cleanup();
			return true;
		}
		bAwaitingClose = true;
#if PLATFORM_WINDOWS
		if (Completed > 0)
		{
			// WM_SYSCOMMAND/SC_CLOSE follows WindowsApplication's ordinary close
			// path without relying on activation, keyboard focus, or the main HWND.
			const HWND OwnedHandle = static_cast<HWND>(Child->GetNativeWindow()->GetOSWindowHandle());
			if (!Test->TestTrue(TEXT("System close is posted only to the owned child HWND"),
				OwnedHandle && ::PostMessageW(OwnedHandle, WM_SYSCOMMAND, SC_CLOSE, 0) != 0))
			{
				Cleanup();
				return true;
			}
			return false;
		}
#endif
		App.OnWindowClose(Child->GetNativeWindow().ToSharedRef());
		return false;
	}

private:
	void OpenChild()
	{
		bAwaitingClose = false;
		bChildClosed = false;
		Child = SNew(SWindow).Title(FText::FromString(TEXT("Isolated native settings close")))
			.ClientSize(FVector2D(400, 260)).SupportsMaximize(false).SupportsMinimize(false)
			[SNew(STextBlock).Text(FText::FromString(TEXT("Only this auxiliary window will close.")))];
		Child->SetOnWindowClosed(FOnWindowClosed::CreateLambda(
			[this](const TSharedRef<SWindow>&) { bChildClosed = true; }));
		ShowNativePreviewWindow(Child.ToSharedRef(), ParentContent);
		CloseAfter = FPlatformTime::Seconds() + 0.15;
	}
	void Cleanup()
	{
		if (Child)
		{
			Child->SetOnWindowClosed(FOnWindowClosed());
			Child->SetContent(SNullWidget::NullWidget);
			if (!bChildClosed && FSlateApplication::IsInitialized()) Child->RequestDestroyWindow();
			Child.Reset();
		}
		if (Parent)
		{
			Parent->SetOnWindowClosed(FOnWindowClosed());
			Parent->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride());
			Parent->SetContent(SNullWidget::NullWidget);
			if (!bParentClosed && FSlateApplication::IsInitialized()) Parent->RequestDestroyWindow();
			Parent.Reset();
		}
		ParentContent.Reset();
		if (FSlateApplication::IsInitialized())
			if (const auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus, EFocusCause::SetDirectly);
		PreviousFocus.Reset();
	}

	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Parent, Child;
	TSharedPtr<SWidget> ParentContent;
	TWeakPtr<SWidget> PreviousFocus;
	double Deadline = 0, CloseAfter = 0;
	int32 ParentCloseRequests = 0, Completed = 0;
	bool bAwaitingClose = false, bChildClosed = false, bParentClosed = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAuxiliaryCloseTest,
	"NeoStack.NativeChat.WindowClose.AuxiliaryRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAuxiliaryCloseTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FAuxiliaryCloseCheck(this));
	return true;
}
}
#endif
