// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatAccountProjects.h"
#include "NativeChat/NativeChatStyle.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "InputCoreTypes.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindProjectWidget(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	const auto Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (auto Found = FindProjectWidget(Children->GetChildAt(I), Tag)) return Found;
	return nullptr;
}
struct FProjectWidgetFixture
{
	TArray<FNativeProjectLinkTransport::FCatalogDone> Reads;
	FNativeProjectLinkTransport::FLinkDone LinkDone;
	int32 Links = 0;
	TSharedPtr<FNativeAccountProjects> Model;
	FProjectWidgetFixture()
	{
		FNativeProjectLinkTransport Transport;
		Transport.ReadContext = [] { return FNativeProjectLinkContext{TEXT("fixture-user"), TEXT("fixture-org"), TEXT("fixture-device"), TEXT("fixture-workspace"), true, false}; };
		Transport.Fetch = [this](FNativeProjectLinkTransport::FCatalogDone Done) { Reads.Add(MoveTemp(Done)); };
		Transport.Link = [this](const FString&, TFunction<bool()> Eligible, FNativeProjectLinkTransport::FLinkDone Done)
		{ if (Eligible()) { ++Links; LinkDone = MoveTemp(Done); } };
		Model = MakeShared<FNativeAccountProjects>(MoveTemp(Transport));
	}
	~FProjectWidgetFixture() { Model->Shutdown(); Reads.Reset(); LinkDone = {}; }
	void Respond(const FString& Current)
	{
		if (Reads.IsEmpty()) return;
		auto Body = MakeShared<FJsonObject>(); TArray<TSharedPtr<FJsonValue>> Projects;
		for (const TCHAR* Id : {TEXT("project-a"), TEXT("project-b")})
		{
			auto Project = MakeShared<FJsonObject>(); Project->SetStringField(TEXT("id"), Id);
			Project->SetStringField(TEXT("name"), FString(Id) + TEXT(" — Lighting and cinematics for a large collaborative Unreal project"));
			Projects.Add(MakeShared<FJsonValueObject>(Project));
		}
		Body->SetArrayField(TEXT("projects"), Projects);
		auto Workspace = MakeShared<FJsonObject>(); Workspace->SetStringField(TEXT("deviceId"), TEXT("fixture-device"));
		Workspace->SetStringField(TEXT("localWorkspaceId"), TEXT("fixture-workspace")); Workspace->SetStringField(TEXT("projectId"), Current);
		Body->SetArrayField(TEXT("workspaces"), {MakeShared<FJsonValueObject>(Workspace)});
		auto Done = MoveTemp(Reads[0]); Reads.RemoveAt(0); Done(true, Body, FString());
	}
};
class FAccountProjectsRenderCheck final : public IAutomationLatentCommand
{
public:
	FAccountProjectsRenderCheck(FAutomationTestBase* InTest, TSharedRef<FProjectWidgetFixture> InFixture,
		TSharedRef<SWidget> InPage, TSharedRef<SBorder> InRoot, TSharedRef<SWindow> InWindow, TWeakPtr<SWidget> InFocus)
		: Test(InTest), Fixture(InFixture), Page(InPage), Root(InRoot), Window(InWindow), SavedFocus(InFocus)
	{ Scale = Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale(); Resize(320); }
	~FAccountProjectsRenderCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Changed < 0.4) return false;
		const auto Size = Root->GetCachedGeometry().GetLocalSize();
		if (!Size.Equals(Target, 4) && Now - Changed < 2)
		{
			if (!bAdjusted && Size.X > 0 && Size.Y > 0)
			{ Window->Resize(Window->GetClientSizeInScreen() + (Target - Size) * Scale); bAdjusted = true; }
			return false;
		}
		Test->TestTrue(TEXT("Account project controls receive the requested logical width"), Size.Equals(Target, 4));
		if (Stage == 0)
		{
			Test->TestTrue(TEXT("First-open performs only one catalog read"), Fixture->Reads.Num() == 1 && Fixture->Links == 0);
			Test->TestTrue(TEXT("Pending read has a finite timeout"), NativeAccountProjectLinkingHasTimerForTest(Page));
			if (auto Apply = Find(TEXT("NativeSettings.ProjectLink.Apply"))) Test->TestFalse(TEXT("Cannot link while loading"), Apply->IsEnabled());
			Fixture->Respond(TEXT("project-a"));
		}
		else if (Stage == 1)
		{
			CheckLayout(true); Capture(TEXT("320"));
			Test->TestFalse(TEXT("Idle page releases its wake and timeout"), NativeAccountProjectLinkingHasTimerForTest(Page));
			if (auto Picker = Find(TEXT("NativeSettings.ProjectLink.Picker")))
			{
				FSlateApplication::Get().SetKeyboardFocus(Picker);
				Key(EKeys::Down);
			}
			Test->TestTrue(TEXT("Closed combo keyboard navigation updates the local draft"), Fixture->Model->GetState().Selection == TEXT("project-b"));
			Test->TestEqual(TEXT("Keyboard selection never submits a cloud mutation"), Fixture->Links, 0);
			Test->TestEqual(TEXT("Current link stays unchanged before explicit Apply"), Fixture->Model->GetState().Catalog.CurrentProjectId, FString(TEXT("project-a")));
		}
		else if (Stage == 2)
		{
			if (auto Apply = Find(TEXT("NativeSettings.ProjectLink.Apply")))
			{
				Test->TestTrue(TEXT("An intentional different selection enables Apply"), Apply->IsEnabled());
				FSlateApplication::Get().SetKeyboardFocus(Apply); Key(EKeys::Enter);
			}
			Test->TestTrue(TEXT("Actual Apply control starts membership read before mutation"), Fixture->Reads.Num() == 1 && Fixture->Links == 0);
			Fixture->Respond(TEXT("project-a"));
			Test->TestEqual(TEXT("Fresh membership sends one guarded fake link"), Fixture->Links, 1);
		}
		else if (Stage == 3)
		{
			CheckLayout(false);
			if (auto Apply = Find(TEXT("NativeSettings.ProjectLink.Apply"))) Test->TestFalse(TEXT("Mutation in progress disables duplicate Apply"), Apply->IsEnabled());
			Test->TestTrue(TEXT("In-flight link is visible and unconfirmed"), Fixture->Model->GetState().Status.ToString().Contains(TEXT("Linking")) && Fixture->Model->GetState().bUnconfirmed);
			if (Fixture->LinkDone) { auto Done = MoveTemp(Fixture->LinkDone); Done(true, FString()); }
			Test->TestTrue(TEXT("Acknowledgement requests readback"), Fixture->Reads.Num() == 1);
			Fixture->Respond(TEXT("project-b"));
		}
		else if (Stage == 4)
		{
			Test->TestTrue(TEXT("Matching readback confirms the displayed project"), Fixture->Model->GetState().bCurrentSnapshot
				&& Fixture->Model->GetState().Catalog.CurrentProjectId == TEXT("project-b"));
			Test->TestFalse(TEXT("Completed flow leaves no active timer"), NativeAccountProjectLinkingHasTimerForTest(Page));
			Resize(1024);
		}
		else
		{
			CheckLayout(false); Capture(TEXT("1024"));
			Fixture->Model->Reload();
			Test->TestTrue(TEXT("Closing fixture has a pending read"), Fixture->Reads.Num() == 1);
			ShutdownNativeAccountProjectLinking(Page);
			Test->TestFalse(TEXT("Closing cancels finite timers immediately"), NativeAccountProjectLinkingHasTimerForTest(Page));
			Fixture->Respond(TEXT("project-a"));
			Test->TestFalse(TEXT("Late callback cannot publish into the closed page"), Fixture->Model->GetState().bHasSnapshot);
			Cleanup(); return true;
		}
		++Stage; Changed = Now; return false;
	}
private:
	TSharedPtr<SWidget> Find(FName Tag) { return FindProjectWidget(Page, Tag); }
	void Key(FKey Code)
	{
		const FKeyEvent Event(Code, FModifierKeysState(), 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(Event); FSlateApplication::Get().ProcessKeyUpEvent(Event);
	}
	void Resize(float Width) { Target = FVector2D(Width, 420); bAdjusted = false; Window->Resize(Target * Scale); }
	void CheckLayout(bool)
	{
		const auto Bounds = Root->GetCachedGeometry();
		for (FName Tag : {FName("NativeSettings.ProjectLink.Current"), FName("NativeSettings.ProjectLink.Picker"),
			FName("NativeSettings.ProjectLink.Apply"), FName("NativeSettings.ProjectLink.Reload"), FName("NativeSettings.ProjectLink.Status")})
		{
			const auto Control = Find(Tag);
			if (!Test->TestTrue(Tag.ToString() + TEXT(" exists"), Control.IsValid())) continue;
			const auto& Geometry = Control->GetCachedGeometry();
			const auto Start = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition());
			const auto End = Bounds.AbsoluteToLocal(Geometry.LocalToAbsolute(Geometry.GetLocalSize()));
			Test->TestTrue(Tag.ToString() + TEXT(" fits the visible panel"), Geometry.GetLocalSize().X > 0 && Geometry.GetLocalSize().Y > 0
				&& Start.X >= 0 && End.X <= Target.X + 1 && End.Y <= Target.Y + 1);
			if (Tag == TEXT("NativeSettings.ProjectLink.Current") || Tag == TEXT("NativeSettings.ProjectLink.Status"))
			{
				const auto Text = StaticCastSharedPtr<STextBlock>(Control);
				const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
				const float LineHeight = Measure->Measure(FText::FromString(TEXT("Line")), Text->GetFont()).Y;
				Test->TestTrue(Tag.ToString() + TEXT(" remains single-line"), Geometry.GetLocalSize().Y <= LineHeight + 3);
				Test->TestTrue(Tag.ToString() + TEXT(" retains full details in tooltip"), Text->GetToolTip().IsValid());
			}
		}
	}
	void Capture(const FString& Suffix)
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Native project linking produces rendered pixels"), FSlateApplication::Get().TakeScreenshot(Root, Pixels, Size)) && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (TEXT("account-projects") + Suffix + TEXT(".png"));
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save isolated project-linking screenshot"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
	}
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		ShutdownNativeAccountProjectLinking(Page);
		Fixture->Reads.Reset(); Fixture->LinkDone = {};
		if (!FSlateApplication::IsInitialized()) return;
		FSlateApplication::Get().DismissAllMenus();
		Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window);
		if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedRef<FProjectWidgetFixture> Fixture;
	TSharedRef<SWidget> Page;
	TSharedRef<SBorder> Root;
	TSharedRef<SWindow> Window;
	TWeakPtr<SWidget> SavedFocus;
	double Changed = FPlatformTime::Seconds();
	FVector2D Target;
	float Scale = 1;
	int32 Stage = 0;
	bool bAdjusted = false, bCleaned = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAccountProjectsRenderingTest, "NeoStack.NativeChat.AccountProjectsRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAccountProjectsRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
	const auto Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	const auto Fixture = MakeShared<FProjectWidgetFixture>();
	const auto Page = BuildNativeAccountProjectLinkingForTest(Fixture->Model.ToSharedRef());
	const auto Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12).VAlign(VAlign_Top)[Page];
	const auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Account project linking test")))
		.ClientSize(FVector2D(320, 420)).MinWidth(240).MinHeight(240)[Root];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FAccountProjectsRenderCheck(this, Fixture, Page, Root, Window, Focus));
	return true;
}
}
#endif
