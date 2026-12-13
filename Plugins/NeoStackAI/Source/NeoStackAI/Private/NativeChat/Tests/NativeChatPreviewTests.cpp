// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatOptions.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Layout/WidgetPath.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatOptionsTest, "NeoStack.NativeChat.AgentOptions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatOptionsTest::RunTest(const FString&)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	const FString Json = TEXT(R"json([
 {"id":"choose_model","category":"model","type":"select","name":"Model","currentValue":"opus","options":[{"name":"Anthropic","group":"anthropic","options":[{"value":"opus","name":"Opus","description":"Full model"},{"value":"sonnet","name":"Sonnet"}]}]},
 {"id":"effort","category":"thought_level","type":"select","name":"Effort","currentValue":"high","options":[{"value":"low","name":"Low"},{"value":"high","name":"High"}]},
 {"id":"fast-mode","type":"boolean","name":"Fast mode","currentValue":true},
 {"id":"custom-setting","type":"select","name":"Custom setting","currentValue":"other","options":[{"value":"custom","name":"Custom"}]},
 {"id":"mode","category":"mode","type":"select","name":"Mode","currentValue":"plan","options":[{"value":"plan","name":"Plan"}]},
 {"id":"bad-bool","type":"boolean","currentValue":"true"},
 {"id":"unknown-type","type":"password","currentValue":"ignored"}
])json");
	TestTrue(TEXT("Config fixture parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Values));
	const auto Options = NeoStackNativeChat::ParseConfigOptions(Values);
	TestEqual(TEXT("All supported agent options survive; malformed values do not"), Options.Num(), 5);
	if (Options.Num() != 5) return false;
	TestTrue(TEXT("Model category works with an agent-specific id"), Options[0].IsModel());
	TestEqual(TEXT("Grouped model choices retained"), Options[0].Choices.Num(), 2);
	TestEqual(TEXT("Model group label retained"), Options[0].Choices[0].Group, FString(TEXT("Anthropic")));
	TestEqual(TEXT("Human-readable current model"), Options[0].CurrentLabel(), FString(TEXT("Opus")));
	TestTrue(TEXT("Reasoning option discovered"), Options[1].IsReasoning());
	TestTrue(TEXT("Fast mode is a boolean, not a string select"), Options[2].bBoolean);
	TestEqual(TEXT("Boolean checked state retained"), Options[2].CurrentLabel(), FString(TEXT("On")));
	TestEqual(TEXT("Unknown selected value remains visible instead of selecting an alternative"), Options[3].CurrentLabel(), FString(TEXT("other")));
	TestTrue(TEXT("Mode option discovered"), Options[4].IsMode());
	FString Error;
	TestFalse(TEXT("A stale menu cannot change a missing session"), NeoStackNativeChat::ApplyAgentOption(TEXT("missing-native-test-session"), TEXT("agent"), TEXT("mode"), TEXT("plan"), Error));
	return true;
}

static TSharedPtr<SWidget> FindMessageText(const TSharedRef<SWidget>& Widget)
{
	if (Widget->GetTypeAsString() == TEXT("SNativeMessageText")) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindMessageText(Children->GetChildAt(Index))) return Found;
	return nullptr;
}

// Constructed rows may be partially clipped. Probe real hit-test paths rather
// than assuming a row's top-left coordinate is inside the transcript viewport.
static bool FindVisibleMessagePath(const TSharedRef<SWidget>& Widget,const TSharedRef<SWindow>& Window,FWidgetPath& OutPath,FVector2D& OutPosition)
{
	if (Widget->GetTypeAsString()==TEXT("SNativeMessageText"))
	{
		const auto& Geometry=Widget->GetCachedGeometry();
		for (const float Fraction : {0.5f,0.25f,0.75f,0.05f,0.95f})
		{
			const FVector2D Position=Geometry.LocalToAbsolute(FVector2D(FMath::Min(16.0f,Geometry.GetLocalSize().X*0.5f),Geometry.GetLocalSize().Y*Fraction));
			FWidgetPath Path=FSlateApplication::Get().LocateWindowUnderMouse(Position,{Window});
			if (Path.IsValid() && Path.ContainsWidget(&Widget.Get())) { OutPath=MoveTemp(Path); OutPosition=Position; return true; }
		}
	}
	FChildren* Children=Widget->GetChildren();
	for (int32 Index=0;Index<Children->Num();++Index)
		if (FindVisibleMessagePath(Children->GetChildAt(Index),Window,OutPath,OutPosition)) return true;
	return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatBoundedTextTest, "NeoStack.NativeChat.BoundedText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatBoundedTextTest::RunTest(const FString&)
{
	FACPChatMessage Message;
	FACPContentBlock Text; Text.Text = TEXT("Hello <script>literal text</script>"); Message.ContentBlocks.Add(Text);
	FACPContentBlock Tool; Tool.Type = EACPContentBlockType::ToolResult; Tool.ToolResultContent = TEXT("Failed to inspect asset"); Tool.bToolSuccess = false;
	FACPToolResultImage Image; Image.Base64Data = TEXT("DO_NOT_RENDER_IMAGE_BYTES"); Tool.ToolResultImages.Add(Image); Message.ContentBlocks.Add(Tool);
	const FString Formatted = NeoStackNativeChat::FormatChatMessage(Message);
	TestTrue(TEXT("Agent markup remains literal"), Formatted.Contains(TEXT("<script>literal text</script>")));
	TestTrue(TEXT("Tool errors remain visible"), Formatted.Contains(TEXT("Tool failed")));
	TestTrue(TEXT("Unsupported images are disclosed"), Formatted.Contains(TEXT("Images available")));
	TestFalse(TEXT("Image payload never enters layout"), Formatted.Contains(Image.Base64Data));
	Message.ContentBlocks[0].Text = FString::ChrN(1000000, TEXT('x'));
	const FString Bounded = NeoStackNativeChat::FormatChatMessage(Message);
	TestTrue(TEXT("Huge output is bounded"), Bounded.Len() < NeoStackNativeChat::MaxPreviewCharacters + 100);
	TestTrue(TEXT("Truncation is explicit"), Bounded.Contains(TEXT("Preview truncated")));
	return true;
}

class FNativeChatWidgetCheck : public IAutomationLatentCommand
{
	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Widget;
	double Started = FPlatformTime::Seconds();
	bool bLeftTail=false,bCheckedTail=false;
	double TailOffset=0,TailWheelTime=0;
	bool bScrolled = false;
	bool bWheeled = false;
	bool bMeasuredWheel = false;
	double WheelOffset = 0;
public:
	FNativeChatWidgetCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InWidget)
		: Test(InTest), Window(InWindow), Widget(InWidget) {}
	virtual bool Update() override
	{
		const double Elapsed = FPlatformTime::Seconds() - Started;
		if (Elapsed > 0.5 && !bLeftTail)
		{
			FWidgetPath Path; FVector2D Position;
			const bool bSettled=NeoStackNativeChat::DistanceToTailForTest(Widget.ToSharedRef())<0.000001
				&& FMath::Abs(NeoStackNativeChat::TailBottomOverflowForTest(Widget.ToSharedRef()))<2.0;
			const bool bHitMessage=bSettled && FindVisibleMessagePath(Widget.ToSharedRef(),Window.ToSharedRef(),Path,Position);
			if (!bHitMessage && Elapsed<3.0) return false;
			Test->TestTrue(TEXT("First upward wheel starts at the settled streaming tail and hits visible message text"),bHitMessage);
			TailOffset=NeoStackNativeChat::ScrollOffsetForTest(Widget.ToSharedRef());
			if (bHitMessage)
			{
				const FPointerEvent Wheel(0,Position,Position,TSet<FKey>(),FKey(),1.0f,FModifierKeysState());
				Test->TestTrue(TEXT("The first upward wheel is handled by the transcript"),FSlateApplication::Get().RouteMouseWheelOrGestureEvent(Path,Wheel).IsEventHandled());
				const double After=NeoStackNativeChat::ScrollOffsetForTest(Widget.ToSharedRef());
				Test->AddInfo(FString::Printf(TEXT("NativeChat: first upward wheel offset %.6f -> %.6f at %.3fs"),TailOffset,After,Elapsed));
				Test->TestTrue(TEXT("The first upward wheel immediately moves above the tail"),After<TailOffset-0.1);
				Test->TestFalse(TEXT("The first upward wheel immediately disables streaming follow"),NeoStackNativeChat::IsFollowingLatestForTest(Widget.ToSharedRef()));
			}
			TailWheelTime=Elapsed; bLeftTail=true;
		}
		if (!bLeftTail) return false;
		if (Elapsed-TailWheelTime > 0.5 && !bCheckedTail)
		{
			Test->AddInfo(FString::Printf(TEXT("NativeChat: first upward wheel retained offset %.6f from tail %.6f"),NeoStackNativeChat::ScrollOffsetForTest(Widget.ToSharedRef()),TailOffset));
			Test->TestFalse(TEXT("Further stream chunks keep follow disabled after the first upward wheel"),NeoStackNativeChat::IsFollowingLatestForTest(Widget.ToSharedRef()));
			Test->TestTrue(TEXT("The first upward wheel from the streaming tail keeps the reader above it"),NeoStackNativeChat::ScrollOffsetForTest(Widget.ToSharedRef())<TailOffset-0.1);
			bCheckedTail=true;
		}
		if (Elapsed-TailWheelTime > 0.8 && !bScrolled)
		{
			NeoStackNativeChat::ScrollToStartForTest(Widget.ToSharedRef()); bScrolled = true;
		}
		if (Elapsed-TailWheelTime > 1.8 && !bWheeled)
		{
			Test->TestTrue(TEXT("Streaming preserves the position at the beginning"), NeoStackNativeChat::ScrollOffsetForTest(Widget.ToSharedRef()) < 0.1);
			const auto Message = FindMessageText(Widget.ToSharedRef());
			Test->TestTrue(TEXT("Messages use borderless document text"), Message.IsValid());
			if (Message)
			{
				const auto Text = StaticCastSharedPtr<SMultiLineEditableText>(Message);
				const FString Before = Text->GetText().ToString();
				Test->TestTrue(TEXT("Message text is read-only"), Text->IsTextReadOnly());
				FSlateApplication::Get().SetKeyboardFocus(Text);
				Test->TestTrue(TEXT("The read-only message receives keyboard focus for selection"), Text->HasKeyboardFocus());
				FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(TEXT('X'), FModifierKeysState(), 0, false));
				Test->TestEqual(TEXT("Typing after focusing a message cannot change it"), Text->GetText().ToString(), Before);
				Text->ClearSelection();
				NeoStackNativeChat::AppendVisibleMessageForTest(Widget.ToSharedRef(),Message.ToSharedRef());
				const FString Updated=Text->GetText().ToString();
				Test->TestTrue(TEXT("A changed model revision updates the actual focused visible Slate text"),Updated.Len()>Before.Len());
				Text->SelectAllText();
				NeoStackNativeChat::AppendVisibleMessageForTest(Widget.ToSharedRef(),Message.ToSharedRef());
				Test->TestEqual(TEXT("Streaming preserves the selected text until selection finishes"),Text->GetText().ToString(),Updated);
				Text->ClearSelection();
				NeoStackNativeChat::RefreshVisibleTextForTest(Widget.ToSharedRef());
				Test->TestTrue(TEXT("Deferred stream text appears after deselection"),Text->GetText().ToString().Len()>Updated.Len());
				const FVector2D Position = Message->GetCachedGeometry().LocalToAbsolute(FVector2D(10, 5));
				// A pointer event needs a hit-tested path with virtual pointer positions.
				// GeneratePathToWidgetUnchecked builds only a navigation path on UE 5.8.
				const FWidgetPath Path = FSlateApplication::Get().LocateWindowUnderMouse(Position, {Window.ToSharedRef()});
				const bool bHitMessage = Path.IsValid() && Path.ContainsWidget(Message.Get());
				Test->TestTrue(TEXT("Pointer path hits the message text"), bHitMessage);
				const FPointerEvent Wheel(0, Position, Position, TSet<FKey>(), FKey(), -1.0f, FModifierKeysState());
				if (bHitMessage) Test->TestTrue(TEXT("Wheel over message text bubbles to transcript without a Slate path assertion"), FSlateApplication::Get().RouteMouseWheelOrGestureEvent(Path, Wheel).IsEventHandled());
			}
			bWheeled = true;
		}
		if (Elapsed-TailWheelTime > 2.8 && !bMeasuredWheel)
		{
			WheelOffset = NeoStackNativeChat::ScrollOffsetForTest(Widget.ToSharedRef());
			Test->TestTrue(TEXT("One wheel notch advances a substantial part of a message"), WheelOffset > 0.5);
			Test->AddInfo(FString::Printf(TEXT("NativeChat: one mouse wheel notch advanced %.3f rows"), WheelOffset));
			bMeasuredWheel = true;
		}
		if (Elapsed-TailWheelTime < 5.8) return false;
		const double FinalOffset = NeoStackNativeChat::ScrollOffsetForTest(Widget.ToSharedRef());
		Test->AddInfo(FString::Printf(TEXT("NativeChat: scroll offset after continued streaming %.3f (wheel position %.3f)"), FinalOffset, WheelOffset));
		Test->TestTrue(TEXT("Streaming does not pull the reader away from the wheel position"), FMath::IsNearlyEqual(FinalOffset, WheelOffset, 0.01));
		Test->TestEqual(TEXT("All ten thousand demo records remain available"), NeoStackNativeChat::MessageCountForTest(Widget.ToSharedRef()), 10000);
		Test->TestTrue(TEXT("Ten thousand available messages retain at most a 200-message document window"),NeoStackNativeChat::RetainedMessagesForTest(Widget.ToSharedRef())<=200);
		const int32 Visible = NeoStackNativeChat::VisibleRowsForTest(Widget.ToSharedRef());
		Test->TestTrue(TEXT("Only visible rows have Slate widgets"), Visible > 0 && Visible < 100);
		Test->AddInfo(FString::Printf(TEXT("NativeChat: 10000 records, %d constructed rows"), Visible));
		TArray<FColor> Pixels; FIntVector Size;
		const bool Captured = FSlateApplication::Get().TakeScreenshot(Widget.ToSharedRef(), Pixels, Size);
		Test->TestTrue(TEXT("Native Slate preview rendered"), Captured && Size.X > 500 && Size.Y > 300);
		if (Captured && Pixels.Num() > 0)
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat/preview.png");
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Preview screenshot saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
		TWeakPtr<SWidget> WeakWidget = Widget;
		Window->SetContent(SNullWidget::NullWidget); Widget.Reset();
		FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); Window.Reset();
		Test->TestFalse(TEXT("Closing preview releases the widget and delegate bindings"), WeakWidget.IsValid());
		return true;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatWidgetTest, "NeoStack.NativeChat.VirtualizedWidget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeChatWidgetTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("A live editor with Slate is required.")); return false; }
	auto Widget = NeoStackNativeChat::CreateDemoForTest();
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("NeoStack Native Chat"))).ClientSize(FVector2D(1200, 820))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeChatWidgetCheck(this, Window, Widget));
	return true;
}
class FNativeChatTailCheck : public IAutomationLatentCommand
{
	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Widget;
	double Started=FPlatformTime::Seconds();
public:
	FNativeChatTailCheck(FAutomationTestBase* InTest,TSharedRef<SWindow> InWindow,TSharedRef<SWidget> InWidget)
		: Test(InTest),Window(InWindow),Widget(InWidget) {}
	virtual bool Update() override
	{
		if (FPlatformTime::Seconds()-Started<6.0) return false;
		const double Remaining=NeoStackNativeChat::DistanceToTailForTest(Widget.ToSharedRef());
		Test->AddInfo(FString::Printf(TEXT("NativeChat: untouched streaming tail distance %.9f"),Remaining));
		Test->TestTrue(TEXT("Untouched streaming remains at the final text pixel after wrapping and block growth"),Remaining<0.000001);
		const double Overflow=NeoStackNativeChat::TailBottomOverflowForTest(Widget.ToSharedRef());
		Test->AddInfo(FString::Printf(TEXT("NativeChat: last row bottom overflow %.3f pixels"),Overflow));
		Test->TestTrue(TEXT("The last block bottom fits the short viewport, including an oversized row"),FMath::Abs(Overflow)<2.0);
		Test->TestTrue(TEXT("The short viewport still renders transcript rows"),NeoStackNativeChat::VisibleRowsForTest(Widget.ToSharedRef())>0);
		Window->SetContent(SNullWidget::NullWidget); Widget.Reset();
		FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); Window.Reset();
		return true;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatTailFollowTest,"NeoStack.NativeChat.TailFollow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeChatTailFollowTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("A live editor with Slate is required.")); return false; }
	auto Widget=NeoStackNativeChat::CreateDemoForTest();
	auto Window=SNew(SWindow).Title(FText::FromString(TEXT("NeoStack Native Chat tail test"))).ClientSize(FVector2D(720,440))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeChatTailCheck(this,Window,Widget));
	return true;
}

class FNativeChatHistoryFollowCheck final : public IAutomationLatentCommand
{
public:
	FNativeChatHistoryFollowCheck(FAutomationTestBase* InTest,TSharedRef<SWindow> InWindow,TSharedRef<SWidget> InWidget)
		: Test(InTest),Window(InWindow),Widget(InWidget) {}
	virtual bool Update() override
	{
		const double Now=FPlatformTime::Seconds();
		if (Now-LastStep<0.5) return false;
		LastStep=Now;
		if (Step==0)
		{
			// The first two prepends still contain the real tail. The third evicts
			// it from the 200-message window, as actual history navigation does.
			for (int32 Index=0;Index<3;++Index) NeoStackNativeChat::PageOlderForTest(Widget.ToSharedRef());
			NeoStackNativeChat::ScrollToStartForTest(Widget.ToSharedRef());
		}
		else if (Step==1)
		{
			WindowStart=NeoStackNativeChat::WindowStartForTest(Widget.ToSharedRef());
			Test->TestTrue(TEXT("The retained history window ends before the true conversation tail"),
				WindowStart+NeoStackNativeChat::RetainedMessagesForTest(Widget.ToSharedRef())<NeoStackNativeChat::MessageCountForTest(Widget.ToSharedRef()));
			FWidgetPath Path; FVector2D Position;
			const bool bHitMessage=FindVisibleMessagePath(Widget.ToSharedRef(),Window.ToSharedRef(),Path,Position);
			Test->TestTrue(TEXT("History-bottom wheel input targets visible message text"),bHitMessage);
			if (bHitMessage)
			{
				const FPointerEvent Wheel(0,Position,Position,TSet<FKey>(),FKey(),-1000.0f,FModifierKeysState());
				Test->TestTrue(TEXT("History-bottom wheel input is handled by the real transcript"),FSlateApplication::Get().RouteMouseWheelOrGestureEvent(Path,Wheel).IsEventHandled());
			}
		}
		else if (Step==2)
		{
			Test->TestTrue(TEXT("The reader actually reaches the historical window's bottom"),NeoStackNativeChat::DistanceToTailForTest(Widget.ToSharedRef())<0.000001);
			Test->TestFalse(TEXT("Reaching a historical window's bottom does not enable live follow"),NeoStackNativeChat::IsFollowingLatestForTest(Widget.ToSharedRef()));
			ScrollOffset=NeoStackNativeChat::ScrollOffsetForTest(Widget.ToSharedRef());
			NeoStackNativeChat::AppendDemoMessageForTest(Widget.ToSharedRef());
		}
		else if (Step==3)
		{
			Test->TestEqual(TEXT("A new canonical message arrives during history reading"),NeoStackNativeChat::MessageCountForTest(Widget.ToSharedRef()),10001);
			Test->TestEqual(TEXT("A new message does not replace the historical window"),NeoStackNativeChat::WindowStartForTest(Widget.ToSharedRef()),WindowStart);
			Test->TestTrue(TEXT("A new message preserves the reader's historical scroll position"),FMath::IsNearlyEqual(NeoStackNativeChat::ScrollOffsetForTest(Widget.ToSharedRef()),ScrollOffset,0.01));
			Test->TestFalse(TEXT("Further streaming leaves history follow disabled"),NeoStackNativeChat::IsFollowingLatestForTest(Widget.ToSharedRef()));
			NeoStackNativeChat::JumpLatestForTest(Widget.ToSharedRef());
		}
		else
		{
			Test->TestTrue(TEXT("Explicit Jump to latest resumes follow"),NeoStackNativeChat::IsFollowingLatestForTest(Widget.ToSharedRef()));
			Test->TestEqual(TEXT("Jump to latest loads the new canonical tail"),NeoStackNativeChat::WindowStartForTest(Widget.ToSharedRef())+NeoStackNativeChat::RetainedMessagesForTest(Widget.ToSharedRef()),10001);
			Test->TestTrue(TEXT("Jump to latest reaches its final visible pixel"),NeoStackNativeChat::DistanceToTailForTest(Widget.ToSharedRef())<0.000001);
			Window->SetContent(SNullWidget::NullWidget); Widget.Reset();
			FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); Window.Reset();
			return true;
		}
		++Step;
		return false;
	}
private:
	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Widget;
	int32 Step=0,WindowStart=0;
	double LastStep=FPlatformTime::Seconds(),ScrollOffset=0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatHistoryFollowTest,"NeoStack.NativeChat.HistoryWindowFollow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeChatHistoryFollowTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("A live editor with Slate is required.")); return false; }
	auto Widget=NeoStackNativeChat::CreateDemoForTest();
	auto Window=SNew(SWindow).Title(FText::FromString(TEXT("NeoStack Native Chat history follow test"))).ClientSize(FVector2D(1200,820))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeChatHistoryFollowCheck(this,Window,Widget));
	return true;
}

static TSharedPtr<SMultiLineEditableText> FindLastMessageText(const TSharedRef<SWidget>& Widget)
{
	if (Widget->GetTypeAsString()==TEXT("SNativeMessageText")) return StaticCastSharedRef<SMultiLineEditableText>(Widget);
	TSharedPtr<SMultiLineEditableText> Result;
	FChildren* Children=Widget->GetChildren();
	for (int32 Index=0;Index<Children->Num();++Index)
		if (auto Found=FindLastMessageText(Children->GetChildAt(Index))) Result=Found;
	return Result;
}

class FNativeChatWakeCheck final : public IAutomationLatentCommand
{
public:
	FNativeChatWakeCheck(FAutomationTestBase* InTest,TSharedRef<SWindow> InWindow,TSharedRef<SWidget> InWidget)
		: Test(InTest),Window(InWindow),Widget(InWidget)
	{
		Sleep=IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.AllowSlateToSleep"));
		SleepBuffer=IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.SleepBufferPostInput"));
		if (Sleep) { SavedSleep=Sleep->GetInt(); SleepPriority=static_cast<EConsoleVariableFlags>(Sleep->GetFlags()&ECVF_SetByMask); Sleep->Set(1,SleepPriority); }
		if (SleepBuffer) { SavedSleepBuffer=SleepBuffer->GetFloat(); BufferPriority=static_cast<EConsoleVariableFlags>(SleepBuffer->GetFlags()&ECVF_SetByMask); SleepBuffer->Set(0.0f,BufferPriority); }
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
	}
	~FNativeChatWakeCheck() override
	{
		if (Sleep) Sleep->Set(SavedSleep,SleepPriority);
		if (SleepBuffer) SleepBuffer->Set(SavedSleepBuffer,BufferPriority);
	}
	virtual bool Update() override
	{
		const double Elapsed=FPlatformTime::Seconds()-Started;
		if (Step==0)
		{
			// No pointer, keyboard or focus event is generated after construction.
			// Wait for demo streaming, the history future and settling paints to drain.
			if ((Elapsed<0.5 || NeoStackNativeChat::HasUiWakeForTest(Widget.ToSharedRef())) && Elapsed<20.0) return false;
			Test->TestTrue(TEXT("The renderer test enables Slate's idle sleep gate"),Sleep && Sleep->GetInt()==1);
			Test->TestFalse(TEXT("Completed streaming and history work release their wake timer while idle"),NeoStackNativeChat::HasUiWakeForTest(Widget.ToSharedRef()));
			Text=FindLastMessageText(Widget.ToSharedRef());
			if (!Test->TestTrue(TEXT("The sleeping-editor fixture has an actual rendered message"),Text.IsValid())) return Finish();
			Before=Text->GetText().ToString();
			ExecutionsBefore=NeoStackNativeChat::UiWakeExecutionsForTest(Widget.ToSharedRef());
			const uint64 RegistrationsBefore=NeoStackNativeChat::UiWakeRegistrationsForTest(Widget.ToSharedRef());
			// These source changes share the same dirty-message queue as incoming
			// session notifications; no direct text refresh or Slate Tick is called.
			for (int32 Index=0;Index<3;++Index) NeoStackNativeChat::NotifyDemoTextForTest(Widget.ToSharedRef());
			Test->TestTrue(TEXT("Incoming content registers a Slate wake without user input"),NeoStackNativeChat::HasUiWakeForTest(Widget.ToSharedRef()));
			Test->TestEqual(TEXT("A burst of incoming changes coalesces into one wake timer"),NeoStackNativeChat::UiWakeRegistrationsForTest(Widget.ToSharedRef()),RegistrationsBefore+1);
			NotifiedAt=Elapsed; ++Step; return false;
		}
		if (Elapsed-NotifiedAt<0.5 || (NeoStackNativeChat::HasUiWakeForTest(Widget.ToSharedRef()) && Elapsed-NotifiedAt<3.0)) return false;
		Test->TestTrue(TEXT("The registered wake callback actually executes under Slate sleep"),NeoStackNativeChat::UiWakeExecutionsForTest(Widget.ToSharedRef())>ExecutionsBefore);
		Test->TestTrue(TEXT("Queued content reaches the real Slate text without any input event"),Text->GetText().ToString().Len()>Before.Len());
		Test->TestFalse(TEXT("The coalesced update returns to idle instead of permanently polling"),NeoStackNativeChat::HasUiWakeForTest(Widget.ToSharedRef()));
		NeoStackNativeChat::NotifyDemoTextForTest(Widget.ToSharedRef());
		Test->TestTrue(TEXT("A later event can wake the widget again"),NeoStackNativeChat::HasUiWakeForTest(Widget.ToSharedRef()));
		NeoStackNativeChat::ShutdownForTest(Widget.ToSharedRef());
		Test->TestFalse(TEXT("Shutdown unregisters a pending wake immediately"),NeoStackNativeChat::HasUiWakeForTest(Widget.ToSharedRef()));
		return Finish();
	}
private:
	bool Finish()
	{
		Text.Reset(); Window->SetContent(SNullWidget::NullWidget); Widget.Reset();
		FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); Window.Reset();
		return true;
	}
	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Widget;
	TSharedPtr<SMultiLineEditableText> Text;
	IConsoleVariable* Sleep=nullptr;
	IConsoleVariable* SleepBuffer=nullptr;
	int32 SavedSleep=0,Step=0;
	float SavedSleepBuffer=0;
	EConsoleVariableFlags SleepPriority=ECVF_SetByConstructor,BufferPriority=ECVF_SetByConstructor;
	double Started=FPlatformTime::Seconds(),NotifiedAt=0;
	uint64 ExecutionsBefore=0;
	FString Before;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatWakeTest,"NeoStack.NativeChat.EventOwnedWake",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeChatWakeTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("A live editor with Slate is required.")); return false; }
	auto Widget=NeoStackNativeChat::CreateDemoForTest();
	auto Window=SNew(SWindow).Title(FText::FromString(TEXT("NeoStack Native Chat sleeping-editor test"))).ClientSize(FVector2D(1200,820))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeChatWakeCheck(this,Window,Widget));
	return true;
}

#endif
