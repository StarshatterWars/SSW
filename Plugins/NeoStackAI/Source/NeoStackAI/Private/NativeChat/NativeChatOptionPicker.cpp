// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatOptionPicker.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatOptionPicker"

namespace NeoStackNativeChat
{
class SNativeOptionPicker final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeOptionPicker) {}
		SLATE_ARGUMENT(FAgentOption, Option)
		SLATE_ARGUMENT(TFunction<void(const FString&)>, OnCommit)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Current = Args._Option.Current;
		OptionName = Args._Option.Name;
		OptionIcon = Args._Option.IsModel() || Args._Option.IsReasoning() ? ENativeDesignIcon::Sparkles : ENativeDesignIcon::Settings;
		OnCommit = Args._OnCommit;
		for (const FOptionChoice& Choice : Args._Option.Choices)
		{
			Choices.Add(MakeShared<FOptionChoice>(Choice));
		}
		Filtered = Choices;

		// SSearchBox reads both fonts from its style, rather than exposing Font.
		// Keep the copy alive with the widget; inherited brushes remain theme-aware.
		SearchStyle = FAppStyle::Get().GetWidgetStyle<FSearchBoxStyle>("SearchBox");
		SearchStyle.TextBoxStyle.TextStyle.SetFont(FNativeChatStyle::Get().BodyFont);
		SearchStyle.SetActiveFont(FNativeChatStyle::Get().BodyFont);
		const FText SearchHint = Args._Option.IsModel() ? NSLOCTEXT("NeoStack.NativeOptions", "SearchModels", "Search models") : NSLOCTEXT("NeoStack.NativeOptions", "SearchOptions", "Search options");

		ChildSlot
		[
			SNew(SBox).MinDesiredWidth(220).MaxDesiredWidth(300).MaxDesiredHeight(FNativeChatDesign::PrimaryHeight * 9)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(4, 4, 4, 3)
				[
					SNew(SBox).MinDesiredHeight(FNativeChatStyle::ControlHeight)
					[
						SAssignNew(Search, SSearchBox)
						.Style(&SearchStyle)
						.HintText(SearchHint)
						.OnTextChanged(this, &SNativeOptionPicker::FilterChoices)
						.OnTextCommitted(this, &SNativeOptionPicker::CommitSearch)
						.OnKeyDownHandler(this, &SNativeOptionPicker::HandleSearchKey)
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox)
					.HeightOverride_Lambda([this]
					{
						return FMath::Min(Filtered.Num(), 4) * (FNativeChatDesign::PrimaryHeight + 2 * FNativeChatDesign::SettingRowGap);
					})
					[
						SAssignNew(List, SListView<TSharedPtr<FOptionChoice>>)
						.ListItemsSource(&Filtered)
						.SelectionMode(ESelectionMode::Single)
						.AllowOverscroll(EAllowOverscroll::No)
						.OnGenerateRow(this, &SNativeOptionPicker::GenerateRow)
						.OnSelectionChanged(this, &SNativeOptionPicker::SelectionChanged)
						.OnKeyDownHandler(this, &SNativeOptionPicker::HandleListKey)
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(10, 6)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("NoMatchingOptions0f909d", "No matching options"))
					.Font(FNativeChatStyle::Get().LabelFont)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Visibility_Lambda([this] { return Filtered.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
				]
			]
		];
		RegisterActiveTimer(0, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeOptionPicker::FocusSearch));
	}

private:
	TArray<TSharedPtr<FOptionChoice>> Choices;
	TArray<TSharedPtr<FOptionChoice>> Filtered;
	FString Current, OptionName;
	ENativeDesignIcon OptionIcon = ENativeDesignIcon::Settings;
	TFunction<void(const FString&)> OnCommit;
	FSearchBoxStyle SearchStyle;
	TSharedPtr<SSearchBox> Search;
	TSharedPtr<SListView<TSharedPtr<FOptionChoice>>> List;

	void FilterChoices(const FText& Text)
	{
		const FString Query = Text.ToString().TrimStartAndEnd();
		Filtered.Reset();
		for (const TSharedPtr<FOptionChoice>& Choice : Choices)
		{
			if (Query.IsEmpty() || Choice->Name.Contains(Query) || Choice->Group.Contains(Query) || Choice->Description.Contains(Query) || Choice->Value.Contains(Query))
			{
				Filtered.Add(Choice);
			}
		}
		// A hidden highlight must never survive a changed filter and commit a stale value.
		List->ClearSelection();
		List->RequestListRefresh();
		if (!Filtered.IsEmpty()) List->RequestScrollIntoView(Filtered[0]);
	}

	TSharedRef<ITableRow> GenerateRow(TSharedPtr<FOptionChoice> Choice, const TSharedRef<STableViewBase>& Owner)
	{
		const FString Name = Choice->Name.IsEmpty() ? Choice->Value : Choice->Name;
		FString Tooltip = Choice->Group.IsEmpty() ? Name : Choice->Group + TEXT(" / ") + Name;
		if (!Choice->Description.IsEmpty()) Tooltip += TEXT("\n\n") + Choice->Description;
		const auto& Design = FNativeChatDesign::Get();
		// Use provider-authored descriptions when present; a neutral category is
		// the honest fallback, not an invented model capability or performance claim.
		const FText Description = !Choice->Description.IsEmpty() ? FText::FromString(Choice->Description)
			: !Choice->Group.IsEmpty() ? FText::FromString(Choice->Group) : !OptionName.IsEmpty() ? FText::FromString(OptionName) : LOCTEXT("AgentOption", "Agent option");
		return SNew(STableRow<TSharedPtr<FOptionChoice>>, Owner)
			.Style(&Design.NavigationRow)
			.Tag("NativeChat.OptionPicker.Choice")
			.Padding(FMargin(Design.SettingRowGap, Design.HeadingGap))
			.ToolTipText(FText::FromString(Tooltip))
			[SNew(SBox).HeightOverride(Design.PrimaryHeight + 2 * Design.SettingRowGap - 2 * Design.HeadingGap)
				[MakeNativeDesignOptionCopy(FText::FromString(Name), Description,
					NativeDesignIconBrush(Choice->Value == Current ? ENativeDesignIcon::Check : OptionIcon))]];
	}

	void CommitSearch(const FText&, ETextCommit::Type Type)
	{
		if (Type == ETextCommit::OnEnter && !Filtered.IsEmpty()) Commit(Filtered[0]);
	}

	void SelectionChanged(TSharedPtr<FOptionChoice> Choice, ESelectInfo::Type Type)
	{
		if (Type == ESelectInfo::OnMouseClick || Type == ESelectInfo::OnKeyPress) Commit(Choice);
	}

	FReply HandleSearchKey(const FGeometry&, const FKeyEvent& Event)
	{
		if (Event.GetKey() == EKeys::Down && !Filtered.IsEmpty())
		{
			List->SetSelection(Filtered[0], ESelectInfo::OnNavigation);
			List->RequestScrollIntoView(Filtered[0]);
			return FReply::Handled().SetUserFocus(List.ToSharedRef(), EFocusCause::Navigation);
		}
		return FReply::Unhandled();
	}

	FReply HandleListKey(const FGeometry&, const FKeyEvent& Event)
	{
		if (Event.GetKey() == EKeys::Enter)
		{
			const TArray<TSharedPtr<FOptionChoice>> Selected = List->GetSelectedItems();
			if (!Selected.IsEmpty()) Commit(Selected[0]);
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	EActiveTimerReturnType FocusSearch(double, float)
	{
		FSlateApplication::Get().SetKeyboardFocus(Search);
		return EActiveTimerReturnType::Stop;
	}

	void Commit(const TSharedPtr<FOptionChoice>& Choice)
	{
		if (!Choice || !OnCommit) return;
		OnCommit(Choice->Value);
		FSlateApplication::Get().DismissAllMenus();
	}
};

TSharedRef<SWidget> MakeOptionPicker(const FAgentOption& Option, TFunction<void(const FString&)> OnCommit)
{
	return SNew(SNativeOptionPicker).Option(Option).OnCommit(MoveTemp(OnCommit));
}
}

#undef LOCTEXT_NAMESPACE
