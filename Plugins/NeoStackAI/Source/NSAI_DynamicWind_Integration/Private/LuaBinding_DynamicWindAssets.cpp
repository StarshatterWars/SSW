// Copyright 2026 Betide Studio. All Rights Reserved.
//
// dynamic_wind_convert / dynamic_wind_import / dynamic_wind_skeletal_data /
// dynamic_wind_set_skeletal_data.
#include "DynamicWindExtensionBinding.h"
#ifndef WITH_NSAI_DYNAMICWIND_INTEGRATION
#define WITH_NSAI_DYNAMICWIND_INTEGRATION 0
#endif
#if WITH_NSAI_DYNAMICWIND_INTEGRATION
#include "DynamicWindBridge.h"
#include "DynamicWindLuaCommon.h"
#include "Lua/LuaAssetResolver.h"
#include "DynamicWindSkeletalData.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"

namespace NSAIDynamicWindExtension
{
namespace
{
bool ReadSimulationGroups(const sol::object& Value, TArray<FDynamicWindSimulationGroupData>& Out, FString& OutError)
{
	using namespace NSAIDynamicWindLua;
	if (!Value.is<sol::table>())
	{
		OutError = TEXT("simulation_groups must be an array of group tables");
		return false;
	}
	sol::table Groups = Value.as<sol::table>();
	const int32 Num = static_cast<int32>(Groups.size());
	Out.Reset();
	for (int32 Index = 1; Index <= Num; ++Index)
	{
		sol::object Entry = Groups[Index];
		if (!Entry.is<sol::table>())
		{
			OutError = FString::Printf(TEXT("simulation_groups[%d] must be a table"), Index);
			return false;
		}
		sol::table G = Entry.as<sol::table>();
		static const TSet<FString> Allowed { TEXT("influence"), TEXT("dual_influence"), TEXT("min_influence"), TEXT("max_influence"), TEXT("shift_top"), TEXT("is_trunk") };
		if (!CheckKeys(G, Allowed, OutError))
		{
			OutError = FString::Printf(TEXT("simulation_groups[%d]: %s"), Index, *OutError);
			return false;
		}
		TOptional<double> Influence, MinInfluence, MaxInfluence, ShiftTop;
		TOptional<bool> Dual, Trunk;
		if (!ReadNumber(G, "influence", Influence, OutError)
			|| !ReadBool(G, "dual_influence", Dual, OutError)
			|| !ReadNumber(G, "min_influence", MinInfluence, OutError)
			|| !ReadNumber(G, "max_influence", MaxInfluence, OutError)
			|| !ReadNumber(G, "shift_top", ShiftTop, OutError)
			|| !ReadBool(G, "is_trunk", Trunk, OutError))
		{
			OutError = FString::Printf(TEXT("simulation_groups[%d]: %s"), Index, *OutError);
			return false;
		}
		FDynamicWindSimulationGroupData Group;
		Group.Influence = static_cast<float>(Influence.Get(0.0));
		Group.bUseDualInfluence = Dual.Get(false);
		Group.MinInfluence = static_cast<float>(MinInfluence.Get(0.0));
		Group.MaxInfluence = static_cast<float>(MaxInfluence.Get(0.0));
		Group.ShiftTop = static_cast<float>(ShiftTop.Get(0.0));
		Group.bIsTrunkGroup = Trunk.Get(false);
		Out.Add(Group);
	}
	return true;
}

bool ReadJoints(const sol::object& Value, TArray<FDynamicWindJointImportData>& Out, FString& OutError)
{
	using namespace NSAIDynamicWindLua;
	if (!Value.is<sol::table>())
	{
		OutError = TEXT("joints must be an array of {joint='BoneName', group=int} tables");
		return false;
	}
	sol::table Joints = Value.as<sol::table>();
	const int32 Num = static_cast<int32>(Joints.size());
	Out.Reset();
	for (int32 Index = 1; Index <= Num; ++Index)
	{
		sol::object Entry = Joints[Index];
		if (!Entry.is<sol::table>())
		{
			OutError = FString::Printf(TEXT("joints[%d] must be a table"), Index);
			return false;
		}
		sol::table J = Entry.as<sol::table>();
		static const TSet<FString> Allowed { TEXT("joint"), TEXT("group") };
		if (!CheckKeys(J, Allowed, OutError))
		{
			OutError = FString::Printf(TEXT("joints[%d]: %s"), Index, *OutError);
			return false;
		}
		TOptional<FString> Joint;
		TOptional<double> Group;
		if (!ReadString(J, "joint", Joint, OutError) || !ReadNumber(J, "group", Group, OutError))
		{
			OutError = FString::Printf(TEXT("joints[%d]: %s"), Index, *OutError);
			return false;
		}
		if (!Joint.IsSet() || Joint.GetValue().IsEmpty())
		{
			OutError = FString::Printf(TEXT("joints[%d]: joint name is required"), Index);
			return false;
		}
		const double GroupValue = Group.Get(0.0);
		if (GroupValue != FMath::FloorToDouble(GroupValue) || GroupValue < 0.0)
		{
			OutError = FString::Printf(TEXT("joints[%d]: group must be a non-negative integer"), Index);
			return false;
		}
		FDynamicWindJointImportData Data;
		Data.JointName = FName(*Joint.GetValue());
		Data.SimulationGroupIndex = static_cast<int32>(GroupValue);
		Out.Add(Data);
	}
	return true;
}

sol::table SkeletalDataTable(sol::state_view Lua, USkeletalMesh* Mesh)
{
	using namespace NSAIDynamicWindLua;
	sol::table T = Ok(Lua);
	T["skeletal_mesh"] = Str(Mesh->GetPathName());
	UDynamicWindSkeletalData* Data = NSAIDynamicWind::FindSkeletalData(Mesh);
	T["present"] = Data != nullptr;
	if (!Data)
	{
		return T;
	}
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	auto BoneName = [&Ref](int32 Index) -> std::string
	{
		return Ref.IsValidIndex(Index) ? Str(Ref.GetBoneName(Index).ToString()) : Str(FString::Printf(TEXT("<invalid %d>"), Index));
	};
	T["enabled"] = Data->bIsEnabled;
	T["ground_cover"] = Data->bIsGroundCover;
	T["gust_attenuation"] = Data->GustAttenuation;
	T["hash"] = Str(FString::Printf(TEXT("%llu"), Data->GetSkeletalDataHash()));
	T["hash_nonzero"] = Data->GetSkeletalDataHash() != 0;
	sol::table Groups = Lua.create_table();
	for (int32 Index = 0; Index < Data->SimulationGroups.Num(); ++Index)
	{
		const FDynamicWindSimulationGroupData& G = Data->SimulationGroups[Index];
		sol::table Group = Lua.create_table();
		Group["index"] = Index;
		Group["influence"] = G.Influence;
		Group["dual_influence"] = G.bUseDualInfluence;
		Group["min_influence"] = G.MinInfluence;
		Group["max_influence"] = G.MaxInfluence;
		Group["shift_top"] = G.ShiftTop;
		Group["is_trunk"] = G.bIsTrunkGroup;
		Groups[Index + 1] = Group;
	}
	T["simulation_groups"] = Groups;
	T["group_count"] = Data->SimulationGroups.Num();
	sol::table GroupBones = Lua.create_table();
	int32 Assigned = 0;
	int32 Slot = 1;
	for (const FDynamicWindSimulationGroupBoneLookup& Lookup : Data->SimulationGroupBones)
	{
		sol::table Entry = Lua.create_table();
		Entry["group"] = Lookup.SimulationGroupIndex;
		sol::table Bones = Lua.create_table();
		TArray<int32> Sorted = Lookup.BoneIndices.Array();
		Sorted.Sort();
		int32 BoneSlot = 1;
		for (const int32 BoneIndex : Sorted)
		{
			Bones[BoneSlot++] = BoneName(BoneIndex);
		}
		Assigned += Sorted.Num();
		Entry["bones"] = Bones;
		GroupBones[Slot++] = Entry;
	}
	T["group_bones"] = GroupBones;
	T["assigned_bones"] = Assigned;
	sol::table Chains = Lua.create_table();
	TArray<int32> Origins;
	Data->BoneChains.GetKeys(Origins);
	Origins.Sort();
	Slot = 1;
	for (const int32 Origin : Origins)
	{
		const FDynamicWindBoneChainData& Chain = Data->BoneChains[Origin];
		sol::table Entry = Lua.create_table();
		Entry["origin_bone"] = BoneName(Origin);
		Entry["origin_bone_index"] = Origin;
		Entry["num_bones"] = static_cast<int32>(Chain.NumBones);
		Entry["chain_length"] = Chain.ChainLength;
		Chains[Slot++] = Entry;
	}
	T["bone_chains"] = Chains;
	T["chain_count"] = Origins.Num();
	return T;
}
}

void BindDynamicWindAssetLua(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace NSAIDynamicWindLua;
	// ----------------------------------------------------------- convert
	Lua.set_function("dynamic_wind_convert", [&Session](const std::string& StaticMeshPath, const std::string& TexturePath, sol::table Options, sol::this_state S) -> sol::table
	{
		sol::state_view L(S);
		const TCHAR* Verb = TEXT("dynamic_wind_convert");
		FString Error;
		static const TSet<FString> Allowed { TEXT("uv_index"), TEXT("output"), TEXT("skeleton"), TEXT("nanite"), TEXT("overwrite") };
		if (!CheckKeys(Options, Allowed, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		TOptional<double> UVIndex;
		TOptional<FString> Output, Skeleton;
		TOptional<bool> Nanite, Overwrite;
		if (!ReadNumber(Options, "uv_index", UVIndex, Error)
			|| !ReadString(Options, "output", Output, Error)
			|| !ReadString(Options, "skeleton", Skeleton, Error)
			|| !ReadBool(Options, "nanite", Nanite, Error)
			|| !ReadBool(Options, "overwrite", Overwrite, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		if (!UVIndex.IsSet() || UVIndex.GetValue() != FMath::FloorToDouble(UVIndex.GetValue()) || UVIndex.GetValue() < 0.0 || UVIndex.GetValue() > 7.0)
		{
			return Fail(L, Session, Verb, TEXT("uv_index (0-based mesh UV channel holding the pivot UVs, 0..7) is required"));
		}
		if (!Output.IsSet() || Output.GetValue().IsEmpty())
		{
			return Fail(L, Session, Verb, TEXT("output (package path of the new skeletal mesh) is required"));
		}
		NSAIDynamicWind::FConvertRequest Request;
		Request.StaticMeshPath = NeoLuaStr::ToFString(StaticMeshPath);
		Request.TexturePath = NeoLuaStr::ToFString(TexturePath);
		Request.UVIndex = static_cast<int32>(UVIndex.GetValue());
		Request.OutputPath = Output.GetValue();
		Request.SkeletonPath = Skeleton.Get(FString());
		Request.Nanite = Nanite;
		Request.bOverwrite = Overwrite.Get(false);

		// Session edit gate runs on the packages this verb will create.
		const FString OutputPackage = NeoLuaAsset::ToPackagePath(NeoLuaAsset::NormalizePath(Request.OutputPath));
		if (!Session.EnsurePackageNameEditable(OutputPackage, TEXT("dynamic_wind_convert")))
		{
			return Fail(L, Session, Verb, Session.EditAccessFailure.IsEmpty() ? TEXT("output package is not editable") : Session.EditAccessFailure);
		}

		NSAIDynamicWind::FConvertResult Result;
		if (!NSAIDynamicWind::Convert(Request, Result, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		sol::table T = Ok(L);
		T["skeletal_mesh"] = Str(Result.SkeletalMesh->GetPathName());
		T["skeleton"] = Str(Result.Skeleton->GetPathName());
		T["bone_count"] = Result.BoneCount;
		sol::table Bones = L.create_table();
		Bones["root"] = Result.RootBones;
		Bones["trunks"] = Result.TrunkBones;
		Bones["branches"] = Result.BranchBones;
		Bones["leaves"] = Result.LeafBones;
		T["bones"] = Bones;
		T["uv_channels"] = Result.UVChannels;
		T["nanite_enabled"] = Result.bNaniteEnabled;
		T["used_hires_source"] = Result.bUsedHiResSource;
		T["texture_format"] = Str(Result.TextureFormat);
		Session.Log(FString::Printf(TEXT("[OK] dynamic_wind_convert -> %s (%d bones: %d trunk, %d branch, %d leaf)"),
			*Result.SkeletalMesh->GetPathName(), Result.BoneCount, Result.TrunkBones, Result.BranchBones, Result.LeafBones));
		return T;
	});

	// ------------------------------------------------------------ import
	Lua.set_function("dynamic_wind_import", [&Session](const std::string& MeshPath, sol::table Options, sol::this_state S) -> sol::table
	{
		sol::state_view L(S);
		const TCHAR* Verb = TEXT("dynamic_wind_import");
		FString Error;
		const FString MeshPathStr = NeoLuaStr::ToFString(MeshPath);
		USkeletalMesh* Mesh = NeoLuaAsset::Resolve<USkeletalMesh>(MeshPathStr);
		if (!Mesh)
		{
			return Fail(L, Session, Verb, TEXT("skeletal mesh not found: ") + MeshPathStr);
		}
		static const TSet<FString> Allowed { TEXT("file"), TEXT("joints"), TEXT("simulation_groups"), TEXT("ground_cover"), TEXT("gust_attenuation"), TEXT("auto_groups") };
		if (!CheckKeys(Options, Allowed, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		TOptional<FString> File;
		TOptional<bool> GroundCover, AutoGroups;
		TOptional<double> GustAttenuation;
		if (!ReadString(Options, "file", File, Error)
			|| !ReadBool(Options, "ground_cover", GroundCover, Error)
			|| !ReadNumber(Options, "gust_attenuation", GustAttenuation, Error)
			|| !ReadBool(Options, "auto_groups", AutoGroups, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		sol::object JointsObj = Options["joints"];
		sol::object GroupsObj = Options["simulation_groups"];
		const bool bFile = File.IsSet();
		const bool bInline = JointsObj.valid();
		const bool bAuto = AutoGroups.Get(false);
		if ((bFile ? 1 : 0) + (bInline ? 1 : 0) + (bAuto ? 1 : 0) != 1)
		{
			return Fail(L, Session, Verb, TEXT("pass exactly one of file, joints or auto_groups=true"));
		}
		if (bFile && (GroupsObj.valid() || GroundCover.IsSet() || GustAttenuation.IsSet()))
		{
			return Fail(L, Session, Verb, TEXT("file carries its own SimulationGroups/bIsGroundCover/GustAttenuation; do not combine it with inline keys"));
		}

		FDynamicWindSkeletalImportData Data;
		if (bFile)
		{
			if (!NSAIDynamicWind::LoadImportDataFromFile(File.GetValue(), Data, Error))
			{
				return Fail(L, Session, Verb, Error);
			}
		}
		else if (bAuto)
		{
			if (!NSAIDynamicWind::BuildAutoGroups(*Mesh, Data, Error))
			{
				return Fail(L, Session, Verb, Error);
			}
		}
		else
		{
			if (!ReadJoints(JointsObj, Data.Joints, Error))
			{
				return Fail(L, Session, Verb, Error);
			}
			if (GroupsObj.valid() && !ReadSimulationGroups(GroupsObj, Data.SimulationGroups, Error))
			{
				return Fail(L, Session, Verb, Error);
			}
		}
		if (!bFile)
		{
			Data.bIsGroundCover = GroundCover.Get(false);
			Data.GustAttenuation = static_cast<float>(GustAttenuation.Get(0.0));
		}

		TArray<FString> Unknown;
		if (!NSAIDynamicWind::ValidateImportData(*Mesh, Data, Unknown, Error))
		{
			sol::table T = Fail(L, Session, Verb, Error);
			sol::table UnknownTable = L.create_table();
			for (int32 Index = 0; Index < Unknown.Num(); ++Index)
			{
				UnknownTable[Index + 1] = Str(Unknown[Index]);
			}
			T["unknown_joints"] = UnknownTable;
			return T;
		}
		if (!Session.EnsureAssetEditable(Mesh, TEXT("dynamic_wind_import")))
		{
			return Fail(L, Session, Verb, Session.EditAccessFailure.IsEmpty() ? TEXT("skeletal mesh is not editable") : Session.EditAccessFailure);
		}
		NSAIDynamicWind::FImportResult Result;
		if (!NSAIDynamicWind::Import(*Mesh, Data, Result, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		sol::table T = Ok(L);
		T["skeletal_mesh"] = Str(Mesh->GetPathName());
		T["enabled"] = Result.bEnabled;
		T["group_count"] = Result.GroupCount;
		T["assigned_bones"] = Result.AssignedBones;
		T["chain_count"] = Result.ChainCount;
		T["hash"] = Str(FString::Printf(TEXT("%llu"), Result.Hash));
		T["hash_nonzero"] = Result.Hash != 0;
		T["unknown_joints"] = L.create_table();
		Session.Log(FString::Printf(TEXT("[OK] dynamic_wind_import -> %s (%d groups, %d bones, %d chains)"),
			*Mesh->GetPathName(), Result.GroupCount, Result.AssignedBones, Result.ChainCount));
		return T;
	});

	// ----------------------------------------------------- skeletal data
	Lua.set_function("dynamic_wind_skeletal_data", [&Session](const std::string& MeshPath, sol::this_state S) -> sol::table
	{
		sol::state_view L(S);
		const FString MeshPathStr = NeoLuaStr::ToFString(MeshPath);
		USkeletalMesh* Mesh = NeoLuaAsset::Resolve<USkeletalMesh>(MeshPathStr);
		if (!Mesh)
		{
			return Fail(L, Session, TEXT("dynamic_wind_skeletal_data"), TEXT("skeletal mesh not found: ") + MeshPathStr);
		}
		return SkeletalDataTable(L, Mesh);
	});

	Lua.set_function("dynamic_wind_set_skeletal_data", [&Session](const std::string& MeshPath, sol::table Options, sol::this_state S) -> sol::table
	{
		sol::state_view L(S);
		const TCHAR* Verb = TEXT("dynamic_wind_set_skeletal_data");
		FString Error;
		const FString MeshPathStr = NeoLuaStr::ToFString(MeshPath);
		USkeletalMesh* Mesh = NeoLuaAsset::Resolve<USkeletalMesh>(MeshPathStr);
		if (!Mesh)
		{
			return Fail(L, Session, Verb, TEXT("skeletal mesh not found: ") + MeshPathStr);
		}
		static const TSet<FString> Allowed { TEXT("enabled"), TEXT("ground_cover"), TEXT("gust_attenuation"), TEXT("simulation_groups") };
		if (!CheckKeys(Options, Allowed, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		NSAIDynamicWind::FSkeletalDataEdit Edit;
		TOptional<double> Gust;
		if (!ReadBool(Options, "enabled", Edit.Enabled, Error)
			|| !ReadBool(Options, "ground_cover", Edit.GroundCover, Error)
			|| !ReadNumber(Options, "gust_attenuation", Gust, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		if (Gust.IsSet())
		{
			Edit.GustAttenuation = static_cast<float>(Gust.GetValue());
		}
		sol::object GroupsObj = Options["simulation_groups"];
		if (GroupsObj.valid())
		{
			TArray<FDynamicWindSimulationGroupData> Groups;
			if (!ReadSimulationGroups(GroupsObj, Groups, Error))
			{
				return Fail(L, Session, Verb, Error);
			}
			Edit.SimulationGroups = MoveTemp(Groups);
		}
		if (!NSAIDynamicWind::FindSkeletalData(Mesh))
		{
			return Fail(L, Session, Verb, MeshPathStr + TEXT(" has no Dynamic Wind skeletal data; run dynamic_wind_import first"));
		}
		if (!Session.EnsureAssetEditable(Mesh, TEXT("dynamic_wind_set_skeletal_data")))
		{
			return Fail(L, Session, Verb, Session.EditAccessFailure.IsEmpty() ? TEXT("skeletal mesh is not editable") : Session.EditAccessFailure);
		}
		if (!NSAIDynamicWind::SetSkeletalData(*Mesh, Edit, Error))
		{
			return Fail(L, Session, Verb, Error);
		}
		Session.Log(FString::Printf(TEXT("[OK] dynamic_wind_set_skeletal_data -> %s"), *Mesh->GetPathName()));
		return SkeletalDataTable(L, Mesh);
	});
}
}
#endif
