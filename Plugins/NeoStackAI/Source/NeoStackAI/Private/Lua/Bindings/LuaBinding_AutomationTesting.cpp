// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"
#include "Misc/AutomationTest.h"
#include "IAutomationControllerModule.h"
#include "IAutomationControllerManager.h"
#include "IAutomationReport.h"
#include "AutomationControllerSettings.h"
#include "AutomationTestExcludelist.h"


#include "Containers/Ticker.h"
#include "Misc/App.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// ─── Documentation ───

static TArray<FLuaFunctionDoc> AutomationTestingDocs = {
	{ TEXT("test_list(filter?, tags?, flags?)"), TEXT("List registered automation tests with optional prefix/tag/flag filters"), TEXT("table[]") },
	{ TEXT("test_find(pattern)"), TEXT("Search tests by name pattern (substring, case-insensitive)"), TEXT("table[]") },
	{ TEXT("test_run(test_names_or_filter, opts?)"), TEXT("Queue local automation tests asynchronously — opts: passes, flags, timeout (seconds, includes discovery). Returns pending until worker discovery completes; poll test_is_running and test_get_summary. wait=true is refused because native tests require normal editor ticks."), TEXT("{started, pending, status, test_count, error?}") },
	{ TEXT("test_stop()"), TEXT("Cancel queued discovery and stop currently running automation tests"), TEXT("bool") },
	{ TEXT("test_is_running()"), TEXT("Check whether automation discovery or execution is active"), TEXT("bool") },
	{ TEXT("test_get_results(filter_state?)"), TEXT("Get results from last run — filter: All, Pass, Fail, InProcess, NotRun, Skipped"), TEXT("table[]") },
	{ TEXT("test_get_summary()"), TEXT("Get summary of the last test run (total, passed, failed, skipped, duration, has_errors, has_warnings)"), TEXT("table") },
	{ TEXT("test_export_report()"), TEXT("Export the automation report to the default log directory"), TEXT("bool") },
	{ TEXT("test_exclude(test_name, opts?)"), TEXT("Add a test to the exclude list — opts: reason, rhis, warn"), TEXT("bool") },
	{ TEXT("test_unexclude(test_name)"), TEXT("Remove a test from the exclude list"), TEXT("bool") },
	{ TEXT("test_is_excluded(test_name)"), TEXT("Check if a test is in the exclude list"), TEXT("{excluded, reason, warn}") },
	{ TEXT("test_clear_reports()"), TEXT("Clear all accumulated automation test reports"), TEXT("bool") },
	{ TEXT("test_list_excludes()"), TEXT("List all entries in the automation test exclude list"), TEXT("table[]") },
	{ TEXT("test_get_settings()"), TEXT("Read automation controller settings"), TEXT("table") },
	{ TEXT("test_set_settings(params)"), TEXT("Update automation controller settings"), TEXT("bool") },
	{ TEXT("test_get_enabled()"), TEXT("Get list of currently enabled test names and count"), TEXT("{names, count}") },
	{ TEXT("test_set_flags(flags)"), TEXT("Set which test flags to request from workers"), TEXT("bool") },
	{ TEXT("test_set_dev_dir(include)"), TEXT("Include or exclude developer content directories from tests"), TEXT("bool") },
	{ TEXT("test_get_report_path()"), TEXT("Get the automation report output directory path"), TEXT("string") },
};

// ─── Helpers ───

static IAutomationControllerManagerPtr GetAutomationController()
{
	IAutomationControllerModule* Module = FModuleManager::LoadModulePtr<IAutomationControllerModule>("AutomationController");
	if (!Module)
	{
		return nullptr;
	}
	return Module->GetAutomationController();
}

static FString AutomationStateToStr(EAutomationState State)
{
	switch (State)
	{
	case EAutomationState::NotRun:    return TEXT("NotRun");
	case EAutomationState::InProcess: return TEXT("InProcess");
	case EAutomationState::Fail:      return TEXT("Fail");
	case EAutomationState::Success:   return TEXT("Success");
	case EAutomationState::Skipped:   return TEXT("Skipped");
	default:                          return TEXT("Unknown");
	}
}

static FString ControllerStateToStr(EAutomationControllerModuleState::Type State)
{
	switch (State)
	{
	case EAutomationControllerModuleState::Ready:    return TEXT("Ready");
	case EAutomationControllerModuleState::Running:  return TEXT("Running");
	case EAutomationControllerModuleState::Disabled: return TEXT("Disabled");
	default:                                         return TEXT("Unknown");
	}
}

static bool AutomationTesting_MatchesStateFilter(const FString& FilterState, EAutomationState State)
{
	if (FilterState.Equals(TEXT("All"), ESearchCase::IgnoreCase))
	{
		return true;
	}
	if (FilterState.Equals(TEXT("Pass"), ESearchCase::IgnoreCase))
	{
		return State == EAutomationState::Success;
	}
	if (FilterState.Equals(TEXT("Fail"), ESearchCase::IgnoreCase))
	{
		return State == EAutomationState::Fail;
	}
	if (FilterState.Equals(TEXT("InProcess"), ESearchCase::IgnoreCase))
	{
		return State == EAutomationState::InProcess;
	}
	if (FilterState.Equals(TEXT("NotRun"), ESearchCase::IgnoreCase))
	{
		return State == EAutomationState::NotRun;
	}
	if (FilterState.Equals(TEXT("Skipped"), ESearchCase::IgnoreCase))
	{
		return State == EAutomationState::Skipped;
	}
	return true;
}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
static EAutomationTestFlags ParseFlagString(const FString& FlagStr)
{
	static const TMap<FString, EAutomationTestFlags> ShortNames = {
		// Filter flags
		{ TEXT("smoke"),        EAutomationTestFlags::SmokeFilter },
		{ TEXT("engine"),       EAutomationTestFlags::EngineFilter },
		{ TEXT("product"),      EAutomationTestFlags::ProductFilter },
		{ TEXT("perf"),         EAutomationTestFlags::PerfFilter },
		{ TEXT("stress"),       EAutomationTestFlags::StressFilter },
		{ TEXT("negative"),     EAutomationTestFlags::NegativeFilter },
		// Context flags
		{ TEXT("editor"),       EAutomationTestFlags::EditorContext },
		{ TEXT("client"),       EAutomationTestFlags::ClientContext },
		{ TEXT("server"),       EAutomationTestFlags::ServerContext },
		{ TEXT("commandlet"),   EAutomationTestFlags::CommandletContext },
		{ TEXT("program"),      EAutomationTestFlags::ProgramContext },
		// Priority flags
		{ TEXT("critical"),     EAutomationTestFlags::CriticalPriority },
		{ TEXT("high"),         EAutomationTestFlags::HighPriority },
		{ TEXT("medium"),       EAutomationTestFlags::MediumPriority },
		{ TEXT("low"),          EAutomationTestFlags::LowPriority },
		// Feature flags
		{ TEXT("nonnullrhi"),   EAutomationTestFlags::NonNullRHI },
		{ TEXT("requiresuser"), EAutomationTestFlags::RequiresUser },
		// One-off flags
		{ TEXT("disabled"),     EAutomationTestFlags::Disabled },
	#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		{ TEXT("supports_autortfm"), EAutomationTestFlags::SupportsAutoRTFM },
		{ TEXT("autortfm"),          EAutomationTestFlags::SupportsAutoRTFM },
	#endif
	};

	FString Lower = FlagStr.ToLower();
	if (const EAutomationTestFlags* Found = ShortNames.Find(Lower))
	{
		return *Found;
	}
	return EAutomationTestFlags::None;
}

static EAutomationTestFlags ParseFlagsTable(const sol::table& FlagsTable)
{
	EAutomationTestFlags Combined = EAutomationTestFlags::None;
	for (auto& Pair : FlagsTable)
	{
		if (Pair.second.is<std::string>())
		{
			Combined |= ParseFlagString(NeoLuaStr::ToFString(Pair.second.as<std::string>()));
		}
	}
	return Combined;
}
#else
// UE 5.4: EAutomationTestFlags is an old-style enum (EAutomationTestFlags::Type), not an enum class
static uint32 ParseFlagString(const FString& FlagStr)
{
	static const TMap<FString, uint32> ShortNames = {
		// Filter flags
		{ TEXT("smoke"),        (uint32)EAutomationTestFlags::SmokeFilter },
		{ TEXT("engine"),       (uint32)EAutomationTestFlags::EngineFilter },
		{ TEXT("product"),      (uint32)EAutomationTestFlags::ProductFilter },
		{ TEXT("perf"),         (uint32)EAutomationTestFlags::PerfFilter },
		{ TEXT("stress"),       (uint32)EAutomationTestFlags::StressFilter },
		{ TEXT("negative"),     (uint32)EAutomationTestFlags::NegativeFilter },
		// Context flags
		{ TEXT("editor"),       (uint32)EAutomationTestFlags::EditorContext },
		{ TEXT("client"),       (uint32)EAutomationTestFlags::ClientContext },
		{ TEXT("server"),       (uint32)EAutomationTestFlags::ServerContext },
		{ TEXT("commandlet"),   (uint32)EAutomationTestFlags::CommandletContext },
		// Priority flags
		{ TEXT("critical"),     (uint32)EAutomationTestFlags::CriticalPriority },
		{ TEXT("high"),         (uint32)EAutomationTestFlags::HighPriority },
		{ TEXT("medium"),       (uint32)EAutomationTestFlags::MediumPriority },
		{ TEXT("low"),          (uint32)EAutomationTestFlags::LowPriority },
		// Feature flags
		{ TEXT("nonnullrhi"),   (uint32)EAutomationTestFlags::NonNullRHI },
		{ TEXT("requiresuser"), (uint32)EAutomationTestFlags::RequiresUser },
		// One-off flags
		{ TEXT("disabled"),     (uint32)EAutomationTestFlags::Disabled },
	};

	FString Lower = FlagStr.ToLower();
	if (const uint32* Found = ShortNames.Find(Lower))
	{
		return *Found;
	}
	return 0;
}

static uint32 ParseFlagsTable(const sol::table& FlagsTable)
{
	uint32 Combined = 0;
	for (auto& Pair : FlagsTable)
	{
		if (Pair.second.is<std::string>())
		{
			Combined |= ParseFlagString(NeoLuaStr::ToFString(Pair.second.as<std::string>()));
		}
	}
	return Combined;
}
#endif



// The framework starts with SmokeFilter; querying it without a deliberate filter
// silently hides Engine/Product tests, including integration regression tests.
static void AutomationTesting_GetLocalTests(TArray<FAutomationTestInfo>& Tests)
{
	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
	if (!GIsAutomationTesting) Framework.SetRequestedTestFilter(EAutomationTestFlags_FilterMask);
	Framework.GetValidTestNames(Tests);
}

// Own callbacks at module lifetime, never Lua-session lifetime. Both discovery
// and execution tick on ordinary editor frames, outside the Lua transaction.
struct FNeoAutomationRun
{
	TWeakPtr<IAutomationControllerManager> Controller;
	FTSTicker::FDelegateHandle TickHandle;
	FDelegateHandle RefreshHandle;
	TArray<FString> Names;
	FString Status = TEXT("idle");
	FString Error;
	double Deadline = 0;
	bool bPending = false;
	bool bRunning = false;
	bool bRefreshed = false;

	~FNeoAutomationRun() { Cancel(TEXT("cancelled")); }
	void RemoveRefresh()
	{
		if (const auto Pinned = Controller.Pin()) Pinned->OnTestsRefreshed().Remove(RefreshHandle);
		RefreshHandle.Reset();
	}
	void Cancel(const TCHAR* NewStatus)
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
		RemoveRefresh();
		bPending = bRunning = false;
		Status = NewStatus;
	}
	bool Tick(float)
	{
		const auto Pinned = Controller.Pin();
		if (!Pinned) { Error = TEXT("automation controller unavailable"); Cancel(TEXT("failed")); return false; }
		Pinned->Tick();
		if (FPlatformTime::Seconds() >= Deadline)
		{
			if (bRunning) Pinned->StopTests();
			Error = TEXT("automation deadline expired during discovery or execution; check local worker messaging and editor background-frame throttling");
			RemoveRefresh(); bPending = bRunning = false; Status = TEXT("timed_out"); TickHandle.Reset(); return false;
		}
		if (bPending && bRefreshed && Pinned->GetNumDeviceClusters() > 0)
		{
			RemoveRefresh();
			Pinned->SetEnabledTests(Names);
			if (Pinned->GetEnabledTestsNum() != Names.Num())
			{
				Error = TEXT("worker discovery did not return every requested test");
				bPending = false; Status = TEXT("failed"); TickHandle.Reset(); return false;
			}
			Pinned->RunTests(true);
			bPending = false; bRunning = true; Status = TEXT("running");
		}
		else if (bRunning && Pinned->GetTestState() != EAutomationControllerModuleState::Running)
		{
			bRunning = false;
			Status = Pinned->CheckTestResultsAvailable() ? TEXT("completed") : TEXT("stopped");
			TickHandle.Reset(); return false;
		}
		return true;
	}
	void Queue(const IAutomationControllerManagerPtr& InController, const TArray<FString>& InNames, double Timeout)
	{
		Cancel(TEXT("discovering"));
		Controller = InController; Names = InNames; Error.Reset(); bPending = true; bRefreshed = false;
		Deadline = FPlatformTime::Seconds() + Timeout;
		RefreshHandle = InController->OnTestsRefreshed().AddLambda([this]() { bRefreshed = true; });
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FNeoAutomationRun::Tick));
		InController->SetRequestedTestFlags(EAutomationTestFlags_FilterMask);
		// Worker response triggers RequestTests inside the controller. Calling it
		// immediately here would clear reports before any worker has responded.
		InController->RequestAvailableWorkers(FApp::GetSessionId());
	}
};
static FNeoAutomationRun GNeoAutomationRun;

static void AutomationTesting_CollectLeafReports(const TArray<TSharedPtr<IAutomationReport>>& Roots, TArray<TSharedPtr<IAutomationReport>>& Leaves)
{
	for (const auto& Report : Roots)
	{
		if (!Report) continue;
		if (Report->IsParent()) AutomationTesting_CollectLeafReports(Report->GetChildReports(), Leaves);
		else Leaves.Add(Report);
	}
}

// ─── Helpers for version-conditional code (cannot use #if inside macro arguments) ───

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
using FTestFlagsType = EAutomationTestFlags;
static const FTestFlagsType GTestFlagsNone = EAutomationTestFlags::None;
#else
using FTestFlagsType = uint32;
static const FTestFlagsType GTestFlagsNone = 0;
#endif

static FTestFlagsType AutomationTesting_ParseFlagsTableCompat(const sol::table& FlagsTable)
{
	return ParseFlagsTable(FlagsTable);
}

static bool AutomationTesting_HasAllFlags(const FAutomationTestInfo& Info, FTestFlagsType RequiredFlags)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	return EnumHasAllFlags(Info.GetTestFlags(), RequiredFlags);
#else
	return ((uint32)Info.GetTestFlags() & RequiredFlags) == RequiredFlags;
#endif
}

static bool AutomationTesting_HasAnyFlagSmoke(const FAutomationTestInfo& Info)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	return EnumHasAnyFlags(Info.GetTestFlags(), EAutomationTestFlags::SmokeFilter);
#else
	return ((uint32)Info.GetTestFlags() & (uint32)EAutomationTestFlags::SmokeFilter) != 0;
#endif
}

static bool AutomationTesting_PassesTagFilter(const FAutomationTestInfo& Info, const FString& TagsFilter)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	if (!TagsFilter.IsEmpty())
	{
		FString TestTags = Info.GetTestTags();
		if (!TestTags.Contains(TagsFilter, ESearchCase::IgnoreCase))
			return false;
	}
#endif
	return true;
}

static void AutomationTesting_PopulateTags(sol::table& Entry, const FAutomationTestInfo& Info)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	Entry["tags"] = std::string(TCHAR_TO_UTF8(*Info.GetTestTags()));
#endif
}

static void AutomationTesting_ReadSettings55(sol::table& Result, const UAutomationControllerSettings* Settings)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	Result["sort_by_failure"] = Settings->bSortTestsByFailure;
	Result["prune_logs_on_success"] = Settings->bPruneLogsOnSuccess;
#endif
}

static void AutomationTesting_WriteSettings55(UAutomationControllerSettings* Settings, const sol::table& Params)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	if (Params["sort_by_failure"].valid())
		Settings->bSortTestsByFailure = Params["sort_by_failure"].get<bool>();
	if (Params["prune_logs_on_success"].valid())
		Settings->bPruneLogsOnSuccess = Params["prune_logs_on_success"].get<bool>();
#endif
}

static void AutomationTesting_SetRequestedFlags(IAutomationControllerManagerPtr Controller, const sol::table& FlagsTable, FString& OutLogMsg)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	EAutomationTestFlags Flags = ParseFlagsTable(FlagsTable);
	Controller->SetRequestedTestFlags(Flags);
	OutLogMsg = FString::Printf(TEXT("[OK] test_set_flags -> set flags 0x%08X"), static_cast<uint32>(Flags));
#else
	uint32 Flags = ParseFlagsTable(FlagsTable);
	Controller->SetRequestedTestFlags(Flags);
	OutLogMsg = FString::Printf(TEXT("[OK] test_set_flags -> set flags 0x%08X"), Flags);
#endif
}

// ─── Binding ───

REGISTER_LUA_BINDING(AutomationTesting, AutomationTestingDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	// ──────────────────────────────────────────────
	// 1. test_list(filter?, tags?, flags?)
	// ──────────────────────────────────────────────
	Lua.set_function("test_list", [&Session](sol::optional<std::string> FilterOpt, sol::optional<std::string> TagsOpt, sol::optional<sol::table> FlagsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		TArray<FAutomationTestInfo> TestInfos;
		AutomationTesting_GetLocalTests(TestInfos);

		FString Filter;
		if (FilterOpt.has_value())
			Filter = NeoLuaStr::ToFStringOpt(FilterOpt);

		FString TagsFilter;
		if (TagsOpt.has_value())
			TagsFilter = NeoLuaStr::ToFStringOpt(TagsOpt);

		FTestFlagsType RequiredFlags = GTestFlagsNone;
		if (FlagsOpt.has_value())
			RequiredFlags = AutomationTesting_ParseFlagsTableCompat(FlagsOpt.value());

		sol::table Result = Lua.create_table();
		int32 Idx = 1;

		for (const FAutomationTestInfo& Info : TestInfos)
		{
			const FString& FullPath = Info.GetFullTestPath();

			// Prefix filter
			if (!Filter.IsEmpty() && !FullPath.StartsWith(Filter, ESearchCase::IgnoreCase))
				continue;

			// Tag filter (substring match, 5.5+ only)
			if (!AutomationTesting_PassesTagFilter(Info, TagsFilter))
				continue;

			// Flag filter (test must have ALL required flags)
			if (RequiredFlags != GTestFlagsNone)
			{
				if (!AutomationTesting_HasAllFlags(Info, RequiredFlags))
					continue;
			}

			sol::table Entry = Lua.create_table();
			Entry["name"] = std::string(TCHAR_TO_UTF8(*Info.GetDisplayName()));
			Entry["full_path"] = std::string(TCHAR_TO_UTF8(*FullPath));
			Entry["flags"] = static_cast<int64>(static_cast<uint32>(Info.GetTestFlags()));
			Entry["is_smoke"] = AutomationTesting_HasAnyFlagSmoke(Info);
			Entry["source_file"] = std::string(TCHAR_TO_UTF8(*Info.GetSourceFile()));
			Entry["source_line"] = Info.GetSourceFileLine();
			AutomationTesting_PopulateTags(Entry, Info);

			Result[Idx++] = Entry;
		}

		Session.Log(FString::Printf(TEXT("[OK] test_list -> %d tests"), Idx - 1));
		return sol::make_object(Lua, Result);
	});

	// ──────────────────────────────────────────────
	// 2. test_find(pattern)
	// ──────────────────────────────────────────────
	Lua.set_function("test_find", [&Session](const std::string& Pattern, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		FString FPattern = NeoLuaStr::ToFString(Pattern);

		TArray<FAutomationTestInfo> TestInfos;
		AutomationTesting_GetLocalTests(TestInfos);

		sol::table Result = Lua.create_table();
		int32 Idx = 1;

		for (const FAutomationTestInfo& Info : TestInfos)
		{
			const FString& FullPath = Info.GetFullTestPath();
			const FString& DisplayName = Info.GetDisplayName();

			if (FullPath.Contains(FPattern, ESearchCase::IgnoreCase) ||
				DisplayName.Contains(FPattern, ESearchCase::IgnoreCase))
			{
				sol::table Entry = Lua.create_table();
				Entry["name"] = std::string(TCHAR_TO_UTF8(*DisplayName));
				Entry["full_path"] = std::string(TCHAR_TO_UTF8(*FullPath));
				AutomationTesting_PopulateTags(Entry, Info);
				Entry["flags"] = static_cast<int64>(static_cast<uint32>(Info.GetTestFlags()));
				Entry["source_file"] = std::string(TCHAR_TO_UTF8(*Info.GetSourceFile()));
				Entry["source_line"] = Info.GetSourceFileLine();
				Result[Idx++] = Entry;
			}
		}

		Session.Log(FString::Printf(TEXT("[OK] test_find(\"%s\") -> %d matches"), *FPattern, Idx - 1));
		return sol::make_object(Lua, Result);
	});

	// ──────────────────────────────────────────────
	// 3. test_run(test_names_or_filter, opts?)
	// ──────────────────────────────────────────────
	Lua.set_function("test_run", [&Session](sol::object Input, sol::optional<sol::table> Options, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		auto Refuse = [&Session, &Lua](const char* Error) -> sol::object
		{
			Session.Log(TEXT("[FAIL] test_run -> ") + FString(UTF8_TO_TCHAR(Error)));
			sol::table Result = Lua.create_table();
			Result["started"] = false; Result["pending"] = false; Result["test_count"] = 0;
			Result["status"] = "rejected"; Result["error"] = Error;
			return sol::make_object(Lua, Result);
		};
		const auto Controller = GetAutomationController();
		if (!Controller) return Refuse("automation controller unavailable");
		if (GNeoAutomationRun.bPending || GNeoAutomationRun.bRunning || GIsAutomationTesting ||
			Controller->GetTestState() == EAutomationControllerModuleState::Running)
			return Refuse("another automation run is active; poll it or stop it first");
		int32 Passes = 1;
		double Timeout = 600.0;
		FTestFlagsType Flags = GTestFlagsNone;
		if (Options)
		{
			const sol::table Opts = Options.value();
			for (const auto& Pair : Opts)
			{
				if (!Pair.first.is<std::string>()) return Refuse("option names must be strings");
				const std::string Key = Pair.first.as<std::string>();
				if (Key != "wait" && Key != "passes" && Key != "timeout" && Key != "flags") return Refuse("unknown test_run option");
			}
			if (Opts.get_or("wait", false)) return Refuse("wait=true cannot safely run native tests inside a Lua transaction; use wait=false and poll test_get_summary");
			const double RequestedPasses = Opts.get_or("passes", 1.0);
			if (!FMath::IsFinite(RequestedPasses) || RequestedPasses < 1 || RequestedPasses > 100 || FMath::FloorToDouble(RequestedPasses) != RequestedPasses)
				return Refuse("passes must be an integer from 1 to 100");
			Passes = static_cast<int32>(RequestedPasses);
			Timeout = Opts.get_or("timeout", 600.0);
			if (Opts["flags"].valid())
			{
				if (Opts["flags"].get_type() != sol::type::table) return Refuse("flags must be a table of flag names");
				const sol::table FlagNames = Opts["flags"].get<sol::table>();
				for (const auto& Pair : FlagNames)
					if (!Pair.second.is<std::string>() || ParseFlagString(NeoLuaStr::ToFString(Pair.second.as<std::string>())) == GTestFlagsNone)
						return Refuse("unknown automation test flag");
				Flags = ParseFlagsTable(FlagNames);
			}
		}
		if (!FMath::IsFinite(Timeout) || Timeout <= 0 || Timeout > 86400) return Refuse("timeout must be finite and positive, at most 86400 seconds");
		TArray<FAutomationTestInfo> AllTests;
		AutomationTesting_GetLocalTests(AllTests);
		TArray<FString> Names;
		if (Input.is<std::string>())
		{
			const FString Prefix = NeoLuaStr::ToFString(Input.as<std::string>());
			if (Prefix.IsEmpty()) return Refuse("provide a nonempty test prefix or exact-name array");
			for (const auto& Info : AllTests)
				if (Info.GetFullTestPath().StartsWith(Prefix, ESearchCase::IgnoreCase) &&
					(Flags == GTestFlagsNone || AutomationTesting_HasAllFlags(Info, Flags))) Names.AddUnique(Info.GetFullTestPath());
		}
		else if (Input.is<sol::table>())
		{
			for (const auto& Pair : Input.as<sol::table>())
			{
				if (!Pair.second.is<std::string>()) return Refuse("test names must be strings");
				const FString Name = NeoLuaStr::ToFString(Pair.second.as<std::string>());
				const auto* Match = AllTests.FindByPredicate([&](const FAutomationTestInfo& Info) { return Info.GetFullTestPath() == Name; });
				if (!Match) return Refuse("an exact test name was not registered or cannot run in this editor");
				if (Flags == GTestFlagsNone || AutomationTesting_HasAllFlags(*Match, Flags)) Names.AddUnique(Name);
			}
		}
		else return Refuse("expected a test prefix or exact-name array");
		if (Names.IsEmpty()) return Refuse("no tests matched the filter");
		Controller->SetNumPasses(Passes);
		GNeoAutomationRun.Queue(Controller, Names, Timeout);
		Session.Log(FString::Printf(TEXT("[OK] test_run -> queued %d tests; discovering local worker"), Names.Num()));
		sol::table Result = Lua.create_table();
		Result["started"] = false; Result["pending"] = true; Result["status"] = "discovering"; Result["test_count"] = Names.Num();
		return sol::make_object(Lua, Result);
	});

	// Cancel both pending discovery and actual test execution.
	Lua.set_function("test_stop", [&Session]() -> bool
	{
		IAutomationControllerManagerPtr Controller = GetAutomationController();
		if (!Controller.IsValid())
		{
			Session.Log(TEXT("[FAIL] test_stop -> AutomationController module not available"));
			return false;
		}
		GNeoAutomationRun.Cancel(TEXT("cancelled"));
		Controller->StopTests();
		Session.Log(TEXT("[OK] test_stop -> tests stopped"));
		return true;
	});

	// ──────────────────────────────────────────────
	// 5. test_is_running()
	// ──────────────────────────────────────────────
	Lua.set_function("test_is_running", [&Session]() -> bool
	{
		IAutomationControllerManagerPtr Controller = GetAutomationController();
		if (!Controller.IsValid())
		{
			Session.Log(TEXT("[FAIL] test_is_running -> AutomationController module not available"));
			return false;
		}
		bool bRunning = GNeoAutomationRun.bPending || GNeoAutomationRun.bRunning || Controller->GetTestState() == EAutomationControllerModuleState::Running;
		Session.Log(FString::Printf(TEXT("[OK] test_is_running -> %s"), bRunning ? TEXT("true") : TEXT("false")));
		return bRunning;
	});

	// ──────────────────────────────────────────────
	// 6. test_get_results(filter_state?)
	// ──────────────────────────────────────────────
	Lua.set_function("test_get_results", [&Session](sol::optional<std::string> FilterStateOpt, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		IAutomationControllerManagerPtr Controller = GetAutomationController();
		if (!Controller.IsValid())
		{
			Session.Log(TEXT("[FAIL] test_get_results -> AutomationController module not available"));
			return sol::lua_nil;
		}

		FString FilterState = TEXT("All");
		if (FilterStateOpt.has_value())
			FilterState = NeoLuaStr::ToFStringOpt(FilterStateOpt);

		TArray<TSharedPtr<IAutomationReport>> Reports;
		// Session Frontend may never have installed a visible-tree filter. The
		// executed report set is independent of that UI state.
		AutomationTesting_CollectLeafReports(Controller->GetEnabledReports(), Reports);
		const int32 NumClusters = FMath::Max(Controller->GetNumDeviceClusters(), 0);
		const int32 NumConfiguredPasses = FMath::Max(Controller->GetNumPasses(), 0);

		sol::table Result = Lua.create_table();
		int32 Idx = 1;

		for (const TSharedPtr<IAutomationReport>& Report : Reports)
		{
			if (!Report.IsValid() || Report->IsParent())
				continue;

			for (int32 ClusterIndex = 0; ClusterIndex < NumClusters; ++ClusterIndex)
			{
				if (!Report->IsSupported(ClusterIndex))
				{
					continue;
				}

				const int32 NumPasses = NumConfiguredPasses > 0
					? FMath::Min(NumConfiguredPasses, Report->GetNumResults(ClusterIndex))
					: Report->GetNumResults(ClusterIndex);

				for (int32 PassIndex = 0; PassIndex < NumPasses; ++PassIndex)
				{
					EAutomationState State = Report->GetState(ClusterIndex, PassIndex);
					if (!AutomationTesting_MatchesStateFilter(FilterState, State))
					{
						continue;
					}

					const FAutomationTestResults& Results = Report->GetResults(ClusterIndex, PassIndex);

					sol::table Entry = Lua.create_table();
					Entry["name"] = std::string(TCHAR_TO_UTF8(*Report->GetDisplayName()));
					Entry["full_path"] = std::string(TCHAR_TO_UTF8(*Report->GetFullTestPath()));
					Entry["cluster_index"] = ClusterIndex;
					Entry["pass_index"] = PassIndex;
					Entry["state"] = std::string(TCHAR_TO_UTF8(*AutomationStateToStr(State)));
					Entry["duration"] = static_cast<double>(Results.Duration);
					Entry["error_count"] = Results.GetErrorTotal();
					Entry["warning_count"] = Results.GetWarningTotal();
					Entry["log_count"] = Results.GetLogTotal();
					Entry["game_instance"] = std::string(TCHAR_TO_UTF8(*Results.GameInstance));

					// Collect errors and warnings from entries
					sol::table Errors = Lua.create_table();
					sol::table Warnings = Lua.create_table();
					sol::table Logs = Lua.create_table();
					int32 ErrIdx = 1;
					int32 WarnIdx = 1;
					int32 LogIdx = 1;

					for (const FAutomationExecutionEntry& ExecEntry : Results.GetEntries())
					{
						sol::table EventTbl = Lua.create_table();
						EventTbl["message"] = std::string(TCHAR_TO_UTF8(*ExecEntry.Event.Message));
						EventTbl["context"] = std::string(TCHAR_TO_UTF8(*ExecEntry.Event.Context));
						EventTbl["filename"] = std::string(TCHAR_TO_UTF8(*ExecEntry.Filename));
						EventTbl["line"] = ExecEntry.LineNumber;

						if (ExecEntry.Event.Type == EAutomationEventType::Error)
						{
							Errors[ErrIdx++] = EventTbl;
						}
						else if (ExecEntry.Event.Type == EAutomationEventType::Warning)
						{
							Warnings[WarnIdx++] = EventTbl;
						}
						else
						{
							Logs[LogIdx++] = EventTbl;
						}
					}

					Entry["errors"] = Errors;
					Entry["warnings"] = Warnings;
					Entry["logs"] = Logs;

					Result[Idx++] = Entry;
				}
			}
		}

		Session.Log(FString::Printf(TEXT("[OK] test_get_results(\"%s\") -> %d results"), *FilterState, Idx - 1));
		return sol::make_object(Lua, Result);
	});

	// ──────────────────────────────────────────────
	// 7. test_get_summary()
	// ──────────────────────────────────────────────
	Lua.set_function("test_get_summary", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		IAutomationControllerManagerPtr Controller = GetAutomationController();
		if (!Controller.IsValid())
		{
			Session.Log(TEXT("[FAIL] test_get_summary -> AutomationController module not available"));
			return sol::lua_nil;
		}

		TArray<TSharedPtr<IAutomationReport>> Reports;
		AutomationTesting_CollectLeafReports(Controller->GetEnabledReports(), Reports);
		const int32 NumClusters = FMath::Max(Controller->GetNumDeviceClusters(), 0);
		const int32 NumConfiguredPasses = FMath::Max(Controller->GetNumPasses(), 0);

		int32 Total = 0;
		int32 Passed = 0;
		int32 Failed = 0;
		int32 Skipped = 0;
		int32 InProcess = 0;
		int32 NotRun = 0;
		int32 WarningCount = 0;
		int32 ErrorCount = 0;
		double TotalDuration = 0.0;

		for (const TSharedPtr<IAutomationReport>& Report : Reports)
		{
			if (!Report.IsValid() || Report->IsParent())
				continue;

			for (int32 ClusterIndex = 0; ClusterIndex < NumClusters; ++ClusterIndex)
			{
				if (!Report->IsSupported(ClusterIndex))
				{
					continue;
				}

				const int32 NumPasses = NumConfiguredPasses > 0
					? FMath::Min(NumConfiguredPasses, Report->GetNumResults(ClusterIndex))
					: Report->GetNumResults(ClusterIndex);

				for (int32 PassIndex = 0; PassIndex < NumPasses; ++PassIndex)
				{
					Total++;
					EAutomationState State = Report->GetState(ClusterIndex, PassIndex);
					const FAutomationTestResults& Results = Report->GetResults(ClusterIndex, PassIndex);
					TotalDuration += static_cast<double>(Results.Duration);
					WarningCount += Results.GetWarningTotal();
					ErrorCount += Results.GetErrorTotal();

					switch (State)
					{
					case EAutomationState::Success:   Passed++;    break;
					case EAutomationState::Fail:      Failed++;    break;
					case EAutomationState::Skipped:   Skipped++;   break;
					case EAutomationState::InProcess: InProcess++;  break;
					case EAutomationState::NotRun:    NotRun++;     break;
					default: break;
					}
				}
			}
		}

		EAutomationControllerModuleState::Type ControllerState = Controller->GetTestState();

		sol::table Summary = Lua.create_table();
		Summary["total"] = Total;
		Summary["pending"] = GNeoAutomationRun.bPending;
		Summary["run_status"] = TCHAR_TO_UTF8(*GNeoAutomationRun.Status);
		Summary["run_error"] = TCHAR_TO_UTF8(*GNeoAutomationRun.Error);
		Summary["passed"] = Passed;
		Summary["failed"] = Failed;
		Summary["skipped"] = Skipped;
		Summary["in_process"] = InProcess;
		Summary["not_run"] = NotRun;
		Summary["warnings"] = WarningCount;
		Summary["errors"] = ErrorCount;
		Summary["duration"] = TotalDuration;
		Summary["state"] = std::string(TCHAR_TO_UTF8(*ControllerStateToStr(ControllerState)));
		Summary["cluster_count"] = NumClusters;
		Summary["pass_count"] = NumConfiguredPasses;
		Summary["results_available"] = Controller->CheckTestResultsAvailable();
		Summary["has_errors"] = Controller->ReportsHaveErrors();
		Summary["has_warnings"] = Controller->ReportsHaveWarnings();
		Summary["has_logs"] = Controller->ReportsHaveLogs();
		Summary["enabled_count"] = Controller->GetEnabledTestsNum();

		Session.Log(FString::Printf(TEXT("[OK] test_get_summary -> total=%d passed=%d failed=%d skipped=%d"), Total, Passed, Failed, Skipped));
		return sol::make_object(Lua, Summary);
	});

	// ──────────────────────────────────────────────
	// 8. test_export_report()
	// ──────────────────────────────────────────────
	Lua.set_function("test_export_report", [&Session]() -> bool
	{
		IAutomationControllerManagerPtr Controller = GetAutomationController();
		if (!Controller.IsValid())
		{
			Session.Log(TEXT("[FAIL] test_export_report -> AutomationController module not available"));
			return false;
		}

		uint32 ExportMask = 0;
		EFileExportType::SetFlag(ExportMask, EFileExportType::FET_All);
		bool bSuccess = Controller->ExportReport(ExportMask);

		if (bSuccess)
		{
			FString ReportPath = Controller->GetReportOutputPath();
			if (ReportPath.IsEmpty())
			{
				ReportPath = FPaths::ConvertRelativePathToFull(FPaths::AutomationDir());
			}
			Session.Log(FString::Printf(TEXT("[OK] test_export_report -> exported to %s"), *ReportPath));
		}
		else
		{
			Session.Log(TEXT("[FAIL] test_export_report -> export failed"));
		}
		return bSuccess;
	});

	// ──────────────────────────────────────────────
	// 9. test_exclude(test_name, opts?)
	// ──────────────────────────────────────────────
	Lua.set_function("test_exclude", [&Session](const std::string& TestName, sol::optional<sol::table> OptsOpt) -> bool
	{
		FString FTestName = NeoLuaStr::ToFString(TestName);

		UAutomationTestExcludelist* Excludelist = UAutomationTestExcludelist::Get();
		if (!Excludelist)
		{
			Session.Log(TEXT("[FAIL] test_exclude -> could not access exclude list"));
			return false;
		}

		FAutomationTestExcludelistEntry Entry;
		Entry.Test = FName(*FTestName);
		Entry.FullTestName = FTestName.ToLower();

		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();

			if (Opts["reason"].valid() && Opts["reason"].get_type() == sol::type::string)
			{
				Entry.Reason = FName(NeoLuaStr::ToFString(Opts["reason"].get<std::string>()));
			}

			if (Opts["warn"].valid())
			{
				Entry.Warn = Opts["warn"].get<bool>();
			}

			// RHIs persist via UPROPERTY(Config) and target rendering-interface filtering.
			// Platform filtering is a separate non-UPROPERTY Platforms set on the entry.
			if (Opts["rhis"].valid() && Opts["rhis"].get_type() == sol::type::table)
			{
				sol::table RhisTable = Opts["rhis"].get<sol::table>();
				for (auto& Pair : RhisTable)
				{
					if (Pair.second.is<std::string>())
					{
						Entry.RHIs.Add(FName(NeoLuaStr::ToFString(Pair.second.as<std::string>())));
					}
				}
			}
		}

		Excludelist->AddToExcludeTest(FTestName, Entry);
		Excludelist->SaveToConfigs();

		Session.Log(FString::Printf(TEXT("[OK] test_exclude(\"%s\") -> added to exclude list"), *FTestName));
		return true;
	});

	// ──────────────────────────────────────────────
	// 10. test_unexclude(test_name)
	// ──────────────────────────────────────────────
	Lua.set_function("test_unexclude", [&Session](const std::string& TestName) -> bool
	{
		FString FTestName = NeoLuaStr::ToFString(TestName);

		UAutomationTestExcludelist* Excludelist = UAutomationTestExcludelist::Get();
		if (!Excludelist)
		{
			Session.Log(TEXT("[FAIL] test_unexclude -> could not access exclude list"));
			return false;
		}

		Excludelist->RemoveFromExcludeTest(FTestName);
		Excludelist->SaveToConfigs();

		Session.Log(FString::Printf(TEXT("[OK] test_unexclude(\"%s\") -> removed from exclude list"), *FTestName));
		return true;
	});

	// ──────────────────────────────────────────────
	// 11. test_is_excluded(test_name)
	// ──────────────────────────────────────────────
	Lua.set_function("test_is_excluded", [&Session](const std::string& TestName, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		FString FTestName = NeoLuaStr::ToFString(TestName);

		UAutomationTestExcludelist* Excludelist = UAutomationTestExcludelist::Get();
		if (!Excludelist)
		{
			Session.Log(TEXT("[FAIL] test_is_excluded -> could not access exclude list"));
			return sol::lua_nil;
		}

		FName OutReason;
		bool OutWarn = false;
		TSet<FName> EmptyRHI;
		bool bExcluded = Excludelist->IsTestExcluded(FTestName, EmptyRHI, &OutReason, &OutWarn);

		sol::table Result = Lua.create_table();
		Result["excluded"] = bExcluded;
		if (bExcluded)
		{
			Result["reason"] = std::string(TCHAR_TO_UTF8(*OutReason.ToString()));
			Result["warn"] = OutWarn;

			const FAutomationTestExcludelistEntry* EntryPtr = Excludelist->GetExcludeTestEntry(FTestName);
			if (EntryPtr)
			{
				sol::table RhisTbl = Lua.create_table();
				int32 RhiIdx = 1;
				for (const FName& Rhi : EntryPtr->RHIs)
				{
					RhisTbl[RhiIdx++] = std::string(TCHAR_TO_UTF8(*Rhi.ToString()));
				}
				Result["rhis"] = RhisTbl;
			}
		}

		Session.Log(FString::Printf(TEXT("[OK] test_is_excluded(\"%s\") -> %s"), *FTestName, bExcluded ? TEXT("true") : TEXT("false")));
		return sol::make_object(Lua, Result);
	});

	// ──────────────────────────────────────────────
	// 12. test_clear_reports()
	// ──────────────────────────────────────────────
	Lua.set_function("test_clear_reports", [&Session]() -> bool
	{
		IAutomationControllerManagerPtr Controller = GetAutomationController();
		if (!Controller.IsValid())
		{
			Session.Log(TEXT("[FAIL] test_clear_reports -> AutomationController module not available"));
			return false;
		}
		Controller->ClearAutomationReports();
		Session.Log(TEXT("[OK] test_clear_reports -> reports cleared"));
		return true;
	});

	// ──────────────────────────────────────────────
	// 13. test_list_excludes()
	// ──────────────────────────────────────────────
	Lua.set_function("test_list_excludes", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		UAutomationTestExcludelistConfig* Config = GetMutableDefault<UAutomationTestExcludelistConfig>();
		if (!Config)
		{
			Session.Log(TEXT("[FAIL] test_list_excludes -> could not access exclude list config"));
			return sol::lua_nil;
		}

		// GetEntries() is not exported (MinimalAPI class) — access the UPROPERTY via reflection
		const FProperty* EntriesProp = UAutomationTestExcludelistConfig::StaticClass()->FindPropertyByName(TEXT("ExcludeTest"));
		if (!EntriesProp)
		{
			Session.Log(TEXT("[FAIL] test_list_excludes -> could not find ExcludeTest property via reflection"));
			return sol::lua_nil;
		}
		const TArray<FAutomationTestExcludelistEntry>& Entries = *EntriesProp->ContainerPtrToValuePtr<TArray<FAutomationTestExcludelistEntry>>(Config);

		sol::table Result = Lua.create_table();
		int32 Idx = 1;

		for (const FAutomationTestExcludelistEntry& Entry : Entries)
		{
			sol::table EntryTbl = Lua.create_table();
			EntryTbl["test"] = std::string(TCHAR_TO_UTF8(*Entry.Test.ToString()));
			EntryTbl["full_test_name"] = std::string(TCHAR_TO_UTF8(*Entry.FullTestName));
			EntryTbl["reason"] = std::string(TCHAR_TO_UTF8(*Entry.Reason.ToString()));
			EntryTbl["warn"] = Entry.Warn;

			// RHIs are UPROPERTY(Config) and persist
			sol::table RhisTbl = Lua.create_table();
			int32 RhiIdx = 1;
			for (const FName& Rhi : Entry.RHIs)
			{
				RhisTbl[RhiIdx++] = std::string(TCHAR_TO_UTF8(*Rhi.ToString()));
			}
			EntryTbl["rhis"] = RhisTbl;

			// Map field (for functional test exclusions)
			if (!Entry.Map.IsNone())
			{
				EntryTbl["map"] = std::string(TCHAR_TO_UTF8(*Entry.Map.ToString()));
			}

			Result[Idx++] = EntryTbl;
		}

		Session.Log(FString::Printf(TEXT("[OK] test_list_excludes -> %d entries"), Idx - 1));
		return sol::make_object(Lua, Result);
	});

	// ──────────────────────────────────────────────
	// 14. test_get_settings()
	// ──────────────────────────────────────────────
	Lua.set_function("test_get_settings", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		UAutomationControllerSettings* Settings = GetMutableDefault<UAutomationControllerSettings>();
		if (!Settings)
		{
			Session.Log(TEXT("[FAIL] test_get_settings -> could not access automation controller settings"));
			return sol::lua_nil;
		}

		sol::table Result = Lua.create_table();
		Result["suppress_log_errors"] = Settings->bSuppressLogErrors;
		Result["suppress_log_warnings"] = Settings->bSuppressLogWarnings;
		Result["elevate_warnings"] = Settings->bElevateLogWarningsToErrors;
		Result["keep_pie_open"] = Settings->bKeepPIEOpen;
		Result["telemetry_dir"] = std::string(TCHAR_TO_UTF8(*Settings->TelemetryDirectory));
		Result["auto_expand_single_items"] = Settings->bAutoExpandSingleItemSubgroups;
		AutomationTesting_ReadSettings55(Result, Settings);
		Result["check_interval_seconds"] = Settings->CheckTestIntervalSeconds;
		Result["lost_timer_seconds"] = Settings->GameInstanceLostTimerSeconds;

		// Suppressed log categories
		sol::table SuppressedCats = Lua.create_table();
		for (int32 i = 0; i < Settings->SuppressedLogCategories.Num(); ++i)
		{
			SuppressedCats[i + 1] = std::string(TCHAR_TO_UTF8(*Settings->SuppressedLogCategories[i]));
		}
		Result["suppressed_log_categories"] = SuppressedCats;

		// Groups
		sol::table Groups = Lua.create_table();
		for (int32 i = 0; i < Settings->Groups.Num(); ++i)
		{
			sol::table Group = Lua.create_table();
			Group["name"] = std::string(TCHAR_TO_UTF8(*Settings->Groups[i].Name));

			sol::table Filters = Lua.create_table();
			for (int32 j = 0; j < Settings->Groups[i].Filters.Num(); ++j)
			{
				sol::table FilterEntry = Lua.create_table();
				FilterEntry["contains"] = std::string(TCHAR_TO_UTF8(*Settings->Groups[i].Filters[j].Contains));
				FilterEntry["match_from_start"] = Settings->Groups[i].Filters[j].MatchFromStart;
				FilterEntry["match_from_end"] = Settings->Groups[i].Filters[j].MatchFromEnd;
				Filters[j + 1] = FilterEntry;
			}
			Group["filters"] = Filters;
			Groups[i + 1] = Group;
		}
		Result["groups"] = Groups;

		Session.Log(TEXT("[OK] test_get_settings -> retrieved"));
		return sol::make_object(Lua, Result);
	});

	// ──────────────────────────────────────────────
	// 15. test_set_settings(params)
	// ──────────────────────────────────────────────
	Lua.set_function("test_set_settings", [&Session](sol::table Params) -> bool
	{
		UAutomationControllerSettings* Settings = GetMutableDefault<UAutomationControllerSettings>();
		if (!Settings)
		{
			Session.Log(TEXT("[FAIL] test_set_settings -> could not access automation controller settings"));
			return false;
		}

		if (Params["suppress_log_errors"].valid())
			Settings->bSuppressLogErrors = Params["suppress_log_errors"].get<bool>();
		if (Params["suppress_log_warnings"].valid())
			Settings->bSuppressLogWarnings = Params["suppress_log_warnings"].get<bool>();
		if (Params["elevate_warnings"].valid())
			Settings->bElevateLogWarningsToErrors = Params["elevate_warnings"].get<bool>();
		if (Params["keep_pie_open"].valid())
			Settings->bKeepPIEOpen = Params["keep_pie_open"].get<bool>();
		if (Params["auto_expand_single_items"].valid())
			Settings->bAutoExpandSingleItemSubgroups = Params["auto_expand_single_items"].get<bool>();
		AutomationTesting_WriteSettings55(Settings, Params);
		if (Params["check_interval_seconds"].valid())
			Settings->CheckTestIntervalSeconds = Params["check_interval_seconds"].get<float>();
		if (Params["lost_timer_seconds"].valid())
			Settings->GameInstanceLostTimerSeconds = Params["lost_timer_seconds"].get<float>();
		if (Params["telemetry_dir"].valid() && Params["telemetry_dir"].get_type() == sol::type::string)
			Settings->TelemetryDirectory = NeoLuaStr::ToFString(Params["telemetry_dir"].get<std::string>());

		Settings->SaveConfig();

		Session.Log(TEXT("[OK] test_set_settings -> updated and saved"));
		return true;
	});

	// ──────────────────────────────────────────────
	// 16. test_get_enabled()
	// ──────────────────────────────────────────────
	Lua.set_function("test_get_enabled", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		IAutomationControllerManagerPtr Controller = GetAutomationController();
		if (!Controller.IsValid())
		{
			Session.Log(TEXT("[FAIL] test_get_enabled -> AutomationController module not available"));
			return sol::lua_nil;
		}

		TArray<FString> EnabledNames;
		Controller->GetEnabledTestNames(EnabledNames);

		sol::table Result = Lua.create_table();
		sol::table Names = Lua.create_table();
		for (int32 i = 0; i < EnabledNames.Num(); ++i)
		{
			Names[i + 1] = std::string(TCHAR_TO_UTF8(*EnabledNames[i]));
		}
		Result["names"] = Names;
		Result["count"] = Controller->GetEnabledTestsNum();

		Session.Log(FString::Printf(TEXT("[OK] test_get_enabled -> %d tests"), EnabledNames.Num()));
		return sol::make_object(Lua, Result);
	});

	// ──────────────────────────────────────────────
	// 17. test_set_flags(flags)
	// ──────────────────────────────────────────────
	Lua.set_function("test_set_flags", [&Session](sol::table FlagsTable) -> bool
	{
		IAutomationControllerManagerPtr Controller = GetAutomationController();
		if (!Controller.IsValid())
		{
			Session.Log(TEXT("[FAIL] test_set_flags -> AutomationController module not available"));
			return false;
		}

		FString LogMsg;
		AutomationTesting_SetRequestedFlags(Controller, FlagsTable, LogMsg);
		Session.Log(LogMsg);
		return true;
	});

	// ──────────────────────────────────────────────
	// 18. test_set_dev_dir(include)
	// ──────────────────────────────────────────────
	Lua.set_function("test_set_dev_dir", [&Session](bool bInclude) -> bool
	{
		IAutomationControllerManagerPtr Controller = GetAutomationController();
		if (!Controller.IsValid())
		{
			Session.Log(TEXT("[FAIL] test_set_dev_dir -> AutomationController module not available"));
			return false;
		}

		Controller->SetDeveloperDirectoryIncluded(bInclude);

		Session.Log(FString::Printf(TEXT("[OK] test_set_dev_dir -> developer directory %s"), bInclude ? TEXT("included") : TEXT("excluded")));
		return true;
	});

	// ──────────────────────────────────────────────
	// 19. test_get_report_path()
	// ──────────────────────────────────────────────
	Lua.set_function("test_get_report_path", [&Session]() -> std::string
	{
		IAutomationControllerManagerPtr Controller = GetAutomationController();
		if (!Controller.IsValid())
		{
			Session.Log(TEXT("[FAIL] test_get_report_path -> AutomationController module not available"));
			return std::string();
		}

		FString Path = Controller->GetReportOutputPath();
		if (Path.IsEmpty())
		{
			Path = FPaths::ConvertRelativePathToFull(FPaths::AutomationDir());
		}

		Session.Log(FString::Printf(TEXT("[OK] test_get_report_path -> %s"), *Path));
		return std::string(TCHAR_TO_UTF8(*Path));
	});
});

#if WITH_DEV_AUTOMATION_TESTS
// Minimal self-tests: one SmokeFilter and one EngineFilter entry so discovery
// and execution can be exercised.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoAutomationDiscoverySmoke,
    "NeoStack.AutomationBinding.DiscoverySmoke",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::SmokeFilter)
bool FNeoAutomationDiscoverySmoke::RunTest(const FString&) { return true; }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoAutomationDiscoveryEngine,
    "NeoStack.AutomationBinding.DiscoveryEngine",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoAutomationDiscoveryEngine::RunTest(const FString&) { return true; }
#endif
