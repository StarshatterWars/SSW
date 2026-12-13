// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat
{
namespace
{
// This diagnostic deliberately does not assert zero engine geometry drift.
// It owns all restored areas and serializes only an in-memory, unique layout.
class FWindowRestoreDiagnostic final : public IAutomationLatentCommand
{
public:
	explicit FWindowRestoreDiagnostic(FAutomationTestBase* InTest) : Test(InTest) {}
	~FWindowRestoreDiagnostic() { Cleanup(); }

	bool Update() override
	{
		if (!FSlateApplication::IsInitialized())
		{
			Test->AddError(TEXT("Window restore diagnostic requires initialized rendered Slate."));
			return true;
		}
		const double Now = FPlatformTime::Seconds();
		if (!bInitialized)
		{
			bInitialized = true;
			Deadline = Now + 25.0;
			PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
			const FString Unique = FGuid::NewGuid().ToString(EGuidFormats::Digits);
			LayoutId = FName(*(TEXT("NativeRestoreDiagnostic_") + Unique));
			for (int32 Index = 0; Index < 2; ++Index)
				TabIds[Index] = FName(*FString::Printf(TEXT("%s_%d"), *Unique, Index));
			BeginCase();
			return false;
		}
		if (Now > Deadline)
		{
			Test->AddError(TEXT("Window restore diagnostic exceeded its finite 25-second deadline."));
			Cleanup();
			return true;
		}
		if (bOpenPending)
		{
			OpenRound();
			return false;
		}
		if (Now < SampleAfter) return false;
		const TSharedPtr<SDockTab> Tab = Tabs[0].Pin();
		const TSharedPtr<SWindow> Window = Tab ? Tab->GetParentWindow() : nullptr;
		if (!Window) return false;
		const FVector2D Outer = Window->GetSizeInScreen();
		const FVector2D Client = Window->GetClientSizeInScreen();
		const FSlateRect Restored = Window->GetNonMaximizedRectInScreen();
		const FVector2D RestoredSize(Restored.Right - Restored.Left, Restored.Bottom - Restored.Top);
		const FMargin Border = Window->GetWindowBorderSize();
		const FMargin NormalBorder = Window->GetNonMaximizedWindowBorderSize();
		const float Dpi = Window->GetDPIScaleFactor();
		Test->TestTrue(TEXT("Restored window geometry is finite and positive"),
			!Outer.ContainsNaN() && !Client.ContainsNaN() && !RestoredSize.ContainsNaN()
			&& Client.X > 0 && Client.Y > 0 && Outer.X > 0 && Outer.Y > 0
			&& RestoredSize.X > 0 && RestoredSize.Y > 0 && FMath::IsFinite(Dpi) && Dpi > 0);
		if (Case == 2)
		{
			const TSharedPtr<SDockTab> Second = Tabs[1].Pin();
			Test->TestTrue(TEXT("Two local tabs share exactly the fixture's floating window"),
				Second && Second->GetParentWindow() == Window);
		}
		// Freeze the serialized layout before close callbacks touch docking state.
		Layout = FTabManager::FLayout::NewFromString(Manager->PersistLayout()->ToString());
		if (!Layout)
		{
			Test->AddError(TEXT("Owned in-memory layout did not deserialize."));
			Cleanup();
			return true;
		}
		const TArray<TSharedPtr<FJsonValue>>* Areas = nullptr;
		const TSharedRef<FJsonObject> Json = Layout->ToJson();
		if (!Json->TryGetArrayField(TEXT("Areas"), Areas) || Areas->Num() != 1)
		{
			Test->AddError(TEXT("Local persistent layout must contain exactly one owned area."));
			Cleanup();
			return true;
		}
		const TSharedPtr<FJsonObject> Area = (*Areas)[0]->AsObject();
		double SavedX = 0, SavedY = 0;
		bool SavedMaximized = false;
		const bool Valid = Area && Area->TryGetNumberField(TEXT("WindowSize_X"), SavedX)
			&& Area->TryGetNumberField(TEXT("WindowSize_Y"), SavedY)
			&& Area->TryGetBoolField(TEXT("bIsMaximized"), SavedMaximized);
		Test->TestTrue(TEXT("Persistence produces valid owned-area size fields"),
			Valid && FMath::IsFinite(SavedX) && FMath::IsFinite(SavedY) && SavedX > 0 && SavedY > 0);
		Test->TestEqual(TEXT("Persisted maximize flag matches actual platform window"), SavedMaximized, Window->IsWindowMaximized());
		++Measurements;
		if (Round == 0) InitialRestored = RestoredSize;
		Test->AddInfo(FString::Printf(TEXT("WindowRestore case=%s round=%d requestedMax=%d actualMax=%d outer=%.2fx%.2f client=%.2fx%.2f restoredOuter=%.2fx%.2f border=%.2f,%.2f,%.2f,%.2f normalBorder=%.2f,%.2f,%.2f,%.2f dpi=%.3f appScale=%.3f savedClient=%.2fx%.2f restoredDrift=%.2f,%.2f"),
			Case == 0 ? TEXT("normal") : Case == 1 ? TEXT("maximized") : TEXT("shared-maximized"), Round, Case != 0,
			Window->IsWindowMaximized(), Outer.X, Outer.Y, Client.X, Client.Y, RestoredSize.X, RestoredSize.Y,
			Border.Left, Border.Top, Border.Right, Border.Bottom, NormalBorder.Left, NormalBorder.Top,
			NormalBorder.Right, NormalBorder.Bottom, Dpi, FSlateApplication::Get().GetApplicationScale(),
			SavedX, SavedY, RestoredSize.X - InitialRestored.X, RestoredSize.Y - InitialRestored.Y));
		CloseRound();
		if (++Round == 4)
		{
			if (++Case == 3)
			{
				Cleanup();
				Test->TestFalse(TEXT("Fixture releases local manager and owner"), Manager.IsValid() || Owner.IsValid());
				Test->TestEqual(TEXT("All three controls complete initial plus three restored measurements"), Measurements, 12);
				return true;
			}
			BeginCase();
		}
		else bOpenPending = true;
		return false;
	}

private:
	void BeginCase()
	{
		Round = 0;
		const FSlateRect Work = FSlateApplication::Get().GetPreferredWorkArea();
		const TSharedRef<FTabManager::FStack> Stack = FTabManager::NewStack()->AddTab(TabIds[0], ETabState::OpenedTab);
		if (Case == 2) Stack->AddTab(TabIds[1], ETabState::OpenedTab);
		Layout = FTabManager::NewLayout(LayoutId)->AddArea(FTabManager::NewArea(640, 480)
			->SetWindow(FVector2D(Work.Left + 60, Work.Top + 60), Case != 0)->Split(Stack));
		bOpenPending = true;
	}

	void OpenRound()
	{
		bOpenPending = false;
		Owner = SNew(SDockTab).TabRole(ETabRole::MajorTab);
		Manager = FGlobalTabmanager::Get()->NewTabManager(Owner.ToSharedRef());
		for (int32 Index = 0; Index < 2; ++Index)
		{
			Manager->RegisterTabSpawner(TabIds[Index], FOnSpawnTab::CreateLambda([this, Index](const FSpawnTabArgs&)
			{
				TSharedRef<SDockTab> Tab = SNew(SDockTab).TabRole(ETabRole::PanelTab)
					[SNew(STextBlock).Text(FText::FromString(TEXT("Isolated window restore diagnostic")))];
				Tabs[Index] = Tab;
				return Tab;
			}));
		}
		// No primary area is intentional: only a new fixture-owned floating window.
		Manager->RestoreFrom(Layout.ToSharedRef(), nullptr, false, EOutputCanBeNullptr::IfNoTabValid);
		SampleAfter = FPlatformTime::Seconds() + 0.55;
	}

	void CloseRound()
	{
		for (TWeakPtr<SDockTab>& WeakTab : Tabs)
		{
			if (const TSharedPtr<SDockTab> Tab = WeakTab.Pin()) Tab->SetContent(SNullWidget::NullWidget);
			WeakTab.Reset();
		}
		if (Manager)
		{
			Manager->CloseAllAreas();
			Manager->UnregisterAllTabSpawners();
		}
		Manager.Reset();
		Owner.Reset();
	}

	void Cleanup()
	{
		if (bCleaned) return;
		bCleaned = true;
		bOpenPending = false;
		CloseRound();
		Layout.Reset();
		if (FSlateApplication::IsInitialized())
		{
			if (const TSharedPtr<SWidget> Focus = PreviousFocus.Pin())
				FSlateApplication::Get().SetKeyboardFocus(Focus, EFocusCause::SetDirectly);
		}
	}

	FAutomationTestBase* Test;
	TSharedPtr<FTabManager> Manager;
	TSharedPtr<SDockTab> Owner;
	TSharedPtr<FTabManager::FLayout> Layout;
	TWeakPtr<SDockTab> Tabs[2];
	TWeakPtr<SWidget> PreviousFocus;
	FName TabIds[2];
	FName LayoutId;
	FVector2D InitialRestored = FVector2D::ZeroVector;
	double Deadline = 0;
	double SampleAfter = 0;
	bool bInitialized = false;
	bool bOpenPending = false;
	bool bCleaned = false;
	int32 Measurements = 0;
	int32 Case = 0;
	int32 Round = 0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWindowRestoreDiagnosticTest,
	"NeoStack.NativeChat.WindowRestore.DiagnosticRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeWindowRestoreDiagnosticTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FWindowRestoreDiagnostic(this));
	return true;
}
}
#endif
