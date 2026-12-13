// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatUsage.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "ACPSessionManager.h"
#include "ACPAgentManager.h"
#include "NativeChat/NativeChatPreview.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include <limits>

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeUsageFormattingTest, "NeoStack.NativeChat.Usage.ReportedValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeUsageFormattingTest::RunTest(const FString&)
{
	FACPUsageData Usage;
	const auto Empty = FormatNativeUsage(Usage, false);
	TestFalse(TEXT("Default snapshot does not claim zero usage or free cost"), Empty.bHasUsage);
	TestFalse(TEXT("Unknown context has no percentage"), Empty.ContextFraction.IsSet());
	Usage.ContextSize = 200000;
	const auto Capacity = FormatNativeUsage(Usage, false);
	TestFalse(TEXT("Known capacity without a positive used field does not invent zero percent"), Capacity.ContextFraction.IsSet());
	TestTrue(TEXT("Available capacity remains inspectable"), Capacity.Detail.ToString().Contains(TEXT("Context capacity")));
	Usage.ContextUsed = 84000; Usage.InputTokens = 1000; Usage.OutputTokens = 500; Usage.CostAmount = 0.125;
	Usage.TurnCostUSD = 0.025; Usage.CacheReadTokens = 400; Usage.CacheCreationTokens = 200; Usage.CachedTokens = 600;
	const auto Known = FormatNativeUsage(Usage, false);
	TestEqual(TEXT("Context uses actual provider capacity"), Known.Label.ToString(), FString(TEXT("Context 42%")));
	TestTrue(TEXT("Reported turn cost is available for ACP"), Known.Detail.ToString().Contains(TEXT("Last prompt cost: $0.0250")));
	TestFalse(TEXT("Combined cache is not counted again with split fields"), Known.Detail.ToString().Contains(TEXT("\nCached:")));
	const auto Gateway = FormatNativeUsage(Usage, true);
	TestFalse(TEXT("Gateway cumulative cost is never mislabeled last prompt cost"), Gateway.Detail.ToString().Contains(TEXT("Last prompt cost")));
	TestTrue(TEXT("Gateway restored accounting boundary is explicit"), Gateway.Detail.ToString().Contains(TEXT("not lifetime totals")));
	Usage.ContextUsed = 250000;
	const auto Overflow = FormatNativeUsage(Usage, false);
	TestEqual(TEXT("Over-capacity report is not silently shown as 100 percent"), Overflow.Label.ToString(), FString(TEXT("Context >100%")));
	Usage.ContextUsed = -1; Usage.ContextSize = -1; Usage.CostAmount = std::numeric_limits<double>::infinity();
	Usage.TurnCostUSD = std::numeric_limits<double>::quiet_NaN(); Usage.InputTokens = MAX_int32; Usage.OutputTokens = MAX_int32;
	const auto Large = FormatNativeUsage(Usage, false);
	TestEqual(TEXT("Summing provider token counts cannot overflow signed 32-bit"), Large.Label.ToString(), FString(TEXT("4.3b tokens")));
	TestFalse(TEXT("Invalid costs and negative context do not become reported values"), Large.ContextFraction.IsSet() || Large.Detail.ToString().Contains(TEXT("cost:")));
	Usage.CostAmount = 1; Usage.CostCurrency = FString::ChrN(100000, TEXT('x'));
	TestTrue(TEXT("Malformed currency cannot grow the usage UI without bound"), FormatNativeUsage(Usage, false).Detail.ToString().Len() < 1200);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeUsageIdentityTest, "NeoStack.NativeChat.Usage.SessionIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeUsageIdentityTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Usage fixture has a real Slate application"), FSlateApplication::IsInitialized())) return false;
	auto Widget = BuildNativeUsageIndicator();
	SetNativeUsageSession(Widget, TEXT("native-usage-fixture-a"));
	FACPUsageData Usage; Usage.ContextUsed = 24000; Usage.ContextSize = 100000;
	TestFalse(TEXT("Another chat cannot change this indicator"), ApplyNativeUsageForTest(Widget, TEXT("native-usage-fixture-b"), Usage));
	TestTrue(TEXT("Selected chat updates its indicator"), ApplyNativeUsageForTest(Widget, TEXT("native-usage-fixture-a"), Usage));
	TestFalse(TEXT("Identical update does not request more layout work"), ApplyNativeUsageForTest(Widget, TEXT("native-usage-fixture-a"), Usage));
	TestEqual(TEXT("Selected usage is visible"), NativeUsageViewForTest(Widget).Label.ToString(), FString(TEXT("Context 24%")));
	FACPSessionManager::Get().OnSessionClosed.Broadcast(TEXT("native-usage-fixture-a"));
	FACPSessionUpdate Late; Late.UpdateType = EACPUpdateType::UsageUpdate; Late.Usage = Usage;
	FACPAgentManager::Get().OnAgentMessage.Broadcast(TEXT("native-usage-fixture-a"), TEXT("fixture"), Late);
	TestFalse(TEXT("Closed session ignores actual late usage delegate"), NativeUsageViewForTest(Widget).bHasUsage);
	TestTrue(TEXT("Closed usage indicator collapses"), Widget->GetVisibility() == EVisibility::Collapsed);
	TestFalse(TEXT("Closed identity cannot accept injected stale update"), ApplyNativeUsageForTest(Widget,TEXT("native-usage-fixture-a"),Usage));
	SetNativeUsageSession(Widget, TEXT("native-usage-fixture-b"));
	TestFalse(TEXT("Switching to an unknown chat clears prior metrics"), NativeUsageViewForTest(Widget).bHasUsage);
	TestFalse(TEXT("Late previous-chat event cannot restore stale metrics"), ApplyNativeUsageForTest(Widget, TEXT("native-usage-fixture-a"), Usage));
	SetNativeUsageSession(Widget, FString());
	TestFalse(TEXT("Empty session does not accept unowned updates"), ApplyNativeUsageForTest(Widget, FString(), Usage));
	SetNativeUsageSession(Widget, TEXT("native-usage-fixture-b"));
	ShutdownNativeUsageIndicator(Widget);
	TestFalse(TEXT("Shutdown cannot accept late usage or restart a wake"), ApplyNativeUsageForTest(Widget, TEXT("native-usage-fixture-b"), Usage));
	return true;
}

namespace
{
TSharedPtr<SWidget> FindUsageWidget(const TSharedRef<SWidget>& Widget, FName Tag, const FString& Type = FString())
{
	if ((!Tag.IsNone() && Widget->GetTag() == Tag) || (!Type.IsEmpty() && Widget->GetTypeAsString() == Type)) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index=0; Index<Children->Num(); ++Index)
		if (auto Found=FindUsageWidget(Children->GetChildAt(Index),Tag,Type)) return Found;
	return nullptr;
}
class FNativeUsageNarrowCheck : public IAutomationLatentCommand
{
public:
	FNativeUsageNarrowCheck(FAutomationTestBase* InTest,TSharedRef<SWindow> InWindow,TSharedRef<SWidget> InWidget)
		: Test(InTest),Window(InWindow),Widget(InWidget)
	{
		Scale=Window->GetDPIScaleFactor()*FSlateApplication::Get().GetApplicationScale();
		Window->Resize(FVector2D(320,640)*Scale);
	}
	bool Update() override
	{
		if (FPlatformTime::Seconds()-Changed<0.4) return false;
		const FVector2D Actual=Widget->GetCachedGeometry().GetLocalSize();
		const FVector2D Target(320,640);
		if (!Actual.Equals(Target,4.0) && FPlatformTime::Seconds()-Changed<2.0)
		{
			if (!bAdjusted && Actual.X>0 && Actual.Y>0)
			{
				Window->Resize(Window->GetClientSizeInScreen()+(Target-Actual)*Scale);
				bAdjusted=true;
			}
			return false;
		}
		if (!bActivated)
		{
			const auto Found=FindUsageWidget(Widget,NAME_None,TEXT("SNativeComposerText"));
			if (!Test->TestTrue(TEXT("Narrow fixture composer exists"),Found.IsValid())) return Finish();
			Composer=StaticCastSharedPtr<SMultiLineEditableText>(Found);
			Composer->SetText(FText::FromString(TEXT("Narrow unsent draft")));
			SetUsageFixtureForTest(Widget,TEXT("native-usage-narrow-fixture"));
			bActivated=true; Changed=FPlatformTime::Seconds(); return false;
		}
		const auto Usage=FindUsageWidget(Widget,TEXT("NativeChat.Usage"));
		Test->TestTrue(TEXT("Usage fixture reaches logical 320x640 geometry"),Actual.Equals(Target,4.0));
		const auto Options=FindUsageWidget(Widget,TEXT("NativeChat.Options"));
		const auto Send=FindUsageWidget(Widget,TEXT("NativeChat.Send"));
		if (Test->TestTrue(TEXT("Occupied usage, options and send rendered"),Usage.IsValid() && Options.IsValid() && Send.IsValid()))
		{
			const auto Indicator=FindUsageWidget(Widget,NAME_None,TEXT("SNativeUsageIndicator"));
			Test->TestTrue(TEXT("Fixture occupies usage slot"),Indicator && Indicator->GetVisibility()==EVisibility::Visible);
			const auto& Bounds=Widget->GetCachedGeometry();
			for (const auto& Control : {Usage,Options,Send})
			{
				const auto& Geometry=Control->GetCachedGeometry();
				const FVector2D Start=Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition());
				const FVector2D End=Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition()+Geometry.GetAbsoluteSize());
				Test->TestTrue(TEXT("Composer control fits 320px panel"),Start.X>=-1 && End.X<=Bounds.GetLocalSize().X+1 && Geometry.GetLocalSize().X>0);
			}
			Test->TestTrue(TEXT("Options finish before usage"),Options->GetCachedGeometry().GetAbsolutePosition().X+Options->GetCachedGeometry().GetAbsoluteSize().X<=Usage->GetCachedGeometry().GetAbsolutePosition().X+1);
			Test->TestTrue(TEXT("Usage finishes before send"),Usage->GetCachedGeometry().GetAbsolutePosition().X+Usage->GetCachedGeometry().GetAbsoluteSize().X<=Send->GetCachedGeometry().GetAbsolutePosition().X+1);
		}
		Test->TestEqual(TEXT("Occupied usage keeps draft intact"),Composer->GetText().ToString(),FString(TEXT("Narrow unsent draft")));
		const auto SourceControl=FindUsageWidget(Widget,TEXT("NativeChat.SourceControl"));
		const auto NewChat=FindUsageWidget(Widget,TEXT("NativeChat.NewChat"));
		const auto Title=FindUsageWidget(Widget,TEXT("NativeChat.Title"));
		if (Test->TestTrue(TEXT("Narrow header retains source control, new chat and title"),SourceControl && NewChat && Title))
		{
			const auto& Bounds=Widget->GetCachedGeometry();
			for (const auto& Control : {SourceControl,NewChat,Title})
			{
				const auto& Geometry=Control->GetCachedGeometry();
				const auto Start=Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition());
				const auto End=Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition()+Geometry.GetAbsoluteSize());
				Test->TestTrue(TEXT("Header control fits actual 320px chat"),Start.X>=-1 && End.X<=Bounds.GetLocalSize().X+1 && Geometry.GetLocalSize().X>0);
			}
			Test->TestTrue(TEXT("Source control uses compact narrow presentation"),SourceControl->GetCachedGeometry().GetLocalSize().X<65);
			Test->TestTrue(TEXT("Source control does not overlap new chat"),SourceControl->GetCachedGeometry().GetAbsolutePosition().X+SourceControl->GetCachedGeometry().GetAbsoluteSize().X<=NewChat->GetCachedGeometry().GetAbsolutePosition().X+1);
		}
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Capture occupied 320px usage layout"),FSlateApplication::Get().TakeScreenshot(Widget,Pixels,Size)) && Size.X>0 && Size.Y>0 && !Pixels.IsEmpty())
		{
			const FString Path=FPaths::ProjectSavedDir()/TEXT("NativeChat/usage-narrow320.png");
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
			Test->TestTrue(TEXT("Save occupied usage screenshot"),FImageUtils::SaveImageByExtension(*Path,FImageView(Pixels.GetData(),Size.X,Size.Y)));
		}
		return Finish();
	}
private:
	bool Finish() { ShutdownForTest(Widget); Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window); return true; }
	FAutomationTestBase* Test; TSharedRef<SWindow> Window; TSharedRef<SWidget> Widget;
	TSharedPtr<SMultiLineEditableText> Composer;
	bool bActivated=false,bAdjusted=false; float Scale=1; double Changed=FPlatformTime::Seconds();
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeUsageNarrowTest,"NeoStack.NativeChat.Usage.NarrowRendering",EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeUsageNarrowTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	auto Widget=CreateSelectionFollowForTest();
	auto Window=SNew(SWindow).Title(FText::FromString(TEXT("Native usage narrow test"))).ClientSize(FVector2D(320,640)).MinWidth(240).MinHeight(240)[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeUsageNarrowCheck(this,Window,Widget));
	return true;
}
}
#endif
