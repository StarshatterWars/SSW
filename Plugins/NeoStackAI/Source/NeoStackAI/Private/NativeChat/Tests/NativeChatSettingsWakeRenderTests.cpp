// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "HAL/IConsoleManager.h"

namespace
{
class SSettingsWakeFixture : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSettingsWakeFixture) {} SLATE_END_ARGS()
	void Construct(const FArguments&) { ChildSlot[SAssignNew(Text, STextBlock).Text(FText::FromString(TEXT("Before")))]; }
	void ReceiveResult() { Text->SetText(FText::FromString(TEXT("Account and catalog result received while the editor was idle"))); Wake.Request(); Wake.Request(); }
	NeoStackNativeChat::FNativeSettingsWake Wake{*this};
	TSharedPtr<STextBlock> Text;
};

class FSettingsWakeCheck : public IAutomationLatentCommand
{
public:
	FSettingsWakeCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SSettingsWakeFixture> InWidget)
		: Test(InTest), Window(InWindow), Widget(InWidget)
	{
		Sleep=IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.AllowSlateToSleep"));
		if (Sleep) { Saved=Sleep->GetInt(); Priority=static_cast<EConsoleVariableFlags>(Sleep->GetFlags()&ECVF_SetByMask); Sleep->Set(1, Priority); }
		Buffer=IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.SleepBufferPostInput"));
		if (Buffer) { SavedBuffer=Buffer->GetFloat(); BufferPriority=static_cast<EConsoleVariableFlags>(Buffer->GetFlags()&ECVF_SetByMask); Buffer->Set(0.0f, BufferPriority); }
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
	}
	~FSettingsWakeCheck() { if (Sleep) Sleep->Set(Saved, Priority); if (Buffer) Buffer->Set(SavedBuffer, BufferPriority); }
	bool Update() override
	{
		const double Now=FPlatformTime::Seconds();
		if (Now-Changed<0.5) return false;
		if (!bUpdated)
		{
			Before=Widget->Text->GetDesiredSize().X;
			Widget->ReceiveResult();
			Test->TestTrue(TEXT("An asynchronous settings result owns a wake"), Widget->Wake.IsPending());
			bUpdated=true; Changed=Now; return false;
		}
		Test->TestFalse(TEXT("Settings wake stops after its settling passes"), Widget->Wake.IsPending());
		Test->TestTrue(TEXT("The new settings result reached Slate layout without input"), Widget->Text->GetDesiredSize().X>Before);
		Widget->ReceiveResult();
		Window->SetContent(SNullWidget::NullWidget); Widget.Reset();
		FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
		return true;
	}
private:
	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SSettingsWakeFixture> Widget;
	IConsoleVariable* Sleep=nullptr;
	IConsoleVariable* Buffer=nullptr;
	EConsoleVariableFlags Priority=ECVF_SetByConstructor;
	EConsoleVariableFlags BufferPriority=ECVF_SetByConstructor;
	int32 Saved=0;
	float SavedBuffer=0;
	double Changed=FPlatformTime::Seconds();
	float Before=0;
	bool bUpdated=false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSettingsWakeRenderTest, "NeoStack.NativeChat.SettingsIdleRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeSettingsWakeRenderTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Slate is required")); return false; }
	auto Widget=SNew(SSettingsWakeFixture);
	auto Window=SNew(SWindow).Title(FText::FromString(TEXT("Native settings idle test"))).ClientSize(FVector2D(680,100))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FSettingsWakeCheck(this, Window, Widget));
	return true;
}
#endif
