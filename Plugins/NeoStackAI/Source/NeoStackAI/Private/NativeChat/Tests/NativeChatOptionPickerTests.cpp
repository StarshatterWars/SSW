// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Misc/AutomationTest.h"
#include "NativeChat/NativeChatOptionPicker.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/SWindow.h"

namespace
{
using FChoice = TSharedPtr<NeoStackNativeChat::FOptionChoice>;
using FChoiceList = SListView<FChoice>;

TSharedPtr<SWidget> FindPickerChild(const TSharedRef<SWidget>& Widget, const FString& Type)
{
	if (Widget->GetTypeAsString().StartsWith(Type)) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindPickerChild(Children->GetChildAt(Index), Type)) return Found;
	return nullptr;
}

int32 CountConstructedChoices(const TSharedRef<FChoiceList>& List)
{
	// WidgetFromItem queries Slate's real widget generator. Catalog records that
	// have no row do not count, even though all 1,000 choices remain searchable.
	int32 Count = 0;
	for (const FChoice& Choice : List->GetItems()) if (List->WidgetFromItem(Choice)) ++Count;
	return Count;
}

FString SelectedValue(const TSharedRef<FChoiceList>& List)
{
	const TArray<FChoice> Selected = List->GetSelectedItems();
	return Selected.Num() == 1 ? Selected[0]->Value : FString();
}

struct FPickerCommits
{
	TArray<FString> Values;
};

class FNativeOptionPickerCheck final : public IAutomationLatentCommand
{
public:
	FNativeOptionPickerCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow,
		TSharedRef<SWidget> InPicker, TSharedRef<FPickerCommits> InCommits)
		: Test(InTest), Window(InWindow), Picker(InPicker), Commits(InCommits) {}

	virtual bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - LastStep < 0.25) return false; // Let real Slate layout/navigation settle between inputs.
		LastStep = Now;
		if (Step == 0)
		{
			const auto FoundList = FindPickerChild(Picker.ToSharedRef(), TEXT("SListView"));
			const auto FoundSearch = FindPickerChild(Picker.ToSharedRef(), TEXT("SSearchBox"));
			if (!Test->TestTrue(TEXT("Actual picker contains a Slate list and search box"), FoundList && FoundSearch)) return Finish();
			List = StaticCastSharedPtr<FChoiceList>(FoundList);
			Search = StaticCastSharedPtr<SSearchBox>(FoundSearch);
			Test->TestEqual(TEXT("All 1,000 model choices remain available"), List->GetItems().Num(), 1000);
			const int32 Constructed = CountConstructedChoices(List.ToSharedRef());
			Test->TestTrue(TEXT("Large catalog constructs only visible Slate rows"), Constructed > 0 && Constructed < 40);
			Test->AddInfo(FString::Printf(TEXT("NativeOptionPicker: 1000 choices, %d constructed rows"), Constructed));
			Test->TestEqual(TEXT("Opening the picker does not commit a model"), Commits->Values.Num(), 0);
			FSlateApplication::Get().SetKeyboardFocus(List);
			Press(EKeys::End);
		}
		else if (Step == 1)
		{
			Test->TestEqual(TEXT("Keyboard navigation can reach the last catalog entry"), SelectedValue(List.ToSharedRef()), FString(TEXT("model-0999")));
			Test->TestEqual(TEXT("Navigating to the end does not commit"), Commits->Values.Num(), 0);
			const int32 Constructed = CountConstructedChoices(List.ToSharedRef());
			Test->TestTrue(TEXT("Scrolling the catalog retains bounded Slate rows"), Constructed > 0 && Constructed < 40);
			Search->SetText(FText::FromString(TEXT("NeedleGroup"))); // Invoke the actual OnTextChanged filter.
		}
		else if (Step == 2)
		{
			Test->TestEqual(TEXT("Narrow group search leaves exactly three choices"), List->GetItems().Num(), 3);
			for (const FChoice& Choice : List->GetItems())
				Test->TestEqual(TEXT("No unrelated model survives the filter"), Choice->Group, FString(TEXT("NeedleGroup")));
			Test->TestEqual(TEXT("Filtering does not commit or apply the previous selection"), Commits->Values.Num(), 0);
			FSlateApplication::Get().SetKeyboardFocus(Search);
			Press(EKeys::Down); // Search handler selects the first result and transfers focus.
		}
		else if (Step == 3)
		{
			Test->TestEqual(TEXT("Down from search selects the first matching model"), SelectedValue(List.ToSharedRef()), FString(TEXT("model-0730")));
			Test->TestEqual(TEXT("Search-to-list navigation does not commit"), Commits->Values.Num(), 0);
			Press(EKeys::Down); // Route through actual Slate navigation, not SetSelection.
		}
		else if (Step == 4)
		{
			Test->TestEqual(TEXT("Down arrow selects the second matching model"), SelectedValue(List.ToSharedRef()), FString(TEXT("model-0731")));
			Test->TestEqual(TEXT("Down arrow does not apply the highlighted model"), Commits->Values.Num(), 0);
			Press(EKeys::Up);
		}
		else if (Step == 5)
		{
			Test->TestEqual(TEXT("Up arrow returns to the first matching model"), SelectedValue(List.ToSharedRef()), FString(TEXT("model-0730")));
			Test->TestEqual(TEXT("Up arrow also leaves the model unchanged"), Commits->Values.Num(), 0);
			Press(EKeys::Down);
		}
		else if (Step == 6)
		{
			Test->TestEqual(TEXT("Second matching model is highlighted before Enter"), SelectedValue(List.ToSharedRef()), FString(TEXT("model-0731")));
			Press(EKeys::Enter);
			Test->TestEqual(TEXT("Enter commits exactly one choice"), Commits->Values.Num(), 1);
			if (Commits->Values.Num() == 1)
				Test->TestEqual(TEXT("Enter commits the highlighted stable value, not the current model or first search result"), Commits->Values[0], FString(TEXT("model-0731")));
			Search->SetText(FText::FromString(TEXT("no-matching-model-in-fixture")));
			FSlateApplication::Get().SetKeyboardFocus(Search);
		}
		else
		{
			Test->TestEqual(TEXT("Unmatched search produces an empty list"), List->GetItems().Num(), 0);
			Press(EKeys::Enter);
			Test->TestEqual(TEXT("Enter on empty results cannot commit an unrelated or stale choice"), Commits->Values.Num(), 1);
			return Finish();
		}
		++Step;
		return false;
	}

private:
	void Press(const FKey& Key)
	{
		const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(Event);
		FSlateApplication::Get().ProcessKeyUpEvent(Event);
	}
	bool Finish()
	{
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		List.Reset(); Search.Reset();
		Window->SetContent(SNullWidget::NullWidget); Picker.Reset();
		FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); Window.Reset();
		return true;
	}
	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Picker;
	TSharedPtr<FChoiceList> List;
	TSharedPtr<SSearchBox> Search;
	TSharedRef<FPickerCommits> Commits;
	int32 Step = 0;
	double LastStep = FPlatformTime::Seconds();
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatOptionPickerTest, "NeoStack.NativeChat.VirtualizedOptionPicker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeChatOptionPickerTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("A running editor with Slate is required.")); return false; }
	NeoStackNativeChat::FAgentOption Option;
	Option.Id = Option.Category = TEXT("model"); Option.Name = TEXT("Model"); Option.Current = TEXT("model-0000");
	for (int32 Index = 0; Index < 1000; ++Index)
	{
		NeoStackNativeChat::FOptionChoice Choice;
		Choice.Value = FString::Printf(TEXT("model-%04d"), Index);
		Choice.Name = FString::Printf(TEXT("Model %04d"), Index);
		Choice.Group = Index >= 730 && Index <= 732 ? TEXT("NeedleGroup") : TEXT("General");
		Option.Choices.Add(MoveTemp(Choice));
	}
	auto Commits = MakeShared<FPickerCommits>();
	auto Picker = NeoStackNativeChat::MakeOptionPicker(Option, [Commits](const FString& Value) { Commits->Values.Add(Value); });
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native model picker test"))).ClientSize(FVector2D(380, 340))[Picker];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeOptionPickerCheck(this, Window, Picker, Commits));
	return true;
}
#endif
