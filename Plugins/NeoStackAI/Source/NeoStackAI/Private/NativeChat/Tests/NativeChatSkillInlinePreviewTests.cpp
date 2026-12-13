// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatMaintenanceSettings.h"
#include "NativeChat/NativeChatFilePreview.h"
#include "NativeChat/NativeChatDesign.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"

namespace
{
TSharedPtr<SWidget> SkillControl(const TSharedRef<SWidget>& Root, FName Tag, const FString& Type = FString())
{
	if (!Root->GetVisibility().IsVisible()) return {};
	if ((!Tag.IsNone() && Root->GetTag() == Tag) || (!Type.IsEmpty() && Root->GetTypeAsString() == Type)) return Root;
	const auto Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = SkillControl(Children->GetChildAt(Index), Tag, Type)) return Found;
	return {};
}
class FSkillInlinePreviewCheck : public IAutomationLatentCommand
{
public:
	FSkillInlinePreviewCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InSettings,
		FString InDirectory, TSharedRef<TArray<NeoStackNativeChat::FNativeSkillPreviewFixture>> InRows, TSharedRef<TArray<FString>> InActions)
		: Test(InTest), Window(InWindow), Settings(InSettings), Directory(MoveTemp(InDirectory)), Rows(InRows), Actions(InActions)
	{
		SavedScale=FSlateApplication::Get().GetApplicationScale(); SavedFocus=FSlateApplication::Get().GetKeyboardFocusedWidget();
		FSlateApplication::Get().SetApplicationScale(1.f); ResizeCards(FVector2D(640,640));
	}
	~FSkillInlinePreviewCheck() { Finish(); }
	bool Update() override
	{
		using namespace NeoStackNativeChat;
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 20) { Test->AddError(TEXT("Inline skill preview timed out.")); return Finish(); }
		if (Now - Changed < 0.2) return false;
		if (CardPhase < 11) return CheckCards(Now);
		if (Phase == 0)
		{
			const FVector2D Actual = Settings->GetCachedGeometry().GetLocalSize(), DesiredSize(320, 540);
			if (!Actual.Equals(DesiredSize, 4) && !bAdjusted && Actual.X > 0)
			{
				Test->AddInfo(GeometryDiagnostic(TEXT("preview-resize"),DesiredSize,Actual));
				Window->Resize(Window->GetClientSizeInScreen() + (DesiredSize - Actual) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale());
				bAdjusted = true; Changed = Now; return false;
			}
			const auto Button = SkillControl(Settings.ToSharedRef(), TEXT("NativeSettings.Skill.Preview"));
			if (!Button) return false;
			Test->TestTrue(TEXT("Settings reaches the actual 320-pixel logical width"), FMath::IsNearlyEqual(Actual.X, 320.0, 4.0));
			Test->TestFalse(TEXT("Opening Skills does not create a file preview"), GetNativeSkillPreviewForTest(Settings.ToSharedRef()).IsValid());
			StaticCastSharedPtr<SButton>(Button)->SimulateClick();
			Preview = GetNativeSkillPreviewForTest(Settings.ToSharedRef());
			if (!Test->TestTrue(TEXT("Actual skill action creates an inline preview"), Preview.IsValid())) return Finish();
			Test->TestEqual(TEXT("Inline inspection does not open a separate native window"), GetNativeFilePreviewWindowsForTest().Num(), InitialWindows);
			Phase = 1; Changed = Now; return false;
		}
		if (Phase == 1)
		{
			const auto Text = SkillControl(Preview.ToSharedRef(), TEXT("NativeChat.FileText"));
			if (!Text) return false;
			const auto Editable = StaticCastSharedPtr<SMultiLineEditableText>(Text);
			Editable->SelectAllText();
			Test->TestTrue(TEXT("Exact local skill body remains selectable"), Editable->GetSelectedText().ToString().Contains(TEXT("First fixture skill")));
			const auto Host = SkillControl(Settings.ToSharedRef(), TEXT("NativeSettings.Skill.PreviewHost"));
			Test->TestTrue(TEXT("Inline snapshot has a finite compact viewport"), Host && Host->GetCachedGeometry().GetLocalSize().Y <= 242);
			Test->TestTrue(TEXT("Skill body stays within the narrow pane"), Text->GetCachedGeometry().GetLocalSize().X <= Settings->GetCachedGeometry().GetLocalSize().X);
			TArray<FColor> Pixels; FIntVector Size;
			if (Test->TestTrue(TEXT("Capture the actual narrow inline skill preview"), FSlateApplication::Get().TakeScreenshot(Settings.ToSharedRef(), Pixels, Size)) && !Pixels.IsEmpty())
			{
				const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat/skill-preview320.png");
				IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
				Test->TestTrue(TEXT("Save inline preview capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
			}
			const auto Search = SkillControl(Settings.ToSharedRef(), NAME_None, TEXT("SSearchBox"));
			if (!Test->TestTrue(TEXT("Real skill filter exists"), Search.IsValid())) return Finish();
			StaticCastSharedPtr<SSearchBox>(Search)->SetText(FText::FromString(TEXT("First")));
			Test->TestTrue(TEXT("A matching filter preserves the same snapshot and selection"), GetNativeSkillPreviewForTest(Settings.ToSharedRef()) == Preview && Editable->AnyTextSelected());
			StaticCastSharedPtr<SSearchBox>(Search)->SetText(FText::FromString(TEXT("Second")));
			Test->TestFalse(TEXT("Filtering out a skill releases its inline ownership"), GetNativeSkillPreviewForTest(Settings.ToSharedRef()).IsValid());
			Test->TestTrue(TEXT("A retained filtered preview is stopped"), IsNativeFilePreviewClosedForTest(Preview.ToSharedRef()));
			Phase = 2; Changed = Now; return false;
		}
		if (Phase == 2)
		{
			StaleButton = SkillControl(Settings.ToSharedRef(), TEXT("NativeSettings.Skill.Preview"));
			if (!StaleButton) return false;
			StaticCastSharedPtr<SButton>(StaleButton)->SimulateClick();
			Preview = GetNativeSkillPreviewForTest(Settings.ToSharedRef());
			if (!Test->TestTrue(TEXT("Filtered skill opens its own exact path"), Preview.IsValid())) return Finish();
			Phase = 3; Changed = Now; return false;
		}
		if (Phase == 3)
		{
			const auto Status = SkillControl(Preview.ToSharedRef(), TEXT("NativeChat.FileStatus"));
			if (!Status || !StaticCastSharedPtr<STextBlock>(Status)->GetText().ToString().Contains(TEXT("Showing only the first 128 KiB"))) return false;
			Test->TestTrue(TEXT("Oversize skill snapshot visibly reports truncation"), StaticCastSharedPtr<STextBlock>(Status)->GetText().ToString().Contains(TEXT("Showing only the first 128 KiB")));
			const auto Refresh = SkillControl(Settings.ToSharedRef(), TEXT("NativeSettings.Maintenance.Refresh"));
			if (!Test->TestTrue(TEXT("Real refresh action exists"), Refresh.IsValid())) return Finish();
			(*Rows)[1].Path = (*Rows)[0].Path;
			StaticCastSharedPtr<SButton>(Refresh)->SimulateClick();
			Test->TestTrue(TEXT("Refresh cancels and retires the preceding snapshot"), IsNativeFilePreviewClosedForTest(Preview.ToSharedRef()));
			StaticCastSharedPtr<SButton>(StaleButton)->SimulateClick();
			Test->TestFalse(TEXT("Retained pre-refresh action cannot reopen an old path with the same skill ID"), GetNativeSkillPreviewForTest(Settings.ToSharedRef()).IsValid());
			Phase = 4; Changed = Now; return false;
		}
		if (Phase == 4)
		{
			const auto Button = SkillControl(Settings.ToSharedRef(), TEXT("NativeSettings.Skill.Preview"));
			if (!Button) return false;
			StaticCastSharedPtr<SButton>(Button)->SimulateClick();
			Preview = GetNativeSkillPreviewForTest(Settings.ToSharedRef());
			if (!Test->TestTrue(TEXT("Fresh same-ID row can inspect the replacement path"), Preview.IsValid())) return Finish();
			StaticCastSharedPtr<SButton>(Button)->SimulateClick();
			Test->TestTrue(TEXT("Hide immediately cancels an admitted read before publication"), IsNativeFilePreviewClosedForTest(Preview.ToSharedRef()) && !GetNativeSkillPreviewForTest(Settings.ToSharedRef()).IsValid());
			StaticCastSharedPtr<SButton>(Button)->SimulateClick();
			Preview = GetNativeSkillPreviewForTest(Settings.ToSharedRef());
			if (!Test->TestTrue(TEXT("Explicit reopening owns a fresh read generation"), Preview.IsValid())) return Finish();
			Phase = 5; Changed = Now; return false;
		}
		if (Phase == 5)
		{
			const auto Text = SkillControl(Preview.ToSharedRef(), TEXT("NativeChat.FileText"));
			if (!Text) return false;
			StaticCastSharedPtr<SMultiLineEditableText>(Text)->SelectAllText();
			Test->TestTrue(TEXT("New snapshot reads the replacement file rather than the cached old body"), StaticCastSharedPtr<SMultiLineEditableText>(Text)->GetSelectedText().ToString().Contains(TEXT("First fixture skill")));
			Window->SetContent(SNullWidget::NullWidget); Settings.Reset();
			Test->TestTrue(TEXT("Page teardown stops a preview even when another reference retains its widget"), IsNativeFilePreviewClosedForTest(Preview.ToSharedRef()));
			for(const auto& Control:RetainedChoices)
			{
				Control->Invalidate(EInvalidateWidgetReason::Layout); Control->SlatePrepass(1.f);
				Test->TestFalse(TEXT("Retained skill disclosure and conflict controls are disabled after page retirement"),Control->IsEnabled());
				StaticCastSharedPtr<SButton>(Control)->SimulateClick();
			}
			Test->TestEqual(TEXT("Retired conflict actions cannot request another update"),Actions->Num(),2);
			return Finish();
		}
		return false;
	}
private:
	FString GeometryDiagnostic(const TCHAR* Step, const FVector2D& DesiredSize, const FVector2D& ActualSize) const
	{
		const FVector2D Client=Window->GetClientSizeInScreen(), Outer=Window->GetSizeInScreen();
		return FString::Printf(TEXT("SkillGeometry %s cardPhase=%d previewPhase=%d requested=(%.2f,%.2f) actual=(%.2f,%.2f) clientPixels=(%.2f,%.2f) outerPixels=(%.2f,%.2f) windowDPI=%.3f appScale=%.3f corrected=%d"),
			Step,CardPhase,Phase,DesiredSize.X,DesiredSize.Y,ActualSize.X,ActualSize.Y,Client.X,Client.Y,Outer.X,Outer.Y,Window->GetDPIScaleFactor(),FSlateApplication::Get().GetApplicationScale(),bAdjusted?1:0);
	}
	void ResizeCards(FVector2D Size)
	{ Target=Size; bAdjusted=false; Window->Resize(Size * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale()); }
	void Press(const TSharedPtr<SWidget>& Widget)
	{
		FSlateApplication::Get().SetKeyboardFocus(Widget,EFocusCause::SetDirectly);
		Test->TestTrue(TEXT("Skill disclosure receives actual keyboard focus"),Widget->HasKeyboardFocus());
		const FKeyEvent Event(EKeys::SpaceBar,FModifierKeysState(),0,false,0,0);
		FSlateApplication::Get().ProcessKeyDownEvent(Event); FSlateApplication::Get().ProcessKeyUpEvent(Event);
	}
	void CaptureCards(const TCHAR* Name)
	{
		TArray<FColor> Pixels; FIntVector Size=FIntVector::ZeroValue;
		if(Test->TestTrue(TEXT("Capture actual compact skill cards"),FSlateApplication::Get().TakeScreenshot(Settings.ToSharedRef(),Pixels,Size)) && !Pixels.IsEmpty())
		{
			const FString Path=FPaths::ProjectSavedDir()/TEXT("NativeChat")/Name;
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
			Test->TestTrue(TEXT("Save compact skill card capture"),FImageUtils::SaveImageByExtension(*Path,FImageView(Pixels.GetData(),Size.X,Size.Y)));
		}
		if(CardPhase==2 || CardPhase==7)
		{
			// TakeScreenshot(widget) floors fractional draw bounds. Keep that original
			// crop and also retain the whole owned window for actual glyph-edge review.
			const auto Copy=SkillControl(Settings.ToSharedRef(),"NativeChat.Design.Heading.Description");
			if(!Test->TestTrue(TEXT("Full-window heading capture retains the actual helper"),Copy.IsValid())) return;
			const auto& WG=Settings->GetCachedGeometry(); const auto& CG=Copy->GetCachedGeometry();
			const auto WidgetStart=WG.LocalToAbsolute(FVector2D::ZeroVector), WidgetEnd=WG.LocalToAbsolute(WG.GetLocalSize());
			const auto CopyStart=CG.LocalToAbsolute(FVector2D::ZeroVector), CopyEnd=CG.LocalToAbsolute(CG.GetLocalSize());
			const auto WindowStart=Window->GetPositionInScreen();
			Test->AddInfo(FString::Printf(TEXT("SkillHeadingPixels cardPhase=%d widgetAbs=(%.2f,%.2f)-(%.2f,%.2f) copyAbs=(%.2f,%.2f)-(%.2f,%.2f) windowOrigin=(%.2f,%.2f) widgetCropPixels=(%d,%d)"),
				CardPhase,WidgetStart.X,WidgetStart.Y,WidgetEnd.X,WidgetEnd.Y,CopyStart.X,CopyStart.Y,CopyEnd.X,CopyEnd.Y,WindowStart.X,WindowStart.Y,Size.X,Size.Y));
			Pixels.Reset(); Size=FIntVector::ZeroValue;
			if(Test->TestTrue(TEXT("Capture the full owned window for heading ink review"),FSlateApplication::Get().TakeScreenshot(Window,Pixels,Size)) && !Pixels.IsEmpty())
			{
				const FString Path=FPaths::ProjectSavedDir()/TEXT("NativeChat")/(FPaths::GetBaseFilename(Name)+TEXT("-window.png"));
				Test->AddInfo(FString::Printf(TEXT("SkillHeadingWindow cardPhase=%d fullWindowPixels=(%d,%d)"),CardPhase,Size.X,Size.Y));
				Test->TestTrue(TEXT("Save full owned-window heading capture"),FImageUtils::SaveImageByExtension(*Path,FImageView(Pixels.GetData(),Size.X,Size.Y)));
			}
		}
	}
	void Inside(const TSharedPtr<SWidget>& Widget)
	{
		const auto& G=Widget->GetCachedGeometry(); const auto& P=Settings->GetCachedGeometry();
		const auto TL=P.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector));
		const auto BR=P.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
		Test->TestTrue(TEXT("Skill control has positive actual geometry inside the current viewport"),G.GetLocalSize().X>0 && G.GetLocalSize().Y>0 && TL.X>=-1 && TL.Y>=-1 && BR.X<=P.GetLocalSize().X+1 && BR.Y<=P.GetLocalSize().Y+1);
	}
	void CheckHeading()
	{
		using namespace NeoStackNativeChat;
		const auto PageHeading=SkillControl(Settings.ToSharedRef(),"NativeSettings.Maintenance.Heading");
		const auto Copy=PageHeading ? SkillControl(PageHeading.ToSharedRef(),"NativeChat.Design.Heading.Description") : nullptr;
		if(!Test->TestTrue(TEXT("The actual Skills page retains its complete heading helper"),Copy.IsValid())) return;
		const auto Text=StaticCastSharedPtr<STextBlock>(Copy);
		const auto& Design=FNativeChatDesign::Get();
		Test->TestEqual(TEXT("Heading correction preserves the complete original instruction"),Text->GetText().ToString(),FString(TEXT("Review the skills available to agents in this project.")));
		Test->TestTrue(TEXT("Heading keeps its existing Body font and muted supporting color"),Text->GetFont()==Design.BodyFont && Text->GetColorAndOpacity()==Design.MutedText);
		Inside(PageHeading); Inside(Copy);
		const FVector2D CopySize=Copy->GetCachedGeometry().GetLocalSize(), DesiredCopySize=Copy->GetDesiredSize();
		const FVector2D HeadingSize=PageHeading->GetCachedGeometry().GetLocalSize();
		Test->AddInfo(FString::Printf(TEXT("SkillHeading cardPhase=%d heading=(%.2f,%.2f) copy=(%.2f,%.2f) desiredCopy=(%.2f,%.2f) appScale=%.3f"),CardPhase,HeadingSize.X,HeadingSize.Y,CopySize.X,CopySize.Y,DesiredCopySize.X,DesiredCopySize.Y,FSlateApplication::Get().GetApplicationScale()));
		Test->TestTrue(TEXT("Heading copy uses the allocated width after the existing icon lane"),FMath::IsNearlyEqual(CopySize.X,HeadingSize.X-44.f,1.f));
		// UE TextLayout includes one soft-line trailing space in DrawWidth even
		// when the non-space text fits. Desired X is therefore not an ink bound.
		// Horizontal glyph visibility requires the retained actual window pixels.
		Test->TestTrue(TEXT("Measured heading text fits its actual allocated height"),DesiredCopySize.Y<=CopySize.Y+.5f);
	}
	bool CheckCards(double Now)
	{
		const auto Actual=Settings->GetCachedGeometry().GetLocalSize();
		if(!Actual.Equals(Target,4) && !bAdjusted && Actual.X>0)
		{
			// Resize accepts client pixels; adding a local-size delta to the outer
			// window would add its border/title bar for a second time.
			Test->AddInfo(GeometryDiagnostic(TEXT("card-resize"),Target,Actual));
			Window->Resize(Window->GetClientSizeInScreen()+(Target-Actual)*Window->GetDPIScaleFactor()*FSlateApplication::Get().GetApplicationScale());
			bAdjusted=true; Changed=Now; return false;
		}
		const auto PreviewButton=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Preview");
		const auto Open=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Open");
		const auto Description=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Description");
		const auto Toggle=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.DescriptionToggle");
		const auto Review=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.ReviewUpdate");
		const auto Search=SkillControl(Settings.ToSharedRef(),NAME_None,TEXT("SSearchBox"));
		if(!PreviewButton || !Open || !Description || !Search) return false;
		Test->AddInfo(GeometryDiagnostic(TEXT("card-check"),Target,Actual));
		Test->TestTrue(*GeometryDiagnostic(TEXT("Compact card fixture reaches its exact logical viewport"),Target,Actual),Actual.Equals(Target,4));
		if(CardPhase<=2 || CardPhase==7) CheckHeading();
		if(CardPhase<=2)
		{
			if(!Toggle || !Review) return false;
			Inside(PreviewButton); Inside(Open); Inside(Toggle); Inside(Review);
			const auto PG=PreviewButton->GetCachedGeometry(), OG=Open->GetCachedGeometry();
			Test->TestTrue(TEXT("Preview and Open file share one line at normal, narrow and 125 percent DPI"),FMath::IsNearlyEqual(PG.LocalToAbsolute(FVector2D::ZeroVector).Y,OG.LocalToAbsolute(FVector2D::ZeroVector).Y,1.0));
			const auto State=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.State");
			Test->TestTrue(TEXT("Conflict remains visible before review"),State && StaticCastSharedPtr<STextBlock>(State)->GetText().ToString().Contains(TEXT("Update available")));
			Test->TestFalse(TEXT("Write choices are collapsed until explicit review"),SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Replace").IsValid());
			const auto Text=StaticCastSharedPtr<STextBlock>(Description)->GetText().ToString();
			Test->TestTrue(TEXT("Description is a bounded exact excerpt with access to full text"),Text.Len()<=182 && Text.StartsWith(TEXT("Read and update this isolated fixture skill.")));
			const auto Row=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Row");
			if(CardPhase==0) Test->TestTrue(TEXT("Normal card keeps its actions on a single row"),Row && Row->GetCachedGeometry().GetLocalSize().Y>0 && Row->GetCachedGeometry().GetLocalSize().Y<=240);
			CaptureCards(CardPhase==0?TEXT("skill-cards640.png"):CardPhase==1?TEXT("skill-cards320.png"):TEXT("skill-cards320-dpi125.png"));
			if(CardPhase==0) ResizeCards(FVector2D(320,640));
			if(CardPhase==1) { FSlateApplication::Get().SetApplicationScale(1.25f); ResizeCards(FVector2D(320,640)); }
			if(CardPhase==2) { FSlateApplication::Get().SetApplicationScale(1.f); ResizeCards(FVector2D(640,640)); }
		}
		else if(CardPhase==3)
		{
			if(!Toggle) return false;
			Inside(Toggle); Press(Toggle);
		}
		else if(CardPhase==4)
		{
			Test->TestEqual(TEXT("Explicit description disclosure preserves the complete bounded metadata"),StaticCastSharedPtr<STextBlock>(Description)->GetText().ToString(),(*Rows)[0].Detail);
			StaticCastSharedPtr<SSearchBox>(Search)->SetText(FText::FromString(TEXT("First")));
		}
		else if(CardPhase==5)
		{
			if(!Toggle || !Review) return false;
			Test->TestEqual(TEXT("Filtering retains disclosure state for the same exact row"),StaticCastSharedPtr<STextBlock>(Description)->GetText().ToString(),(*Rows)[0].Detail);
			Press(Toggle); Press(Review);
		}
		else if(CardPhase==6)
		{
			const auto Keep=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Keep");
			StaleReplace=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Replace");
			const auto Upstream=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.OpenUpdate");
			const auto Explanation=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.UpdateExplanation");
			if(!Keep || !StaleReplace || !Upstream || !Explanation || !Toggle || !Review) return false;
			RetainedChoices={Toggle,Review,Keep,StaleReplace};
			Inside(Keep); Inside(StaleReplace); Inside(Upstream); Inside(Explanation);
			Test->TestTrue(TEXT("Review explains local preservation and replacement before either write choice"),StaticCastSharedPtr<STextBlock>(Explanation)->GetText().ToString().Contains(TEXT("preserves your local edits")) && StaticCastSharedPtr<STextBlock>(Explanation)->GetText().ToString().Contains(TEXT("conflicting files")));
			Press(Review); StaticCastSharedPtr<SButton>(StaleReplace)->SimulateClick();
			Test->TestEqual(TEXT("A retained hidden replacement control cannot skip reopening review"),Actions->Num(),0);
			Press(Review);
			CaptureCards(TEXT("skill-update640.png"));
			FSlateApplication::Get().SetApplicationScale(1.25f); ResizeCards(FVector2D(320,640));
		}
		else if(CardPhase==7)
		{
			const auto Keep=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Keep");
			const auto Take=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Replace");
			const auto Upstream=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.OpenUpdate");
			const auto Explanation=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.UpdateExplanation");
			if(!Keep || !Take || !Upstream || !Explanation) return false;
			Inside(Keep); Inside(Take); Inside(Upstream); Inside(Explanation);
			CaptureCards(TEXT("skill-update320-dpi125.png")); Press(Keep);
			Test->TestEqual(TEXT("Keep sends exactly the existing operation and skill identity"),FString::Join(*Actions,TEXT(",")),FString(TEXT("keep-user:first")));
			FSlateApplication::Get().SetApplicationScale(1.f); ResizeCards(FVector2D(640,640));
		}
		else if(CardPhase==8)
		{
			if(!Review) return false;
			Test->TestFalse(TEXT("A refreshed exact-ID snapshot requires fresh conflict review"),SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Replace").IsValid());
			StaticCastSharedPtr<SButton>(StaleReplace)->SimulateClick();
			Test->TestEqual(TEXT("Retained prior-snapshot write action is refused"),Actions->Num(),1);
			Press(Review);
		}
		else if(CardPhase==9)
		{
			const auto Take=SkillControl(Settings.ToSharedRef(),"NativeSettings.Skill.Replace");
			if(!Take) return false;
			Inside(Take); Press(Take);
			Test->TestEqual(TEXT("Replace retains exact existing operation and skill identity"),FString::Join(*Actions,TEXT(",")),FString(TEXT("keep-user:first,take-new:first")));
		}
		else if(CardPhase==10)
		{
			// Resume the exact-path/worker/selection checks unchanged.
			(*Rows)[0].Detail.Reset(); (*Rows)[0].Metadata.Reset(); (*Rows)[0].bConflict=false;
			StaticCastSharedPtr<SSearchBox>(Search)->SetText(FText());
			const auto Refresh=SkillControl(Settings.ToSharedRef(),"NativeSettings.Maintenance.Refresh");
			if(!Refresh) return false;
			StaticCastSharedPtr<SButton>(Refresh)->SimulateClick();
			ResizeCards(FVector2D(320,540));
		}
		++CardPhase; Changed=Now; return false;
	}
	bool Finish()
	{
		if(bFinished) return true;
		bFinished=true;
		FSlateApplication::Get().SetApplicationScale(SavedScale);
		if(const auto Focus=SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus,EFocusCause::SetDirectly);
		Window->SetContent(SNullWidget::NullWidget); Settings.Reset();
		Window->RequestDestroyWindow();
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
		return true;
	}
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Window;
	TSharedPtr<SWidget> Settings, Preview, StaleButton;
	FString Directory;
	TSharedRef<TArray<NeoStackNativeChat::FNativeSkillPreviewFixture>> Rows;
	TSharedRef<TArray<FString>> Actions;
	TSharedPtr<SWidget> StaleReplace;
	TArray<TSharedPtr<SWidget>> RetainedChoices;
	TWeakPtr<SWidget> SavedFocus;
	float SavedScale=1.f;
	FVector2D Target=FVector2D(640,640);
	int32 CardPhase=0;
	int32 Phase = 0, InitialWindows = NeoStackNativeChat::GetNativeFilePreviewWindowsForTest().Num();
	bool bAdjusted = false, bFinished=false;
	double Started = FPlatformTime::Seconds(), Changed = Started;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSkillInlinePreviewTest, "NeoStack.NativeChat.Settings.SkillInlinePreviewRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeSkillInlinePreviewTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	if (!RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("Slate and the owned file reader are available"), FSlateApplication::IsInitialized() && GetBackgroundJobs().IsRunning())) return false;
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/SkillInlinePreview") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const auto Rows = MakeShared<TArray<FNativeSkillPreviewFixture>>();
	Rows->Add({TEXT("first"), TEXT("First fixture skill"), Directory / TEXT("first-SKILL.md")});
	Rows->Add({TEXT("second"), TEXT("Second fixture skill"), Directory / TEXT("second-SKILL.md")});
	(*Rows)[0].Detail=TEXT("Read and update this isolated fixture skill. Its full description includes every decision-relevant sentence without shortening the underlying file or metadata. The two update choices preserve their exact installer operation and skill identity, and each new snapshot needs an explicit review.");
	(*Rows)[0].Metadata=TEXT("Fixture source - locally edited"); (*Rows)[0].bConflict=true; (*Rows)[0].Upstream=Directory/TEXT("upstream-SKILL.md");
	TestTrue(TEXT("Write isolated first skill"), FFileHelper::SaveStringToFile(TEXT("# First fixture skill\n\nOnly an isolated local fixture is read."), *(*Rows)[0].Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	TestTrue(TEXT("Write isolated oversized skill"), FFileHelper::SaveStringToFile(FString::ChrN(NativeFilePreviewByteLimit + 20, TEXT('x')), *(*Rows)[1].Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	const auto Actions=MakeShared<TArray<FString>>();
	const auto Settings = BuildNativeSkillsSettingsForTest([Rows] { return *Rows; },[Actions](const FString& Mode,const FString& Id) { Actions->Add(Mode+TEXT(":")+Id); });
	const auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Inline skill preview fixture"))).ClientSize(FVector2D(640, 640))[Settings];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FSkillInlinePreviewCheck(this, Window, Settings, Directory, Rows, Actions));
	return true;
}
#endif
