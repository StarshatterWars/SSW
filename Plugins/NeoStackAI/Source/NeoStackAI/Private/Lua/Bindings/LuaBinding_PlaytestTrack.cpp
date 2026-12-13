// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"
#include "Lua/PlaytestSelectors.h"
#include "Lua/PlaytestTrackRegistry.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{

	sol::table TrackFail(sol::state_view Lua, const FString& Status, const FString& Message)
	{
		sol::table Result = Lua.create_table();
		Result["ok"] = false;
		Result["status"] = TCHAR_TO_UTF8(*Status);
		Result["message"] = TCHAR_TO_UTF8(*Message);
		return Result;
	}

	sol::table TrackOk(sol::state_view Lua, const FString& Message)
	{
		sol::table Result = Lua.create_table();
		Result["ok"] = true;
		Result["status"] = "ok";
		Result["message"] = TCHAR_TO_UTF8(*Message);
		return Result;
	}

	bool TrackHas(const sol::table& Opts, const char* Key)
	{
		const sol::object Value = Opts[Key];
		return Value.valid() && Value != sol::lua_nil;
	}

	bool TrackReadNumber(const sol::table& Opts, const char* Key, double Min, double Max, double& InOut, FString& Error)
	{
		if (!TrackHas(Opts, Key))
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

	bool TrackReadBool(const sol::table& Opts, const char* Key, bool& InOut, FString& Error)
	{
		if (!TrackHas(Opts, Key))
		{
			return true;
		}
		const sol::object Value = Opts[Key];
		if (!Value.is<bool>())
		{
			Error = FString::Printf(TEXT("%s must be a boolean."), UTF8_TO_TCHAR(Key));
			return false;
		}
		InOut = Value.as<bool>();
		return true;
	}

	FString TrackShortClass(const FString& Selector)
	{
		int32 Dot = INDEX_NONE;
		if (Selector.FindLastChar(TEXT('.'), Dot))
		{
			return Selector.Mid(Dot + 1);
		}
		int32 Slash = INDEX_NONE;
		if (Selector.FindLastChar(TEXT('/'), Slash))
		{
			return Selector.Mid(Slash + 1);
		}
		return Selector;
	}

	void TrackAddAxisColumns(NeoPlaytestTrack::FTrackSpec& Spec, int32 TargetIndex, const FString& Prefix, NeoPlaytestTrack::EColumnKind Kind, const TCHAR* const* Axes)
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			NeoPlaytestTrack::FColumn Column;
			Column.Name = FString::Printf(TEXT("%s.%s"), *Prefix, Axes[Axis]);
			Column.Kind = Kind;
			Column.TargetIndex = TargetIndex;
			Column.Axis = Axis;
			Column.Type = TEXT("number");
			Spec.Columns.Add(Column);
		}
	}

	bool TrackParseSpec(const sol::table& Opts, NeoPlaytestTrack::FTrackSpec& Spec, FString& Status, FString& Error)
	{
		Status = TEXT("invalid_request");
		if (!NeoPlaytestSel::ReadPIEInstance(Opts, Spec.PIEInstance, Error))
		{
			return false;
		}
		double EveryN = 1.0, MaxSamples = 600.0, MaxSeconds = 30.0;
		if (!TrackReadNumber(Opts, "every_n_ticks", 1, 60, EveryN, Error)
			|| !TrackReadNumber(Opts, "max_samples", 1, 3600, MaxSamples, Error)
			|| !TrackReadNumber(Opts, "max_seconds", 0.1, 120, MaxSeconds, Error)
			|| !TrackReadBool(Opts, "allow_late_spawn", Spec.bAllowLateSpawn, Error))
		{
			return false;
		}
		Spec.EveryNTicks = static_cast<int32>(EveryN);
		Spec.MaxSamples = static_cast<int32>(MaxSamples);
		Spec.MaxSeconds = MaxSeconds;
		Spec.Name = NeoLuaStr::ToFString(Opts.get_or<std::string>("name", ""));

		const sol::object TracksObj = Opts["tracks"];
		if (!TracksObj.is<sol::table>())
		{
			Error = TEXT("tracks must be an array of track specs.");
			return false;
		}
		const sol::table TracksTable = TracksObj.as<sol::table>();
		static const TCHAR* const XYZ[3] = { TEXT("x"), TEXT("y"), TEXT("z") };
		static const TCHAR* const PYR[3] = { TEXT("pitch"), TEXT("yaw"), TEXT("roll") };
		TSet<FString> UsedNames;
		for (size_t Index = 1; Index <= TracksTable.size(); ++Index)
		{
			const sol::object EntryObj = TracksTable[Index];
			if (!EntryObj.is<sol::table>())
			{
				Error = FString::Printf(TEXT("tracks[%d] must be a table."), static_cast<int32>(Index));
				return false;
			}
			if (Spec.Targets.Num() >= NeoPlaytestTrack::FRegistry::MaxTargets)
			{
				Error = FString::Printf(TEXT("At most %d track targets are allowed."), NeoPlaytestTrack::FRegistry::MaxTargets);
				return false;
			}
			const sol::table Entry = EntryObj.as<sol::table>();
			NeoPlaytestTrack::FTarget Target;
			if (!NeoPlaytestSel::ParseActorSelector(Entry, Target.Selector, Error))
			{
				return false;
			}
			if (!Target.Selector.HasActorSelector())
			{
				Error = FString::Printf(TEXT("tracks[%d] requires actor, label, class, or tag."), static_cast<int32>(Index));
				return false;
			}
			Target.Socket = NeoLuaStr::ToFString(Entry.get_or<std::string>("socket", ""));
			FString Display = !Target.Selector.Label.IsEmpty() ? Target.Selector.Label
				: !Target.Selector.Actor.IsEmpty() ? TrackShortClass(Target.Selector.Actor)
				: !Target.Selector.Class.IsEmpty() ? TrackShortClass(Target.Selector.Class)
				: Target.Selector.Tag;
			if (!Target.Selector.Component.IsEmpty())
			{
				Display += TEXT(".") + TrackShortClass(Target.Selector.Component);
			}
			FString Unique = Display;
			for (int32 Suffix = 2; UsedNames.Contains(Unique); ++Suffix)
			{
				Unique = FString::Printf(TEXT("%s#%d"), *Display, Suffix);
			}
			UsedNames.Add(Unique);
			Target.DisplayName = Unique;
			const int32 TargetIndex = Spec.Targets.Add(Target);

			bool bTransform = false, bLocation = false, bRotation = false, bScale = false, bVelocity = false;
			if (!TrackReadBool(Entry, "transform", bTransform, Error) || !TrackReadBool(Entry, "location", bLocation, Error)
				|| !TrackReadBool(Entry, "rotation", bRotation, Error) || !TrackReadBool(Entry, "scale", bScale, Error)
				|| !TrackReadBool(Entry, "velocity", bVelocity, Error))
			{
				return false;
			}
			if (bTransform || bLocation) TrackAddAxisColumns(Spec, TargetIndex, Unique + TEXT(".location"), NeoPlaytestTrack::EColumnKind::Location, XYZ);
			if (bTransform || bRotation) TrackAddAxisColumns(Spec, TargetIndex, Unique + TEXT(".rotation"), NeoPlaytestTrack::EColumnKind::Rotation, PYR);
			if (bTransform || bScale) TrackAddAxisColumns(Spec, TargetIndex, Unique + TEXT(".scale"), NeoPlaytestTrack::EColumnKind::Scale, XYZ);
			if (bVelocity) TrackAddAxisColumns(Spec, TargetIndex, Unique + TEXT(".velocity"), NeoPlaytestTrack::EColumnKind::Velocity, XYZ);
			if (!Target.Socket.IsEmpty())
			{
				TrackAddAxisColumns(Spec, TargetIndex, FString::Printf(TEXT("%s@%s"), *Unique, *Target.Socket), NeoPlaytestTrack::EColumnKind::Socket, XYZ);
			}
			if (TrackHas(Entry, "properties"))
			{
				const sol::object PropsObj = Entry["properties"];
				if (!PropsObj.is<sol::table>())
				{
					Error = TEXT("properties must be an array of property names.");
					return false;
				}
				const sol::table Props = PropsObj.as<sol::table>();
				for (size_t P = 1; P <= Props.size(); ++P)
				{
					const sol::object NameObj = Props[P];
					if (!NameObj.is<std::string>())
					{
						Error = TEXT("properties must contain only property-name strings.");
						return false;
					}
					NeoPlaytestTrack::FColumn Column;
					Column.Property = NeoLuaStr::ToFString(NameObj.as<std::string>());
					Column.Name = FString::Printf(TEXT("%s.%s"), *Unique, *Column.Property);
					Column.Kind = NeoPlaytestTrack::EColumnKind::Property;
					Column.TargetIndex = TargetIndex;
					Column.Type = TEXT("property");
					Spec.Columns.Add(Column);
				}
			}
			if (Spec.Columns.Num() > NeoPlaytestTrack::FRegistry::MaxColumns)
			{
				Error = FString::Printf(TEXT("Track columns exceed %d after vector expansion."), NeoPlaytestTrack::FRegistry::MaxColumns);
				return false;
			}
		}
		if (Spec.Columns.Num() == 0)
		{
			Error = TEXT("No columns: give each track properties, transform/location/rotation/scale/velocity, or a socket.");
			return false;
		}
		return true;
	}

	const char* TrackKindName(NeoPlaytestTrack::EColumnKind Kind)
	{
		switch (Kind)
		{
		case NeoPlaytestTrack::EColumnKind::Property: return "property";
		case NeoPlaytestTrack::EColumnKind::Location: return "location";
		case NeoPlaytestTrack::EColumnKind::Rotation: return "rotation";
		case NeoPlaytestTrack::EColumnKind::Scale:    return "scale";
		case NeoPlaytestTrack::EColumnKind::Velocity: return "velocity";
		default:                    return "socket";
		}
	}

	sol::table TrackColumnsTable(sol::state_view Lua, const NeoPlaytestTrack::FTrack& Track)
	{
		sol::table Columns = Lua.create_table();
		for (int32 I = 0; I < Track.Spec.Columns.Num(); ++I)
		{
			const NeoPlaytestTrack::FColumn& Column = Track.Spec.Columns[I];
			sol::table C = Lua.create_table();
			C["name"] = TCHAR_TO_UTF8(*Column.Name);
			C["kind"] = TrackKindName(Column.Kind);
			C["target"] = TCHAR_TO_UTF8(*Track.Spec.Targets[Column.TargetIndex].DisplayName);
			if (!Column.Property.IsEmpty())
			{
				C["property"] = TCHAR_TO_UTF8(*Column.Property);
			}
			Columns[I + 1] = C;
		}
		return Columns;
	}

	sol::table TrackPendingTable(sol::state_view Lua, const NeoPlaytestTrack::FTrack& Track, int32& OutCount)
	{
		sol::table Pending = Lua.create_table();
		OutCount = 0;
		for (const NeoPlaytestTrack::FTarget& Target : Track.Spec.Targets)
		{
			if (!Target.bResolved)
			{
				Pending[++OutCount] = TCHAR_TO_UTF8(*Target.DisplayName);
			}
		}
		return Pending;
	}

	sol::table TrackStatusTable(sol::state_view Lua, const NeoPlaytestTrack::FTrack& Track)
	{
		sol::table T = Lua.create_table();
		T["id"] = TCHAR_TO_UTF8(*Track.Id);
		T["name"] = TCHAR_TO_UTF8(*Track.Spec.Name);
		T["active"] = Track.bActive;
		T["state"] = Track.bActive ? "recording" : "stopped";
		T["stopped_reason"] = TCHAR_TO_UTF8(*Track.StoppedReason);
		T["pie_instance"] = Track.Spec.PIEInstance.Get(0);
		T["sample_count"] = Track.Time.Num();
		T["column_count"] = Track.Spec.Columns.Num();
		T["t0_pie_seconds"] = Track.T0;
		int32 PendingCount = 0;
		T["pending"] = TrackPendingTable(Lua, Track, PendingCount);
		T["pending_count"] = PendingCount;
		return T;
	}

	sol::object TrackCellObject(sol::state_view Lua, const NeoPlaytestTrack::FCell& Cell)
	{
		switch (Cell.Kind)
		{
		case NeoPlaytestTrack::FCell::EKind::Number: return sol::make_object(Lua, Cell.Number);
		case NeoPlaytestTrack::FCell::EKind::Text:   return sol::make_object(Lua, std::string(TCHAR_TO_UTF8(*Cell.Text)));
		default:                   return sol::make_object(Lua, false);
		}
	}

	sol::table TrackDataTable(sol::state_view Lua, const NeoPlaytestTrack::FTrack& Track)
	{
		sol::table T = TrackStatusTable(Lua, Track);
		T["columns"] = TrackColumnsTable(Lua, Track);
		sol::table Time = Lua.create_table();
		sol::table Frame = Lua.create_table();
		for (int32 I = 0; I < Track.Time.Num(); ++I)
		{
			Time[I + 1] = Track.Time[I];
			Frame[I + 1] = static_cast<double>(Track.Frame[I]);
		}
		T["time"] = Time;
		T["frame"] = Frame;
		sol::table Series = Lua.create_table();
		for (int32 C = 0; C < Track.Spec.Columns.Num(); ++C)
		{
			sol::table Values = Lua.create_table();
			const TArray<NeoPlaytestTrack::FCell>& Cells = Track.Series[C];
			for (int32 I = 0; I < Cells.Num(); ++I)
			{
				Values[I + 1] = TrackCellObject(Lua, Cells[I]);
			}
			Series[TCHAR_TO_UTF8(*Track.Spec.Columns[C].Name)] = Values;
		}
		T["series"] = Series;
		sol::table Gaps = Lua.create_table();
		for (int32 G = 0; G < Track.Gaps.Num(); ++G)
		{
			sol::table Gap = Lua.create_table();
			Gap["target"] = TCHAR_TO_UTF8(*Track.Spec.Targets[Track.Gaps[G].TargetIndex].DisplayName);
			Gap["from_index"] = Track.Gaps[G].FromSample + 1;
			Gap["to_index"] = Track.Gaps[G].ToSample + 1;
			Gaps[G + 1] = Gap;
		}
		T["gaps"] = Gaps;
		T["gap_count"] = Track.Gaps.Num();
		return T;
	}

	sol::table TrackSummaryTable(sol::state_view Lua, const NeoPlaytestTrack::FTrack& Track)
	{
		sol::table Summary = Lua.create_table();
		for (int32 C = 0; C < Track.Spec.Columns.Num(); ++C)
		{
			const TArray<NeoPlaytestTrack::FCell>& Cells = Track.Series[C];
			sol::table S = Lua.create_table();
			int32 Missing = 0;
			int32 Count = 0;
			double Min = TNumericLimits<double>::Max();
			double Max = TNumericLimits<double>::Lowest();
			double Sum = 0.0;
			const NeoPlaytestTrack::FCell* First = nullptr;
			const NeoPlaytestTrack::FCell* Last = nullptr;
			int32 Changes = 0;
			TSet<FString> Distinct;
			for (const NeoPlaytestTrack::FCell& Cell : Cells)
			{
				if (Cell.Kind == NeoPlaytestTrack::FCell::EKind::Empty)
				{
					++Missing;
					continue;
				}
				if (!First) First = &Cell;
				if (Last && Cell.Kind == NeoPlaytestTrack::FCell::EKind::Text && Cell.Text != Last->Text) ++Changes;
				if (Last && Cell.Kind == NeoPlaytestTrack::FCell::EKind::Number && Cell.Number != Last->Number) ++Changes;
				Last = &Cell;
				++Count;
				if (Cell.Kind == NeoPlaytestTrack::FCell::EKind::Number)
				{
					Min = FMath::Min(Min, Cell.Number);
					Max = FMath::Max(Max, Cell.Number);
					Sum += Cell.Number;
				}
				else
				{
					Distinct.Add(Cell.Text);
				}
			}
			S["sample_count"] = Count;
			S["missing_count"] = Missing;
			S["change_count"] = Changes;
			if (First)
			{
				S["first"] = TrackCellObject(Lua, *First);
				S["last"] = TrackCellObject(Lua, *Last);
				if (First->Kind == NeoPlaytestTrack::FCell::EKind::Number)
				{
					S["min"] = Min;
					S["max"] = Max;
					S["mean"] = Sum / Count;
					S["delta"] = Last->Number - First->Number;
				}
				else
				{
					S["distinct_count"] = Distinct.Num();
				}
			}
			Summary[TCHAR_TO_UTF8(*Track.Spec.Columns[C].Name)] = S;
		}
		return Summary;
	}

	NeoPlaytestTrack::FTrack* TrackResolve(const sol::optional<sol::table>& OptsOpt, sol::state_view Lua, sol::table& OutFail)
	{
		FString Id;
		if (OptsOpt.has_value())
		{
			Id = NeoLuaStr::ToFString(OptsOpt.value().get_or<std::string>("id", ""));
		}
		FString Status;
		FString Error;
		NeoPlaytestTrack::FTrack* Track = NeoPlaytestTrack::FRegistry::Get().Resolve(Id, Status, Error);
		if (!Track)
		{
			OutFail = TrackFail(Lua, Status, Error);
		}
		return Track;
	}
}

static TArray<FLuaFunctionDoc> PlaytestTrackDocs = {
	{ TEXT("playtest_track_start(opts)"),
	  TEXT("Sample live PIE actors every tick into columns stamped with PIE time and frame. opts: {pie_instance=0, tracks={{label|actor|class|tag, component?, properties={...}, transform=true, location, rotation, scale, velocity, socket='name'}}, every_n_ticks=1, max_samples=600, max_seconds=30, allow_late_spawn=false, name=''}. Returns {id, columns, pending}. The track survives across execute_script calls; keep id."),
	  TEXT("table") },
	{ TEXT("playtest_track_stop(opts?)"),
	  TEXT("Stop a track and return its data: time[], frame[], series{column=array} (missing samples are false), gaps[], stopped_reason. opts: {id}."),
	  TEXT("table") },
	{ TEXT("playtest_track_status(opts?)"),
	  TEXT("Live status of one track (opts.id, include_data=false) or the list of all known tracks when no id is given."),
	  TEXT("table") },
	{ TEXT("playtest_track_summary(opts?)"),
	  TEXT("Per-column first/last/min/max/mean/delta/change_count for a track without paging through samples. opts: {id}."),
	  TEXT("table") },
	{ TEXT("playtest_track_join(opts)"),
	  TEXT("Align marks to track samples by PIE time. opts: {id, marks={{name, game_time}}, recording=<playtest_record summary>, tolerance=0.05}. Returns rows[]={mark, time, sample_index, dt, within_tolerance}."),
	  TEXT("table") },
	{ TEXT("playtest_track_forget(opts)"),
	  TEXT("Drop a stopped track from memory. opts: {id}."),
	  TEXT("table") },
};

REGISTER_LUA_BINDING(PlaytestTrack, PlaytestTrackDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("playtest_track_start", [](sol::table Opts, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		NeoPlaytestTrack::FTrackSpec Spec;
		FString Status;
		FString Error;
		if (!TrackParseSpec(Opts, Spec, Status, Error))
		{
			return TrackFail(LuaView, Status, Error);
		}
		TArray<AActor*> Candidates;
		NeoPlaytestTrack::FTrack* Track = NeoPlaytestTrack::FRegistry::Get().Start(MoveTemp(Spec), Status, Error, &Candidates);
		if (!Track)
		{
			sol::table Fail = TrackFail(LuaView, Status, Error);
			if (Candidates.Num() > 0)
			{
				Fail["candidates"] = NeoPlaytestSel::MakeCandidatesTable(LuaView, Candidates);
			}
			return Fail;
		}
		sol::table Result = TrackOk(LuaView, TEXT("Track started."));
		Result["id"] = TCHAR_TO_UTF8(*Track->Id);
		Result["track"] = TrackStatusTable(LuaView, *Track);
		Result["columns"] = TrackColumnsTable(LuaView, *Track);
		Result["column_count"] = Track->Spec.Columns.Num();
		int32 PendingCount = 0;
		Result["pending"] = TrackPendingTable(LuaView, *Track, PendingCount);
		Result["pending_count"] = PendingCount;
		Result["t0_pie_seconds"] = Track->T0;
		return Result;
	});

	Lua.set_function("playtest_track_stop", [](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Fail;
		NeoPlaytestTrack::FTrack* Track = TrackResolve(OptsOpt, LuaView, Fail);
		if (!Track)
		{
			return Fail;
		}
		const bool bWasActive = NeoPlaytestTrack::FRegistry::Get().Stop(*Track, TEXT("manual"));
		sol::table Result = TrackOk(LuaView, bWasActive ? TEXT("Track stopped.") : TEXT("Track was already stopped."));
		Result["id"] = TCHAR_TO_UTF8(*Track->Id);
		Result["track"] = TrackDataTable(LuaView, *Track);
		return Result;
	});

	Lua.set_function("playtest_track_status", [](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		const FString Id = OptsOpt.has_value() ? NeoLuaStr::ToFString(OptsOpt.value().get_or<std::string>("id", "")) : FString();
		if (Id.IsEmpty())
		{
			TArray<NeoPlaytestTrack::FTrack*> All;
			NeoPlaytestTrack::FRegistry::Get().List(All);
			sol::table Result = TrackOk(LuaView, FString::Printf(TEXT("%d track(s) known."), All.Num()));
			Result["track_count"] = All.Num();
			sol::table List = LuaView.create_table();
			for (int32 I = 0; I < All.Num(); ++I)
			{
				List[I + 1] = TrackStatusTable(LuaView, *All[I]);
			}
			Result["tracks"] = List;
			return Result;
		}
		sol::table Fail;
		NeoPlaytestTrack::FTrack* Track = TrackResolve(OptsOpt, LuaView, Fail);
		if (!Track)
		{
			return Fail;
		}
		bool bIncludeData = false;
		FString Error;
		if (!TrackReadBool(OptsOpt.value(), "include_data", bIncludeData, Error))
		{
			return TrackFail(LuaView, TEXT("invalid_request"), Error);
		}
		sol::table Result = TrackOk(LuaView, TEXT("Track status."));
		Result["id"] = TCHAR_TO_UTF8(*Track->Id);
		Result["track"] = bIncludeData ? TrackDataTable(LuaView, *Track) : TrackStatusTable(LuaView, *Track);
		return Result;
	});

	Lua.set_function("playtest_track_summary", [](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Fail;
		NeoPlaytestTrack::FTrack* Track = TrackResolve(OptsOpt, LuaView, Fail);
		if (!Track)
		{
			return Fail;
		}
		sol::table Result = TrackOk(LuaView, TEXT("Track summary."));
		Result["id"] = TCHAR_TO_UTF8(*Track->Id);
		Result["sample_count"] = Track->Time.Num();
		Result["duration"] = Track->Time.Num() > 0 ? Track->Time.Last() - Track->Time[0] : 0.0;
		Result["columns"] = TrackSummaryTable(LuaView, *Track);
		return Result;
	});

	Lua.set_function("playtest_track_join", [](sol::table Opts, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Fail;
		NeoPlaytestTrack::FTrack* Track = TrackResolve(Opts, LuaView, Fail);
		if (!Track)
		{
			return Fail;
		}
		double Tolerance = 0.05;
		FString Error;
		if (!TrackReadNumber(Opts, "tolerance", 0.0, 10.0, Tolerance, Error))
		{
			return TrackFail(LuaView, TEXT("invalid_request"), Error);
		}
		double MarksBase = Track->T0;
		sol::object MarksObj = Opts["marks"];
		if (TrackHas(Opts, "recording"))
		{
			const sol::object RecObj = Opts["recording"];
			if (!RecObj.is<sol::table>())
			{
				return TrackFail(LuaView, TEXT("invalid_request"), TEXT("recording must be a playtest_record summary table."));
			}
			const sol::table Rec = RecObj.as<sol::table>();
			MarksBase = Rec.get_or("started_game_time", 0.0);
			MarksObj = Rec["marks"];
		}
		if (!MarksObj.is<sol::table>())
		{
			return TrackFail(LuaView, TEXT("invalid_request"), TEXT("Pass marks={{name, game_time}} or recording=<summary>."));
		}
		sol::table Rows = LuaView.create_table();
		int32 RowCount = 0;
		int32 Within = 0;
		for (const auto& Pair : MarksObj.as<sol::table>())
		{
			if (!Pair.second.is<sol::table>())
			{
				continue;
			}
			const sol::table Mark = Pair.second.as<sol::table>();
			const double MarkAbs = MarksBase + Mark.get_or("game_time", 0.0);
			int32 Best = INDEX_NONE;
			double BestDt = TNumericLimits<double>::Max();
			for (int32 I = 0; I < Track->Time.Num(); ++I)
			{
				const double Dt = FMath::Abs(Track->T0 + Track->Time[I] - MarkAbs);
				if (Dt < BestDt)
				{
					BestDt = Dt;
					Best = I;
				}
			}
			sol::table Row = LuaView.create_table();
			Row["mark"] = Mark.get_or<std::string>("name", "");
			Row["mark_game_time"] = MarkAbs - Track->T0;
			if (Best != INDEX_NONE)
			{
				Row["sample_index"] = Best + 1;
				Row["time"] = Track->Time[Best];
				Row["dt"] = Track->T0 + Track->Time[Best] - MarkAbs;
				Row["within_tolerance"] = BestDt <= Tolerance;
				Within += BestDt <= Tolerance ? 1 : 0;
			}
			else
			{
				Row["within_tolerance"] = false;
			}
			Rows[++RowCount] = Row;
		}
		sol::table Result = TrackOk(LuaView, FString::Printf(TEXT("Joined %d mark(s)."), RowCount));
		Result["id"] = TCHAR_TO_UTF8(*Track->Id);
		Result["row_count"] = RowCount;
		Result["within_tolerance_count"] = Within;
		Result["rows"] = Rows;
		return Result;
	});

	Lua.set_function("playtest_track_forget", [](sol::table Opts, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		const FString Id = NeoLuaStr::ToFString(Opts.get_or<std::string>("id", ""));
		if (Id.IsEmpty())
		{
			return TrackFail(LuaView, TEXT("invalid_request"), TEXT("id is required."));
		}
		NeoPlaytestTrack::FTrack* Track = NeoPlaytestTrack::FRegistry::Get().Find(Id);
		if (!Track)
		{
			return TrackFail(LuaView, TEXT("unknown_track"), FString::Printf(TEXT("No track with id '%s'."), *Id));
		}
		if (Track->bActive)
		{
			return TrackFail(LuaView, TEXT("busy"), TEXT("Stop the track before forgetting it."));
		}
		NeoPlaytestTrack::FRegistry::Get().Forget(Id);
		sol::table Result = TrackOk(LuaView, TEXT("Track forgotten."));
		Result["id"] = TCHAR_TO_UTF8(*Id);
		Result["forgotten"] = true;
		return Result;
	});
});
