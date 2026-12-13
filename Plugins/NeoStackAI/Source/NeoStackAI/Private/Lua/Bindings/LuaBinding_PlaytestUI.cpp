// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaCoroutineAwait.h"
#include "Lua/LuaStr.h"
#include "Lua/NeoPlaytestWorld.h"
#include "Lua/NeoSlateTree.h"
#include "Lua/PlaytestSelectors.h"

#include "Containers/Ticker.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "GenericPlatform/GenericWindow.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/ArrangedWidget.h"
#include "Layout/WidgetPath.h"
#include "UnrealEdGlobals.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	constexpr int32 UIDefaultMaxDepth = 24;
	constexpr int32 UIDefaultMaxNodes = 800;
	constexpr int32 UIDragMinHoldFrames = 10;
	constexpr int32 UIMaxSteps = 64;
	constexpr double UIDefaultTimeoutSeconds = 10.0;

	struct FUIStep
	{
		FString Op;
		NeoSlateTree::FSelector Selector;
		NeoSlateTree::FSelector ToSelector;
		TOptional<FVector2D> ToPoint;
		FVector2D Offset = FVector2D::ZeroVector;
		FString Condition;
		FString Value;
		FString Text;
		FString Key;
		FKey Button = EKeys::LeftMouseButton;
		double Delta = 0.0;
		int32 TimeoutFrames = 120;
		int32 HoldFrames = UIDragMinHoldFrames;
		int32 Frames = 1;
		int32 MaxDepth = UIDefaultMaxDepth;
		int32 MaxNodes = UIDefaultMaxNodes;
	};

	struct FUIStepResult
	{
		int32 Index = 0;
		FString Op;
		bool bOk = false;
		FString Status;
		FString Message;
		int32 Frames = 0;
		TOptional<NeoSlateTree::FNode> Target;
		TOptional<NeoSlateTree::FSnapshot> Snapshot;
	};

	class FUIScenario : public TSharedFromThis<FUIScenario>
	{
	public:
		TOptional<int32> PIEInstance;
		int32 ResolvedInstance = 0;
		FString WorldName;
		FString NetMode;
		TArray<FUIStep> Steps;
		TArray<FUIStepResult> Results;
		double TimeoutSeconds = UIDefaultTimeoutSeconds;
		bool bStopOnError = true;

		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<UGameViewportClient> Client;
		TWeakPtr<SWindow> Window;
		int32 StepIndex = 0;
		int32 Phase = 0;
		int32 PhaseFrames = 0;
		int32 StepFrames = 0;
		int32 TotalFrames = 0;
		double StartWall = 0.0;
		TSet<FKey> HeldButtons;
		TArray<FString> ReleasedButtons;
		bool bPressedPointer = false;
		TSet<FKey> HeldKeys;
		TWeakPtr<SWidget> HoverTarget;
		TWeakPtr<SWidget> PressTarget;
		TOptional<NeoSlateTree::FNode> StepTarget;
		FVector2D LastCursor = FVector2D::ZeroVector;
		FVector2D DragStart = FVector2D::ZeroVector;
		FVector2D DragEnd = FVector2D::ZeroVector;
		int32 TypeIndex = 0;
		bool bDone = false;
		bool bOk = false;
		FString Status;
		FString Message;
		FTSTicker::FDelegateHandle TickHandle;
		TSharedPtr<UE::NeoStack::Lua::FAwaitContinuation> Continuation;

		bool Tick(float);
		void Finish(bool bInOk, const FString& InStatus, const FString& InMessage);
		void ReleaseAll();

	private:
		bool Snapshot(const FUIStep& Step, NeoSlateTree::FSnapshot& Out, FString& Error);
		bool Resolve(const FUIStep& Step, const NeoSlateTree::FSelector& Selector, bool bRequireHitTestable, NeoSlateTree::FNode& OutNode, FString& OutStatus, FString& Error);
		bool Evaluate(const FUIStep& Step, const NeoSlateTree::FNode* Node, FString& Error);
		FPointerEvent MakePointer(const FVector2D& Position, const FKey& Effecting, float Wheel = 0.0f) const;
		bool PathToTarget(const TSharedPtr<SWidget>& Widget, FWidgetPath& OutPath, FString& Error) const;
		void MoveTo(const FVector2D& Position, const TSharedPtr<SWidget>& Widget);
		bool Press(const FVector2D& Position, const FKey& Button, const TSharedPtr<SWidget>& Widget, bool bDoubleClick, FString& Error);
		void Release(const FVector2D& Position, const FKey& Button);
		void SendChar(TCHAR Character);
		void SendKey(const FKey& Key, bool bDown);
		bool GuardPIE();
		void CompleteStep(bool bStepOk, const FString& StepStatus, const FString& StepMessage, const NeoSlateTree::FNode* Target);
	};

	TMap<int32, TSharedPtr<FUIScenario>>& UIActiveScenarios()
	{
		static TMap<int32, TSharedPtr<FUIScenario>> Map;
		return Map;
	}

	FDelegateHandle& UIEndPIEHandle()
	{
		static FDelegateHandle Handle;
		return Handle;
	}

	void UIEnsureEndPIEHook()
	{
		if (UIEndPIEHandle().IsValid())
		{
			return;
		}
		UIEndPIEHandle() = FEditorDelegates::EndPIE.AddLambda([](bool)
		{
			TArray<TSharedPtr<FUIScenario>> Active;
			UIActiveScenarios().GenerateValueArray(Active);
			for (const TSharedPtr<FUIScenario>& Scenario : Active)
			{
				Scenario->Finish(false, TEXT("pie_ended"), TEXT("The PIE session ended during the UI scenario."));
			}
		});
	}

	sol::table UIFail(sol::state_view Lua, const FString& Status, const FString& Message)
	{
		sol::table Result = Lua.create_table();
		Result["ok"] = false;
		Result["status"] = TCHAR_TO_UTF8(*Status);
		Result["message"] = TCHAR_TO_UTF8(*Message);
		return Result;
	}

	bool UIHas(const sol::table& Opts, const char* Key)
	{
		const sol::object Value = Opts[Key];
		return Value.valid() && Value != sol::lua_nil;
	}

	bool UIReadNumber(const sol::table& Opts, const char* Key, double Min, double Max, double& InOut, FString& Error)
	{
		if (!UIHas(Opts, Key))
		{
			return true;
		}
		const sol::object Value = Opts[Key];
		if (!Value.is<double>())
		{
			Error = FString::Printf(TEXT("%s must be a number."), UTF8_TO_TCHAR(Key));
			return false;
		}
		const double V = Value.as<double>();
		if (!FMath::IsFinite(V) || V < Min || V > Max)
		{
			Error = FString::Printf(TEXT("%s must be between %g and %g."), UTF8_TO_TCHAR(Key), Min, Max);
			return false;
		}
		InOut = V;
		return true;
	}

	bool UIParseSelector(const sol::object& Obj, NeoSlateTree::FSelector& Out, FString& Error)
	{
		if (!Obj.valid() || Obj == sol::lua_nil)
		{
			return true;
		}
		if (!Obj.is<sol::table>())
		{
			Error = TEXT("selector must be a table.");
			return false;
		}
		const sol::table T = Obj.as<sol::table>();
		Out.Type = NeoLuaStr::ToFString(T.get_or<std::string>("type", ""));
		Out.Text = NeoLuaStr::ToFString(T.get_or<std::string>("text", ""));
		Out.TextContains = NeoLuaStr::ToFString(T.get_or<std::string>("text_contains", ""));
		Out.Umg = NeoLuaStr::ToFString(T.get_or<std::string>("umg", ""));
		Out.UserWidget = NeoLuaStr::ToFString(T.get_or<std::string>("user_widget", ""));
		Out.Path = NeoLuaStr::ToFString(T.get_or<std::string>("path", ""));
		double Index = 0.0;
		if (!UIReadNumber(T, "index", 1, 100000, Index, Error))
		{
			return false;
		}
		if (UIHas(T, "index"))
		{
			Out.Index = static_cast<int32>(Index);
		}
		const sol::object Hidden = T["allow_hidden"];
		Out.bAllowHidden = Hidden.is<bool>() && Hidden.as<bool>();
		return true;
	}

	bool UIParseButton(const FString& Name, FKey& Out)
	{
		const FString Lower = Name.ToLower();
		if (Lower.IsEmpty() || Lower == TEXT("left")) { Out = EKeys::LeftMouseButton; return true; }
		if (Lower == TEXT("right")) { Out = EKeys::RightMouseButton; return true; }
		if (Lower == TEXT("middle")) { Out = EKeys::MiddleMouseButton; return true; }
		const FKey Key = FKey(FName(*Name));
		if (Key.IsValid() && Key.IsMouseButton())
		{
			Out = Key;
			return true;
		}
		return false;
	}

	bool UIParseStep(const sol::table& T, int32 Index, FUIStep& Out, FString& Error)
	{
		Out.Op = NeoLuaStr::ToFString(T.get_or<std::string>("op", "")).ToLower();
		static const TCHAR* const Ops[] = { TEXT("snapshot"), TEXT("wait_for"), TEXT("assert"), TEXT("move"), TEXT("click"),
			TEXT("double_click"), TEXT("press"), TEXT("release"), TEXT("drag"), TEXT("scroll"), TEXT("type"), TEXT("key"), TEXT("wait_frames") };
		bool bKnown = false;
		for (const TCHAR* Op : Ops) bKnown |= Out.Op == Op;
		if (!bKnown)
		{
			Error = FString::Printf(TEXT("steps[%d]: unknown op '%s'."), Index, *Out.Op);
			return false;
		}
		if (!UIParseSelector(T["selector"], Out.Selector, Error))
		{
			Error = FString::Printf(TEXT("steps[%d]: %s"), Index, *Error);
			return false;
		}
		if (UIHas(T, "to"))
		{
			const sol::object To = T["to"];
			if (!To.is<sol::table>())
			{
				Error = FString::Printf(TEXT("steps[%d]: to must be {selector=...} or {x=,y=}."), Index);
				return false;
			}
			const sol::table ToT = To.as<sol::table>();
			if (UIHas(ToT, "selector"))
			{
				if (!UIParseSelector(ToT["selector"], Out.ToSelector, Error)) return false;
			}
			else
			{
				double X = 0.0, Y = 0.0;
				if (!UIReadNumber(ToT, "x", -100000, 100000, X, Error) || !UIReadNumber(ToT, "y", -100000, 100000, Y, Error)) return false;
				Out.ToPoint = FVector2D(X, Y);
			}
		}
		if (UIHas(T, "offset"))
		{
			const sol::object Off = T["offset"];
			if (Off.is<sol::table>())
			{
				double X = 0.0, Y = 0.0;
				const sol::table OffT = Off.as<sol::table>();
				if (!UIReadNumber(OffT, "x", -10000, 10000, X, Error) || !UIReadNumber(OffT, "y", -10000, 10000, Y, Error)) return false;
				Out.Offset = FVector2D(X, Y);
			}
		}
		Out.Condition = NeoLuaStr::ToFString(T.get_or<std::string>("condition", "")).ToLower();
		Out.Value = NeoLuaStr::ToFString(T.get_or<std::string>("value", ""));
		Out.Text = NeoLuaStr::ToFString(T.get_or<std::string>("text", ""));
		Out.Key = NeoLuaStr::ToFString(T.get_or<std::string>("key", ""));
		if (!UIParseButton(NeoLuaStr::ToFString(T.get_or<std::string>("button", "")), Out.Button))
		{
			Error = FString::Printf(TEXT("steps[%d]: unknown mouse button."), Index);
			return false;
		}
		double D = Out.Delta;
		if (!UIReadNumber(T, "delta", -100, 100, D, Error)) return false;
		Out.Delta = D;
		D = Out.TimeoutFrames;
		if (!UIReadNumber(T, "timeout_frames", 1, 100000, D, Error)) return false;
		Out.TimeoutFrames = static_cast<int32>(D);
		D = Out.HoldFrames;
		if (!UIReadNumber(T, "hold_frames", 1, 600, D, Error)) return false;
		Out.HoldFrames = FMath::Max(UIDragMinHoldFrames, static_cast<int32>(D));
		D = Out.Frames;
		if (!UIReadNumber(T, "frames", 1, 6000, D, Error)) return false;
		Out.Frames = static_cast<int32>(D);
		D = Out.MaxDepth;
		if (!UIReadNumber(T, "max_depth", 1, 64, D, Error)) return false;
		Out.MaxDepth = static_cast<int32>(D);
		D = Out.MaxNodes;
		if (!UIReadNumber(T, "max_nodes", 1, 5000, D, Error)) return false;
		Out.MaxNodes = static_cast<int32>(D);

		const bool bNeedsSelector = Out.Op == TEXT("wait_for") || Out.Op == TEXT("assert") || Out.Op == TEXT("move")
			|| Out.Op == TEXT("click") || Out.Op == TEXT("double_click") || Out.Op == TEXT("press") || Out.Op == TEXT("drag")
			|| Out.Op == TEXT("scroll") || Out.Op == TEXT("type");
		if (bNeedsSelector && Out.Selector.IsEmpty())
		{
			Error = FString::Printf(TEXT("steps[%d]: op '%s' requires a selector."), Index, *Out.Op);
			return false;
		}
		if ((Out.Op == TEXT("wait_for") || Out.Op == TEXT("assert")) && Out.Condition.IsEmpty())
		{
			Error = FString::Printf(TEXT("steps[%d]: op '%s' requires a condition."), Index, *Out.Op);
			return false;
		}
		if (Out.Op == TEXT("drag") && Out.ToSelector.IsEmpty() && !Out.ToPoint.IsSet())
		{
			Error = FString::Printf(TEXT("steps[%d]: drag requires to={selector=...} or to={x=,y=}."), Index);
			return false;
		}
		if (Out.Op == TEXT("key"))
		{
			if (Out.Key.IsEmpty() || !FKey(FName(*Out.Key)).IsValid())
			{
				Error = FString::Printf(TEXT("steps[%d]: key '%s' is not a valid FKey name."), Index, *Out.Key);
				return false;
			}
		}
		if (Out.Op == TEXT("type") && Out.Text.IsEmpty())
		{
			Error = FString::Printf(TEXT("steps[%d]: type requires text."), Index);
			return false;
		}
		return true;
	}

	sol::table UINodeTable(sol::state_view Lua, const NeoSlateTree::FNode& Node)
	{
		sol::table T = Lua.create_table();
		T["id"] = TCHAR_TO_UTF8(*Node.Id);
		T["parent"] = TCHAR_TO_UTF8(*Node.ParentId);
		T["depth"] = Node.Depth;
		T["type"] = TCHAR_TO_UTF8(*Node.Type);
		T["visibility"] = TCHAR_TO_UTF8(*Node.Visibility);
		T["visible"] = Node.bVisible;
		T["enabled"] = Node.bEnabled;
		T["hit_testable"] = Node.bHitTestable;
		T["arranged"] = Node.bArranged;
		T["focused"] = Node.bFocused;
		sol::table G = Lua.create_table();
		G["x"] = Node.AbsolutePosition.X;
		G["y"] = Node.AbsolutePosition.Y;
		G["w"] = Node.AbsoluteSize.X;
		G["h"] = Node.AbsoluteSize.Y;
		T["geometry"] = G;
		if (Node.Text.IsSet()) T["text"] = TCHAR_TO_UTF8(*Node.Text.GetValue());
		if (Node.bPressed.IsSet()) T["pressed"] = Node.bPressed.GetValue();
		if (Node.bChecked.IsSet()) T["checked"] = Node.bChecked.GetValue();
		if (Node.Value.IsSet()) T["value"] = Node.Value.GetValue();
		if (!Node.UmgName.IsEmpty())
		{
			sol::table U = Lua.create_table();
			U["name"] = TCHAR_TO_UTF8(*Node.UmgName);
			U["class"] = TCHAR_TO_UTF8(*Node.UmgClass);
			U["label"] = TCHAR_TO_UTF8(*Node.UmgLabel);
			U["user_widget"] = TCHAR_TO_UTF8(*Node.UserWidgetClass);
			T["umg"] = U;
		}
		return T;
	}

	sol::table UISnapshotTable(sol::state_view Lua, const NeoSlateTree::FSnapshot& Snapshot)
	{
		sol::table T = Lua.create_table();
		sol::table Nodes = Lua.create_table();
		for (int32 I = 0; I < Snapshot.Nodes.Num(); ++I)
		{
			Nodes[I + 1] = UINodeTable(Lua, Snapshot.Nodes[I]);
		}
		T["nodes"] = Nodes;
		T["node_count"] = Snapshot.Nodes.Num();
		T["truncated"] = Snapshot.bTruncated;
		return T;
	}

	bool UIResolveContext(const TOptional<int32>& PIEInstance, UWorld*& OutWorld, UGameViewportClient*& OutClient, FWorldContext*& OutContext, FString& Status, FString& Error)
	{
		OutContext = UE::NeoStack::Playtest::ResolvePIEWorldContext(PIEInstance);
		OutWorld = OutContext ? OutContext->World() : nullptr;
		if (!OutWorld || !GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor() || GUnrealEd->ShouldEndPlayMap())
		{
			Status = TEXT("no_pie");
			Error = PIEInstance.IsSet()
				? FString::Printf(TEXT("No active PIE world found for pie_instance %d."), PIEInstance.GetValue())
				: FString(TEXT("No active Play In Editor session. Call playtest_start() first."));
			return false;
		}
		OutClient = OutContext->GameViewport;
		if (!OutClient || !OutClient->GetGameViewportWidget().IsValid())
		{
			Status = TEXT("no_viewport");
			Error = TEXT("The PIE instance has no game viewport widget.");
			return false;
		}
		return true;
	}

	bool FUIScenario::GuardPIE()
	{
		UWorld* W = World.Get();
		if (!W || !GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor() || GUnrealEd->ShouldEndPlayMap() || W->bIsTearingDown
			|| !Client.IsValid() || !Client->GetGameViewportWidget().IsValid())
		{
			Finish(false, TEXT("pie_ended"), TEXT("The PIE session ended during the UI scenario."));
			return false;
		}
		return true;
	}

	bool FUIScenario::Snapshot(const FUIStep& Step, NeoSlateTree::FSnapshot& Out, FString& Error)
	{
		return NeoSlateTree::Capture(Client.Get(), World.Get(), Step.MaxDepth, Step.MaxNodes, Out, Error);
	}

	bool FUIScenario::Resolve(const FUIStep& Step, const NeoSlateTree::FSelector& Selector, bool bRequireHitTestable, NeoSlateTree::FNode& OutNode, FString& OutStatus, FString& Error)
	{
		NeoSlateTree::FSnapshot Snap;
		if (!Snapshot(Step, Snap, Error))
		{
			OutStatus = TEXT("no_viewport");
			return false;
		}
		TArray<int32> Matches;
		NeoSlateTree::Match(Snap, Selector, Matches);
		if (Matches.Num() == 0)
		{
			OutStatus = TEXT("widget_not_found");
			Error = TEXT("No widget matched the selector.");
			return false;
		}
		if (Matches.Num() > 1)
		{
			OutStatus = TEXT("widget_ambiguous");
			Error = FString::Printf(TEXT("%d widgets matched the selector; add type, text, umg, path, or index."), Matches.Num());
			return false;
		}
		OutNode = Snap.Nodes[Matches[0]];
		if (bRequireHitTestable && !Selector.bAllowHidden && !OutNode.bHitTestable)
		{
			OutStatus = TEXT("widget_not_hit_testable");
			Error = FString::Printf(TEXT("Widget %s (%s) is not hit-testable; pass allow_hidden=true to force it."), *OutNode.Id, *OutNode.Type);
			return false;
		}
		return true;
	}

	bool FUIScenario::Evaluate(const FUIStep& Step, const NeoSlateTree::FNode* Node, FString& Error)
	{
		const FString& C = Step.Condition;
		if (C == TEXT("removed")) return Node == nullptr;
		if (!Node)
		{
			Error = TEXT("widget not found");
			return false;
		}
		if (C == TEXT("exists")) return true;
		if (C == TEXT("visible")) return Node->bVisible && Node->bArranged;
		if (C == TEXT("hidden")) return !(Node->bVisible && Node->bArranged);
		if (C == TEXT("enabled")) return Node->bEnabled;
		if (C == TEXT("disabled")) return !Node->bEnabled;
		if (C == TEXT("hit_testable")) return Node->bHitTestable;
		if (C == TEXT("focused")) return Node->bFocused;
		if (C == TEXT("pressed")) return Node->bPressed.IsSet() && Node->bPressed.GetValue();
		if (C == TEXT("checked")) return Node->bChecked.IsSet() && Node->bChecked.GetValue();
		if (C == TEXT("unchecked")) return Node->bChecked.IsSet() && !Node->bChecked.GetValue();
		if (C == TEXT("text_equals")) return Node->Text.IsSet() && Node->Text.GetValue() == Step.Value;
		if (C == TEXT("text_contains")) return Node->Text.IsSet() && Node->Text.GetValue().Contains(Step.Value, ESearchCase::CaseSensitive);
		if (C == TEXT("value_above")) return Node->Value.IsSet() && Node->Value.GetValue() > FCString::Atof(*Step.Value);
		if (C == TEXT("value_below")) return Node->Value.IsSet() && Node->Value.GetValue() < FCString::Atof(*Step.Value);
		Error = FString::Printf(TEXT("unknown condition '%s'"), *C);
		return false;
	}

	FPointerEvent FUIScenario::MakePointer(const FVector2D& Position, const FKey& Effecting, float Wheel) const
	{
		return FPointerEvent(0, Position, LastCursor, HeldButtons, Effecting, Wheel, FModifierKeysState());
	}

	// The path is built straight to the widget, so the OS cursor, window stacking and the editor's
	// click-to-capture overlay never intervene; empty pointer slots satisfy the event router.
	bool FUIScenario::PathToTarget(const TSharedPtr<SWidget>& Widget, FWidgetPath& OutPath, FString& Error) const
	{
		FWidgetPath Generated;
		if (!Widget.IsValid() || !FSlateApplication::Get().GeneratePathToWidgetUnchecked(Widget.ToSharedRef(), Generated))
		{
			Error = TEXT("The widget is no longer part of a window.");
			return false;
		}
		TArray<FWidgetAndPointer> WidgetsAndPointers;
		WidgetsAndPointers.Reserve(Generated.Widgets.Num());
		for (int32 Index = 0; Index < Generated.Widgets.Num(); ++Index)
		{
			WidgetsAndPointers.Emplace(Generated.Widgets[Index], TOptional<FVirtualPointerPosition>());
		}
		OutPath = FWidgetPath(WidgetsAndPointers);
		return OutPath.IsValid();
	}

	void FUIScenario::MoveTo(const FVector2D& Position, const TSharedPtr<SWidget>& Widget)
	{
		FSlateApplication& App = FSlateApplication::Get();
		const TSharedPtr<FSlateUser> User = App.GetCursorUser();
		if (User.IsValid() && User->HasAnyCapture())
		{
			App.ProcessMouseMoveEvent(MakePointer(Position, EKeys::Invalid), false);
		}
		else
		{
			FWidgetPath Path;
			FString Ignored;
			if (PathToTarget(Widget, Path, Ignored))
			{
				App.RoutePointerMoveEvent(Path, MakePointer(Position, EKeys::Invalid), false);
			}
		}
		HoverTarget = Widget;
		LastCursor = Position;
	}

	bool FUIScenario::Press(const FVector2D& Position, const FKey& Button, const TSharedPtr<SWidget>& Widget, bool bDoubleClick, FString& Error)
	{
		FWidgetPath Path;
		if (!PathToTarget(Widget, Path, Error))
		{
			return false;
		}
		bPressedPointer = true;
		HeldButtons.Add(Button);
		PressTarget = Widget;
		if (bDoubleClick)
		{
			FSlateApplication::Get().RoutePointerDoubleClickEvent(Path, MakePointer(Position, Button));
		}
		else
		{
			FSlateApplication::Get().RoutePointerDownEvent(Path, MakePointer(Position, Button));
		}
		LastCursor = Position;
		return true;
	}

	void FUIScenario::Release(const FVector2D& Position, const FKey& Button)
	{
		HeldButtons.Remove(Button);
		FSlateApplication& App = FSlateApplication::Get();
		const TSharedPtr<FSlateUser> User = App.GetCursorUser();
		if (User.IsValid() && User->HasAnyCapture())
		{
			App.ProcessMouseButtonUpEvent(MakePointer(Position, Button));
		}
		else
		{
			FWidgetPath Path;
			FString Ignored;
			if (PathToTarget(PressTarget.Pin(), Path, Ignored) || PathToTarget(HoverTarget.Pin(), Path, Ignored))
			{
				App.RoutePointerUpEvent(Path, MakePointer(Position, Button));
			}
		}
		if (HeldButtons.Num() == 0)
		{
			PressTarget.Reset();
		}
		LastCursor = Position;
	}

	void FUIScenario::SendKey(const FKey& Key, bool bDown)
	{
		FSlateApplication& App = FSlateApplication::Get();
		const uint32 KeyCode = 0;
		const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, KeyCode);
		if (bDown)
		{
			HeldKeys.Add(Key);
			App.ProcessKeyDownEvent(Event);
		}
		else
		{
			HeldKeys.Remove(Key);
			App.ProcessKeyUpEvent(Event);
		}
	}

	void FUIScenario::SendChar(TCHAR Character)
	{
		FSlateApplication& App = FSlateApplication::Get();
		if (Character == TEXT('\n') || Character == TEXT('\r'))
		{
			SendKey(EKeys::Enter, true);
			SendKey(EKeys::Enter, false);
			return;
		}
		if (Character == TEXT('\t'))
		{
			SendKey(EKeys::Tab, true);
			SendKey(EKeys::Tab, false);
			return;
		}
		if (Character == TEXT('\b'))
		{
			SendKey(EKeys::BackSpace, true);
			SendKey(EKeys::BackSpace, false);
			return;
		}
		App.ProcessKeyCharEvent(FCharacterEvent(Character, FModifierKeysState(), 0, false));
	}

	void FUIScenario::ReleaseAll()
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}
		TArray<FKey> Held = HeldButtons.Array();
		for (const FKey& Button : Held)
		{
			ReleasedButtons.Add(Button.ToString());
			Release(LastCursor, Button);
		}
		for (const FKey& Key : HeldKeys.Array())
		{
			ReleasedButtons.Add(Key.ToString());
			SendKey(Key, false);
		}
		// Capture owned by the game before the scenario (mouse-look viewports) must survive a read-only scenario.
		const TSharedPtr<FSlateUser> User = FSlateApplication::Get().GetCursorUser();
		if (bPressedPointer && User.IsValid())
		{
			User->ReleaseAllCapture();
		}
	}

	void FUIScenario::Finish(bool bInOk, const FString& InStatus, const FString& InMessage)
	{
		if (bDone)
		{
			return;
		}
		bDone = true;
		bOk = bInOk;
		Status = InStatus;
		Message = InMessage;
		ReleaseAll();
		if (TickHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
			TickHandle.Reset();
		}
		UIActiveScenarios().Remove(ResolvedInstance);
		if (Continuation.IsValid())
		{
			const TSharedPtr<FUIScenario> Self = AsShared();
			const TSharedPtr<UE::NeoStack::Lua::FAwaitContinuation> Cont = Continuation;
			Continuation.Reset();
			(*Cont)([Self](lua_State* CoroL) -> int
			{
				sol::state_view Lua(CoroL);
				sol::table Result = Lua.create_table();
				Result["ok"] = Self->bOk;
				Result["status"] = TCHAR_TO_UTF8(*Self->Status);
				Result["message"] = TCHAR_TO_UTF8(*Self->Message);
				Result["pie_instance"] = Self->ResolvedInstance;
				Result["world"] = TCHAR_TO_UTF8(*Self->WorldName);
				Result["net_mode"] = TCHAR_TO_UTF8(*Self->NetMode);
				Result["step_count"] = Self->Steps.Num();
				Result["completed_steps"] = Self->Results.Num();
				Result["elapsed_frames"] = Self->TotalFrames;
				Result["elapsed_seconds"] = FPlatformTime::Seconds() - Self->StartWall;
				Result["cursor_untouched"] = true;
				sol::table Released = Lua.create_table();
				for (int32 I = 0; I < Self->ReleasedButtons.Num(); ++I)
				{
					Released[I + 1] = TCHAR_TO_UTF8(*Self->ReleasedButtons[I]);
				}
				Result["released_buttons"] = Released;
				sol::table StepsT = Lua.create_table();
				for (int32 I = 0; I < Self->Results.Num(); ++I)
				{
					const FUIStepResult& R = Self->Results[I];
					sol::table S = Lua.create_table();
					S["index"] = R.Index;
					S["op"] = TCHAR_TO_UTF8(*R.Op);
					S["ok"] = R.bOk;
					S["status"] = TCHAR_TO_UTF8(*R.Status);
					S["message"] = TCHAR_TO_UTF8(*R.Message);
					S["frames"] = R.Frames;
					if (R.Target.IsSet()) S["target"] = UINodeTable(Lua, R.Target.GetValue());
					if (R.Snapshot.IsSet()) S["snapshot"] = UISnapshotTable(Lua, R.Snapshot.GetValue());
					StepsT[I + 1] = S;
				}
				Result["steps"] = StepsT;
				Result.push();
				return 1;
			});
		}
	}

	void FUIScenario::CompleteStep(bool bStepOk, const FString& StepStatus, const FString& StepMessage, const NeoSlateTree::FNode* Target)
	{
		FUIStepResult R;
		R.Index = StepIndex + 1;
		R.Op = Steps[StepIndex].Op;
		R.bOk = bStepOk;
		R.Status = StepStatus;
		R.Message = StepMessage;
		R.Frames = StepFrames;
		if (Target) R.Target = *Target; else if (StepTarget.IsSet()) R.Target = StepTarget.GetValue();
		StepTarget.Reset();
		Results.Add(MoveTemp(R));
		if (!bStepOk && bStopOnError)
		{
			Finish(false, StepStatus, FString::Printf(TEXT("Step %d (%s) failed: %s"), StepIndex + 1, *Steps[StepIndex].Op, *StepMessage));
			return;
		}
		++StepIndex;
		Phase = 0;
		PhaseFrames = 0;
		StepFrames = 0;
		TypeIndex = 0;
		if (StepIndex >= Steps.Num())
		{
			bool bAllOk = true;
			for (const FUIStepResult& Done : Results) bAllOk &= Done.bOk;
			Finish(bAllOk, bAllOk ? TEXT("ok") : TEXT("step_failed"), FString::Printf(TEXT("%d step(s) completed."), Results.Num()));
		}
	}

	bool FUIScenario::Tick(float)
	{
		if (bDone)
		{
			return false;
		}
		if (!GuardPIE())
		{
			return false;
		}
		++TotalFrames;
		++StepFrames;
		++PhaseFrames;
		if (FPlatformTime::Seconds() - StartWall > TimeoutSeconds)
		{
			Finish(false, TEXT("timeout"), FString::Printf(TEXT("Scenario exceeded %g seconds at step %d."), TimeoutSeconds, StepIndex + 1));
			return false;
		}
		if (StepIndex >= Steps.Num())
		{
			Finish(true, TEXT("ok"), TEXT("No steps."));
			return false;
		}
		const FUIStep& Step = Steps[StepIndex];
		FString StepStatus;
		FString Error;
		NeoSlateTree::FNode Node;

		if (Step.Op == TEXT("snapshot"))
		{
			NeoSlateTree::FSnapshot Snap;
			if (!Snapshot(Step, Snap, Error))
			{
				CompleteStep(false, TEXT("no_viewport"), Error, nullptr);
				return !bDone;
			}
			FUIStepResult R;
			R.Index = StepIndex + 1;
			R.Op = Step.Op;
			R.bOk = true;
			R.Status = TEXT("ok");
			R.Frames = StepFrames;
			R.Snapshot = MoveTemp(Snap);
			Results.Add(MoveTemp(R));
			++StepIndex;
			Phase = 0; PhaseFrames = 0; StepFrames = 0;
			if (StepIndex >= Steps.Num())
			{
				bool bAllOk = true;
				for (const FUIStepResult& Done : Results) bAllOk &= Done.bOk;
				Finish(bAllOk, bAllOk ? TEXT("ok") : TEXT("step_failed"), FString::Printf(TEXT("%d step(s) completed."), Results.Num()));
			}
			return !bDone;
		}
		if (Step.Op == TEXT("wait_frames"))
		{
			if (StepFrames >= Step.Frames)
			{
				CompleteStep(true, TEXT("ok"), FString::Printf(TEXT("Waited %d frame(s)."), Step.Frames), nullptr);
			}
			return !bDone;
		}
		if (Step.Op == TEXT("wait_for") || Step.Op == TEXT("assert"))
		{
			NeoSlateTree::FSnapshot Snap;
			if (!Snapshot(Step, Snap, Error))
			{
				CompleteStep(false, TEXT("no_viewport"), Error, nullptr);
				return !bDone;
			}
			TArray<int32> Matches;
			NeoSlateTree::Match(Snap, Step.Selector, Matches);
			const NeoSlateTree::FNode* Found = Matches.Num() == 1 ? &Snap.Nodes[Matches[0]] : nullptr;
			FString EvalError;
			const bool bPass = Matches.Num() <= 1 && Evaluate(Step, Found, EvalError);
			if (bPass)
			{
				CompleteStep(true, TEXT("ok"), FString::Printf(TEXT("Condition '%s' met."), *Step.Condition), Found);
			}
			else if (Step.Op == TEXT("assert"))
			{
				CompleteStep(false, TEXT("assert_failed"), Matches.Num() > 1
					? FString::Printf(TEXT("%d widgets matched; condition needs exactly one."), Matches.Num())
					: FString::Printf(TEXT("Condition '%s' not met%s."), *Step.Condition, EvalError.IsEmpty() ? TEXT("") : *(TEXT(": ") + EvalError)), Found);
			}
			else if (StepFrames >= Step.TimeoutFrames)
			{
				CompleteStep(false, TEXT("timeout"), FString::Printf(TEXT("Condition '%s' not met within %d frames."), *Step.Condition, Step.TimeoutFrames), Found);
			}
			return !bDone;
		}
		if (Step.Op == TEXT("key"))
		{
			const FKey Key = FKey(FName(*Step.Key));
			if (Phase == 0)
			{
				SendKey(Key, true);
				Phase = 1;
			}
			else
			{
				SendKey(Key, false);
				CompleteStep(true, TEXT("ok"), FString::Printf(TEXT("Key %s pressed and released."), *Step.Key), nullptr);
			}
			return !bDone;
		}
		if (Step.Op == TEXT("release"))
		{
			Release(LastCursor, Step.Button);
			CompleteStep(true, TEXT("ok"), TEXT("Button released."), nullptr);
			return !bDone;
		}

		if (Phase == 0)
		{
			if (!Resolve(Step, Step.Selector, Step.Op != TEXT("type"), Node, StepStatus, Error))
			{
				CompleteStep(false, StepStatus, Error, nullptr);
				return !bDone;
			}
			StepTarget = Node;
			const FVector2D Point = Node.Center() + Step.Offset;
			const TSharedPtr<SWidget> Target = Node.Widget.Pin();
			if (!Target.IsValid())
			{
				CompleteStep(false, TEXT("widget_detached"), TEXT("The widget was released before the step ran."), &Node);
				return !bDone;
			}
			if (Step.Op == TEXT("move"))
			{
				MoveTo(Point, Target);
				CompleteStep(true, TEXT("ok"), TEXT("Pointer moved."), &Node);
				return !bDone;
			}
			if (Step.Op == TEXT("scroll"))
			{
				MoveTo(Point, Target);
				FWidgetPath Path;
				if (!PathToTarget(Target, Path, Error))
				{
					CompleteStep(false, TEXT("widget_detached"), Error, &Node);
					return !bDone;
				}
				FSlateApplication::Get().RouteMouseWheelOrGestureEvent(Path, MakePointer(Point, EKeys::MouseWheelAxis, static_cast<float>(Step.Delta)), nullptr);
				CompleteStep(true, TEXT("ok"), FString::Printf(TEXT("Scrolled %g."), Step.Delta), &Node);
				return !bDone;
			}
			if (Step.Op == TEXT("type"))
			{
				MoveTo(Point, Target);
				FSlateApplication::Get().SetUserFocus(0, Target, EFocusCause::SetDirectly);
				Phase = 1;
				return !bDone;
			}
			MoveTo(Point, Target);
			if (!Press(Point, Step.Button, Target, Step.Op == TEXT("double_click"), Error))
			{
				CompleteStep(false, TEXT("widget_detached"), Error, &Node);
				return !bDone;
			}
			if (Step.Op == TEXT("press"))
			{
				CompleteStep(true, TEXT("ok"), TEXT("Button held."), &Node);
				return !bDone;
			}
			if (Step.Op == TEXT("drag"))
			{
				DragStart = Point;
				if (Step.ToPoint.IsSet())
				{
					DragEnd = Step.ToPoint.GetValue();
				}
				else
				{
					NeoSlateTree::FNode ToNode;
					if (!Resolve(Step, Step.ToSelector, false, ToNode, StepStatus, Error))
					{
						Release(Point, Step.Button);
						CompleteStep(false, StepStatus, TEXT("drag destination: ") + Error, &Node);
						return !bDone;
					}
					DragEnd = ToNode.Center();
				}
			}
			Phase = 1;
			PhaseFrames = 0;
			return !bDone;
		}

		if (Step.Op == TEXT("click") || Step.Op == TEXT("double_click"))
		{
			Release(LastCursor, Step.Button);
			CompleteStep(true, TEXT("ok"), TEXT("Clicked."), nullptr);
			return !bDone;
		}
		if (Step.Op == TEXT("type"))
		{
			if (TypeIndex < Step.Text.Len())
			{
				SendChar(Step.Text[TypeIndex++]);
			}
			else
			{
				CompleteStep(true, TEXT("ok"), FString::Printf(TEXT("Typed %d character(s)."), Step.Text.Len()), nullptr);
			}
			return !bDone;
		}
		if (Step.Op == TEXT("drag"))
		{
			if (Phase == 1)
			{
				if (PhaseFrames >= Step.HoldFrames)
				{
					const FVector2D Dir = (DragEnd - DragStart).GetSafeNormal();
					MoveTo(DragStart + Dir * (FSlateApplication::Get().GetDragTriggerDistance() * 1.5f + 1.0f), PressTarget.Pin());
					Phase = 2;
				}
			}
			else if (Phase == 2)
			{
				MoveTo((DragStart + DragEnd) * 0.5, PressTarget.Pin());
				Phase = 3;
			}
			else if (Phase == 3)
			{
				MoveTo(DragEnd, PressTarget.Pin());
				Phase = 4;
			}
			else
			{
				Release(DragEnd, Step.Button);
				CompleteStep(true, TEXT("ok"), TEXT("Dragged."), nullptr);
			}
			return !bDone;
		}
		CompleteStep(false, TEXT("internal"), TEXT("Unhandled step phase."), nullptr);
		return !bDone;
	}

	int PlaytestUILuaCFunc(lua_State* L)
	{
		sol::state_view Lua(L);
		if (lua_gettop(L) < 1 || !lua_istable(L, 1))
		{
			UIFail(Lua, TEXT("invalid_request"), TEXT("playtest_ui requires an options table with steps.")).push();
			return 1;
		}
		sol::table Opts(L, 1);
		TSharedPtr<FUIScenario> Scenario = MakeShared<FUIScenario>();
		FString Error;
		if (!NeoPlaytestSel::ReadPIEInstance(Opts, Scenario->PIEInstance, Error))
		{
			UIFail(Lua, TEXT("invalid_request"), Error).push();
			return 1;
		}
		double Timeout = UIDefaultTimeoutSeconds;
		if (!UIReadNumber(Opts, "timeout", 0.1, 120.0, Timeout, Error))
		{
			UIFail(Lua, TEXT("invalid_request"), Error).push();
			return 1;
		}
		Scenario->TimeoutSeconds = Timeout;
		const sol::object StopObj = Opts["stop_on_error"];
		if (StopObj.is<bool>()) Scenario->bStopOnError = StopObj.as<bool>();
		const sol::object StepsObj = Opts["steps"];
		if (!StepsObj.is<sol::table>())
		{
			UIFail(Lua, TEXT("invalid_request"), TEXT("steps must be an array of step tables.")).push();
			return 1;
		}
		const sol::table StepsT = StepsObj.as<sol::table>();
		for (size_t I = 1; I <= StepsT.size(); ++I)
		{
			const sol::object StepObj = StepsT[I];
			if (!StepObj.is<sol::table>())
			{
				UIFail(Lua, TEXT("invalid_request"), FString::Printf(TEXT("steps[%d] must be a table."), static_cast<int32>(I))).push();
				return 1;
			}
			if (Scenario->Steps.Num() >= UIMaxSteps)
			{
				UIFail(Lua, TEXT("invalid_request"), FString::Printf(TEXT("At most %d steps are allowed."), UIMaxSteps)).push();
				return 1;
			}
			FUIStep Step;
			if (!UIParseStep(StepObj.as<sol::table>(), static_cast<int32>(I), Step, Error))
			{
				UIFail(Lua, TEXT("invalid_request"), Error).push();
				return 1;
			}
			Scenario->Steps.Add(MoveTemp(Step));
		}
		if (Scenario->Steps.Num() == 0)
		{
			UIFail(Lua, TEXT("invalid_request"), TEXT("steps must contain at least one step.")).push();
			return 1;
		}

		UWorld* World = nullptr;
		UGameViewportClient* Client = nullptr;
		FWorldContext* Context = nullptr;
		FString Status;
		if (!UIResolveContext(Scenario->PIEInstance, World, Client, Context, Status, Error))
		{
			UIFail(Lua, Status, Error).push();
			return 1;
		}
		Scenario->ResolvedInstance = Context->PIEInstance;
		if (UIActiveScenarios().Contains(Scenario->ResolvedInstance))
		{
			UIFail(Lua, TEXT("busy"), TEXT("A UI scenario is already running for this PIE instance.")).push();
			return 1;
		}
		const TSharedPtr<SViewport> Viewport = Client->GetGameViewportWidget();
		const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(Viewport.ToSharedRef());
		if (!Window.IsValid())
		{
			UIFail(Lua, TEXT("no_viewport"), TEXT("The PIE viewport is not inside a Slate window.")).push();
			return 1;
		}
		Scenario->World = World;
		Scenario->Client = Client;
		Scenario->Window = Window;
		Scenario->WorldName = World->GetName();
		Scenario->NetMode = NeoPlaytestSel::NetModeName(World->GetNetMode());
		Scenario->StartWall = FPlatformTime::Seconds();

		return UE::NeoStack::Lua::AwaitAsync(L, [Scenario](UE::NeoStack::Lua::FAwaitContinuation Continuation)
		{
			Scenario->Continuation = MakeShared<UE::NeoStack::Lua::FAwaitContinuation>(MoveTemp(Continuation));
			UIActiveScenarios().Add(Scenario->ResolvedInstance, Scenario);
			UIEnsureEndPIEHook();
			Scenario->TickHandle = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateSP(Scenario.ToSharedRef(), &FUIScenario::Tick), 0.0f);
		});
	}
}

static TArray<FLuaFunctionDoc> PlaytestUIDocs = {
	{ TEXT("playtest_ui_snapshot(opts?)"),
	  TEXT("Walk the live Slate tree of one PIE viewport: native widgets and UMG widgets with type, visibility, hit-testability, geometry, text, pressed/checked/value state and focus. opts: {pie_instance=0, max_depth=24, max_nodes=800, selector={type=, text=, text_contains=, umg=, user_widget=, path=, index=}}. With a selector returns only matches."),
	  TEXT("table") },
	{ TEXT("playtest_ui(opts)"),
	  TEXT("Run UI steps against one PIE viewport, one phase per editor tick, and return when done. opts: {pie_instance=0, timeout=10, stop_on_error=true, steps={{op='wait_for'|'assert'|'move'|'click'|'double_click'|'press'|'release'|'drag'|'scroll'|'type'|'key'|'snapshot'|'wait_frames', selector={...}, condition='exists|removed|visible|hidden|enabled|disabled|hit_testable|focused|pressed|checked|unchecked|text_equals|text_contains|value_above|value_below', value=, text=, key=, to={selector=}|{x=,y=}, delta=, button='left', offset={x=,y=}, timeout_frames=120, hold_frames=10, frames=1}}}. Events route straight to the widget path; the OS cursor is never moved, and held buttons are released on every exit, including PIE ending."),
	  TEXT("table") },
};

REGISTER_LUA_BINDING(PlaytestUI, PlaytestUIDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("playtest_ui_snapshot", [](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		TOptional<int32> PIEInstance;
		double MaxDepth = UIDefaultMaxDepth;
		double MaxNodes = UIDefaultMaxNodes;
		NeoSlateTree::FSelector Selector;
		FString Error;
		if (OptsOpt.has_value())
		{
			const sol::table Opts = OptsOpt.value();
			if (!NeoPlaytestSel::ReadPIEInstance(Opts, PIEInstance, Error)
				|| !UIReadNumber(Opts, "max_depth", 1, 64, MaxDepth, Error)
				|| !UIReadNumber(Opts, "max_nodes", 1, 5000, MaxNodes, Error)
				|| !UIParseSelector(Opts["selector"], Selector, Error))
			{
				return UIFail(LuaView, TEXT("invalid_request"), Error);
			}
		}
		UWorld* World = nullptr;
		UGameViewportClient* Client = nullptr;
		FWorldContext* Context = nullptr;
		FString Status;
		if (!UIResolveContext(PIEInstance, World, Client, Context, Status, Error))
		{
			return UIFail(LuaView, Status, Error);
		}
		NeoSlateTree::FSnapshot Snap;
		if (!NeoSlateTree::Capture(Client, World, static_cast<int32>(MaxDepth), static_cast<int32>(MaxNodes), Snap, Error))
		{
			return UIFail(LuaView, TEXT("no_viewport"), Error);
		}
		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["status"] = "ok";
		Result["pie_instance"] = Context->PIEInstance;
		Result["world"] = TCHAR_TO_UTF8(*World->GetName());
		Result["net_mode"] = TCHAR_TO_UTF8(NeoPlaytestSel::NetModeName(World->GetNetMode()));
		if (Selector.IsEmpty())
		{
			Result["snapshot"] = UISnapshotTable(LuaView, Snap);
			Result["node_count"] = Snap.Nodes.Num();
			Result["truncated"] = Snap.bTruncated;
			Result["message"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("Captured %d widget(s)."), Snap.Nodes.Num()));
			return Result;
		}
		TArray<int32> Matches;
		NeoSlateTree::Match(Snap, Selector, Matches);
		sol::table MatchesT = LuaView.create_table();
		for (int32 I = 0; I < Matches.Num(); ++I)
		{
			MatchesT[I + 1] = UINodeTable(LuaView, Snap.Nodes[Matches[I]]);
		}
		Result["matches"] = MatchesT;
		Result["match_count"] = Matches.Num();
		if (Matches.Num() == 0)
		{
			Result["ok"] = false;
			Result["status"] = "widget_not_found";
			Result["message"] = "No widget matched the selector.";
		}
		else if (Matches.Num() > 1)
		{
			Result["ok"] = false;
			Result["status"] = "widget_ambiguous";
			Result["message"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("%d widgets matched the selector; add type, text, umg, path, or index."), Matches.Num()));
		}
		else
		{
			Result["match"] = MatchesT[1];
			Result["message"] = "Selector matched one widget.";
		}
		return Result;
	});

	lua_State* L = Lua.lua_state();
	lua_pushcclosure(L, &PlaytestUILuaCFunc, 0);
	lua_setglobal(L, "playtest_ui");
});
