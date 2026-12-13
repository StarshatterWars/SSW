// Copyright 2025-2026 Betide Studio. All Rights Reserved.
#include "MeshTerrainExtensionBinding.h"
#include "Lua/LuaPropertyTable.h"
#include "MeshTerrainImportBinding.h"
#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionModifierActor.h"
#include "MeshPartitionRectangleGenerator.h"
#include "Modifiers/MeshPartitionNoiseModifier.h"
#include "Modifiers/MeshPartitionBooleanModifier.h"
#include "Modifiers/MeshPartitionMeshBasedModifierBase.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaAssetResolver.h"
#include "Engine/StaticMesh.h"
#include "UObject/UObjectIterator.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"
#include "UObject/Package.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NSAIMeshTerrainExtension
{
namespace
{
UWorld* World() { return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr; }
std::string Str(const FString& S) { return TCHAR_TO_UTF8(*S); }
struct FDirtySnapshot
{
 TMap<UPackage*,bool> Packages;
 void Add(UObject* O) { if (O) { for (UPackage* P : {O->GetPackage(),O->GetOutermost()}) if (P && !Packages.Contains(P)) Packages.Add(P,P->IsDirty()); } }
 void Restore() const { for (const auto& Pair : Packages) Pair.Key->SetDirtyFlag(Pair.Value); }
};
sol::object Fail(sol::state& L, FLuaSessionData& S, const FString& Message)
{
 S.Log(TEXT("[FAIL] mesh_terrain -> ") + Message);
 return sol::make_object(L, sol::lua_nil);
}
UE::MeshPartition::AMeshPartition* Resolve(const FString& Path)
{
 using namespace UE::MeshPartition;
 if (!IsInGameThread() || !World() || GEditor->PlayWorld) return nullptr;
 AMeshPartition* T=FindObject<AMeshPartition>(nullptr,*Path);
 return IsValid(T) && T->GetWorld() == World() && !T->IsActorBeingDestroyed() ? T : nullptr;
}
UE::MeshPartition::UModifierComponent* ResolveModifier(UE::MeshPartition::AMeshPartition* T,const std::string& Id)
{
 using namespace UE::MeshPartition;
 if (!T) return nullptr;
 UModifierComponent* C=FindObject<UModifierComponent>(nullptr,UTF8_TO_TCHAR(Id.c_str()));
 return IsValid(C) && C->GetWorld() == T->GetWorld() && C->GetAffectedMeshPartition() == T &&
  IsValid(C->GetOwner()) && !C->GetOwner()->IsActorBeingDestroyed() ? C : nullptr;
}
TArray<UE::MeshPartition::UModifierComponent*> Modifiers(UE::MeshPartition::AMeshPartition* Terrain)
{
 using namespace UE::MeshPartition;
 TArray<UModifierComponent*> Result;
 if (!Terrain || !World()) return Result;
 if (auto* Editor=Cast<UMeshPartitionEditorComponent>(Terrain->GetMeshPartitionComponent()))
 {
  // Engine fast-path returns immediately unless assignment/streaming changed.
  // Refresh once when dirty so immediate add -> list is accurate before a tick.
  Editor->UpdateModifierList();
  Result=Editor->GetModifiersFiltered([](const UModifierComponent* C){return IsValid(C) && IsValid(C->GetOwner()) && !C->GetOwner()->IsActorBeingDestroyed();});
 }
 Result.Sort([](const UModifierComponent& A, const UModifierComponent& B) { return A.GetPathName() < B.GetPathName(); });
 return Result;
}
FString ModifierKindOf(const UClass* Class);
sol::table ModifierSettings(sol::state& L,const UObject* Object);
sol::table ModifierInfo(sol::state& L, UE::MeshPartition::UModifierComponent* C)
{
 using namespace UE::MeshPartition;
 sol::table R = L.create_table();
 R["id"] = Str(C->GetPathName()); R["actor_path"] = Str(C->GetOwner()->GetPathName());
 R["class"] = Str(C->GetClass()->GetPathName()); R["base"] = C->IsBase();
 R["kind"] = Str(ModifierKindOf(C->GetClass())); R["properties"] = ModifierSettings(L,C);
 R["priority"] = C->GetPriority(); R["layer"] = Str(C->GetPriorityLayer().ToString());
 R["disabled"] = C->GetIsDisabledFlag(); R["temporarily_disabled_in_editor"] = C->IsTemporarilyDisabledInEditor();
 auto Vector = [&L](const FVector& V) { sol::table T = L.create_table(); T["x"] = V.X; T["y"] = V.Y; T["z"] = V.Z; return T; };
 R["location"] = Vector(C->GetComponentLocation()); R["scale"] = Vector(C->GetComponentScale());
 {
  // World-space bounds of the source actor (the terrain actor itself has no primitives; its
  // compiled sections are streamed). Callers use this to size PCG volumes or placement areas.
  FVector Origin, Extent; C->GetOwner()->GetActorBounds(false, Origin, Extent);
  sol::table B = L.create_table(); B["center"] = Vector(Origin); B["extent"] = Vector(Extent);
  B["min"] = Vector(Origin - Extent); B["max"] = Vector(Origin + Extent); B["valid"] = Extent.X > 0 || Extent.Y > 0 || Extent.Z > 0;
  R["bounds"] = B;
 }
 if (auto* B = Cast<UBooleanModifier>(C))
 {
  sol::table Values=L.create_table();
  for(TFieldIterator<FProperty> It(UBooleanModifier::StaticClass(),EFieldIteratorFlags::ExcludeSuper);It;++It)
  {
   if(!It->HasAnyPropertyFlags(CPF_Edit))continue;
   FString Value;It->ExportTextItem_Direct(Value,It->ContainerPtrToValuePtr<void>(B),nullptr,B,PPF_None);
   Values[Str(It->GetName())]=Str(Value);
  }
  R["boolean_properties"]=Values;
  R["mesh"] = B->GetStaticMesh() ? Str(B->GetStaticMesh()->GetPathName()) : "";
  if (auto* P = FindFProperty<FEnumProperty>(B->GetClass(),TEXT("BooleanOp")))
   R["operation"] = Str(P->GetEnum()->GetNameStringByValue(P->GetUnderlyingProperty()->GetSignedIntPropertyValue(P->ContainerPtrToValuePtr<void>(B))));
 }
 if (C->IsA<UNoiseModifier>())
 {
  sol::table Values = L.create_table();
  for (TFieldIterator<FNumericProperty> It(C->GetClass()); It; ++It)
   if (It->HasAnyPropertyFlags(CPF_Edit))
    Values[Str(It->GetName())] = It->IsFloatingPoint() ? It->GetFloatingPointPropertyValue(It->ContainerPtrToValuePtr<void>(C)) : static_cast<double>(It->GetSignedIntPropertyValue(It->ContainerPtrToValuePtr<void>(C)));
  R["numeric_properties"] = Values;
 }
 return R;
}
// Stage all scalar edits before touching the live component. Whitelisted fields have
// no cross-object payload; the engine's PostEditChangeProperty owns invalidation.
struct FNumberEdit { FNumericProperty* Property; double Value; };
bool CheckKeys(const sol::table& Options, const TSet<FString>& Allowed, FString& Error)
{
 for (const auto& Pair : Options)
 {
  if (!Pair.first.is<std::string>()) { Error = TEXT("Options must have named keys"); return false; }
  const FString Key = UTF8_TO_TCHAR(Pair.first.as<std::string>().c_str());
  if (!Allowed.Contains(Key)) { Error = TEXT("Unsupported option: ") + Key; return false; }
 }
 return true;
}
bool StageNoise(const sol::table& Options, TArray<FNumberEdit>& Edits, FString& Error)
{
 using namespace UE::MeshPartition;
 static const TSet<FString> Allowed { TEXT("Intensity"), TEXT("Falloff"), TEXT("FBMOctaves"), TEXT("FBMLacunarity"), TEXT("FBMGain"), TEXT("FBMSmoothness"), TEXT("FBMGamma"), TEXT("NoiseRotation") };
 for (const auto& Pair : Options)
 {
  if (!Pair.first.is<std::string>() || !Pair.second.is<double>()) { Error = TEXT("Noise properties must be named finite numbers"); return false; }
  const FString Name = UTF8_TO_TCHAR(Pair.first.as<std::string>().c_str());
  FNumericProperty* P = FindFProperty<FNumericProperty>(UNoiseModifier::StaticClass(), *Name);
  const double V = Pair.second.as<double>();
  if (!Allowed.Contains(Name) || !P || !FMath::IsFinite(V)) { Error = TEXT("Unsupported or non-finite noise property: ") + Name; return false; }
  if ((!P->IsFloatingPoint() && (V != FMath::FloorToDouble(V) || V < MIN_int32 || V > MAX_int32)) ||
      (P->HasMetaData(TEXT("ClampMin")) && V < FCString::Atod(*P->GetMetaData(TEXT("ClampMin")))) ||
      (P->HasMetaData(TEXT("ClampMax")) && V > FCString::Atod(*P->GetMetaData(TEXT("ClampMax")))))
  { Error = TEXT("Out-of-range noise property: ") + Name; return false; }
  Edits.Add({P,V});
 }
 return true;
}
void ApplyNoise(UE::MeshPartition::UNoiseModifier* C, const TArray<FNumberEdit>& Edits)
{
 for (const FNumberEdit& E : Edits)
 {
  C->PreEditChange(E.Property);
  void* Address = E.Property->ContainerPtrToValuePtr<void>(C);
  if (E.Property->IsFloatingPoint()) E.Property->SetFloatingPointPropertyValue(Address, E.Value);
  else E.Property->SetIntPropertyValue(Address, static_cast<int64>(E.Value));
  FPropertyChangedEvent Event(E.Property, EPropertyChangeType::ValueSet);
  C->PostEditChangeProperty(Event);
 }
}
// Generic modifier families -------------------------------------------------
// Any concrete UModifierComponent subclass from the MeshPartition plugin can be
// created by kind (snake_case of the class name without the Modifier suffix,
// e.g. remesh, mesh_project, spline, patch, texture_patch, lattice) or by class
// name/path, and configured through its reflected editable properties. Base
// section providers and projected sculpt layers keep their dedicated paths.
FString ModifierKindOf(const UClass* Class)
{
 FString Name=Class->GetName();
 Name.RemoveFromEnd(TEXT("ModifierComponent")); Name.RemoveFromEnd(TEXT("Modifier"));
 FString Out;
 for (int32 I=0;I<Name.Len();++I)
 {
  const TCHAR C=Name[I];
  if (FChar::IsUpper(C) && I>0 && !FChar::IsUpper(Name[I-1])) Out.AppendChar(TEXT('_'));
  Out.AppendChar(FChar::ToLower(C));
 }
 return Out;
}
bool IsCreatableModifierClass(const UClass* Class)
{
 using namespace UE::MeshPartition;
 if (!Class || Class==UModifierComponent::StaticClass() || !Class->IsChildOf(UModifierComponent::StaticClass())) return false;
 if (Class->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists|CLASS_Hidden)) return false;
 if (Class->IsChildOf(UMeshProviderModifier::StaticClass())) return false;
 const FString Name=Class->GetName();
 if (Name.Contains(TEXT("Test")) || Name.Contains(TEXT("ProjectMeshLayers")) || Name.Contains(TEXT("LevelInstanceAdapter")) || Name.Contains(TEXT("SimpleWrite"))) return false;
 return true;
}
TArray<UClass*> CreatableModifierClasses()
{
 TArray<UClass*> Classes;
 for (TObjectIterator<UClass> It; It; ++It) if (IsCreatableModifierClass(*It)) Classes.Add(*It);
 Classes.Sort([](const UClass& A,const UClass& B){return A.GetName() < B.GetName();});
 return Classes;
}
UClass* ResolveModifierClass(const FString& Kind)
{
 if (Kind.StartsWith(TEXT("/")))
 {
  UClass* Found=FindObject<UClass>(nullptr,*Kind);
  return IsCreatableModifierClass(Found) ? Found : nullptr;
 }
 for (UClass* Class : CreatableModifierClasses())
  if (Kind.Equals(ModifierKindOf(Class),ESearchCase::IgnoreCase) || Kind.Equals(Class->GetName(),ESearchCase::IgnoreCase) || (TEXT("U")+Kind).Equals(Class->GetName(),ESearchCase::IgnoreCase)) return Class;
 return nullptr;
}
bool IsModifierSettingProperty(const FProperty* P)
{
 using namespace UE::MeshPartition;
 if (!P->HasAnyPropertyFlags(CPF_Edit) || P->HasAnyPropertyFlags(CPF_EditConst|CPF_Transient)) return false;
 const UClass* Owner=P->GetOwnerClass();
 // Only settings declared by modifier classes (not UModifierComponent itself or the scene component base).
 return Owner && Owner!=UModifierComponent::StaticClass() && Owner->IsChildOf(UModifierComponent::StaticClass());
}
sol::table ModifierSettings(sol::state& L,const UObject* Object)
{
 sol::table Values=L.create_table();
 for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
 {
  if (!IsModifierSettingProperty(*It)) continue;
  FString Value; It->ExportTextItem_Direct(Value,It->ContainerPtrToValuePtr<void>(Object),nullptr,const_cast<UObject*>(Object),PPF_None);
  Values[Str(It->GetName())]=Str(Value);
 }
 return Values;
}
struct FReflectedEdit { FProperty* Property; FString Text; };
bool LuaValueToPropertyText(const sol::object& Value,FString& Out)
{
 if (Value.is<bool>()) { Out=Value.as<bool>()?TEXT("True"):TEXT("False"); return true; }
 if (Value.is<double>()) { const double D=Value.as<double>(); if (!FMath::IsFinite(D)) return false; Out=FString::SanitizeFloat(D); return true; }
 if (Value.is<std::string>()) { Out=UTF8_TO_TCHAR(Value.as<std::string>().c_str()); return true; }
 if (Value.is<sol::table>())
 {
  // Vector-like tables {x,y,z} import as struct text; other tables are rejected to keep failures explicit.
  sol::table T=Value.as<sol::table>();
  sol::object X=T["x"],Y=T["y"],Z=T["z"];
  if (X.is<double>()||Y.is<double>()||Z.is<double>())
  {
   Out=FString::Printf(TEXT("(X=%s,Y=%s,Z=%s)"),*FString::SanitizeFloat(X.is<double>()?X.as<double>():0),*FString::SanitizeFloat(Y.is<double>()?Y.as<double>():0),*FString::SanitizeFloat(Z.is<double>()?Z.as<double>():0));
   return true;
  }
 }
 return false;
}
// Every property name, type and value is validated on a transient probe object of the same
// class before the real component is touched, so a bad key never leaves a partial edit.
bool StageReflected(const sol::table& Properties,UClass* Class,TArray<FReflectedEdit>& Edits,FString& Error)
{
 UObject* Probe=NewObject<UObject>(GetTransientPackage(),Class,NAME_None,RF_Transient);
 for (const auto& Pair : Properties)
 {
  if (!Pair.first.is<std::string>()) { Error=TEXT("Modifier properties must be keyed by name"); return false; }
  const FString Name=UTF8_TO_TCHAR(Pair.first.as<std::string>().c_str());
  FProperty* P=NeoLuaProperty::FindPropertyByName(Class,Name);
  if (!P || !IsModifierSettingProperty(P)) { Error=TEXT("Unknown or read-only modifier property: ")+Name+TEXT(". Use list('modifier_types') to inspect editable settings."); return false; }
  // Typed inputs: numbers for numeric properties (enum-backed bytes also accept names), booleans for bools.
  if (const FByteProperty* Byte=CastField<FByteProperty>(P); Byte && Byte->Enum) { if (!Pair.second.is<std::string>() && !Pair.second.is<double>()) { Error=TEXT("Modifier property ")+Name+TEXT(" expects an enum name"); return false; } }
  else if (CastField<FNumericProperty>(P) && !Pair.second.is<double>()) { Error=TEXT("Modifier property ")+Name+TEXT(" expects a finite number"); return false; }
  else if (CastField<FBoolProperty>(P) && !Pair.second.is<bool>()) { Error=TEXT("Modifier property ")+Name+TEXT(" expects a boolean"); return false; }
  else if (CastField<FEnumProperty>(P) && !Pair.second.is<std::string>()) { Error=TEXT("Modifier property ")+Name+TEXT(" expects an enum name"); return false; }
  FString Text; if (!LuaValueToPropertyText(Pair.second,Text)) { Error=TEXT("Unsupported value for modifier property ")+Name+TEXT(" (use booleans, finite numbers, strings or {x,y,z} tables)"); return false; }
  FString ImportError;
  if (!NeoLuaProperty::SetPropertyValueFromStringSafe(P,P->ContainerPtrToValuePtr<void>(Probe),Probe,Text,ImportError)) { Error=TEXT("Invalid value for modifier property ")+Name+TEXT(": ")+ImportError; return false; }
  Edits.Add({P,Text});
 }
 return true;
}
void ApplyReflected(UObject* C,const TArray<FReflectedEdit>& Edits)
{
 for (const FReflectedEdit& E : Edits)
 {
  C->PreEditChange(E.Property);
  FString ImportError; NeoLuaProperty::SetPropertyValueFromStringSafe(E.Property,E.Property->ContainerPtrToValuePtr<void>(C),C,E.Text,ImportError);
  FPropertyChangedEvent Event(E.Property,EPropertyChangeType::ValueSet);
  C->PostEditChangeProperty(Event);
 }
}
// Owned native property storage: parse and compare everything before Modify.
struct FBooleanEdit
{
 FProperty* Property;
 NeoLuaProperty::FStagedPropertyValue Staged;
 void* Value;
 explicit FBooleanEdit(FProperty* P,const UObject* Source):Property(P),Staged(P,P->ContainerPtrToValuePtr<void>(Source)),Value(Staged.GetMutableMemory()){}
};
using FBooleanEdits=TArray<TSharedPtr<FBooleanEdit>>;
const TSet<FString>& BooleanKeys()
{
 static const TSet<FString> Keys{TEXT("mesh"),TEXT("operation"),TEXT("embedding"),TEXT("PreOpSimplifierStrength"),TEXT("bSimplifierConstrainBoundary"),TEXT("bSimplifierConstrainSeams"),TEXT("TargetWindingThreshold"),TEXT("ToolWindingThreshold"),TEXT("bSimplifyAlongNewEdges"),TEXT("bWeldSharedEdges"),TEXT("ExpandSectionInclusionBounds"),TEXT("ExpandOperatorBounds"),TEXT("bDrawLocalBounds"),TEXT("bDrawWorldBounds"),TEXT("bDrawWireMesh"),TEXT("DrawSolidMesh"),TEXT("WeightChannels")};
 return Keys;
}
bool StageBoolean(const sol::table& O,UE::MeshPartition::UBooleanModifier* Source,UE::MeshPartition::AMeshPartition* Terrain,FBooleanEdits& Edits,UStaticMesh*& Mesh,FString& Error)
{
 using namespace UE::MeshPartition;
 if(!CheckKeys(O,BooleanKeys(),Error))return false;
 Mesh=Source->GetStaticMesh();
 for(const auto& Pair:O)
 {
  const FString Key=UTF8_TO_TCHAR(Pair.first.as<std::string>().c_str());const sol::object V=Pair.second;
  if(Key==TEXT("mesh"))
  {
   if(!V.is<std::string>()){Error=TEXT("mesh must be a static mesh asset path");return false;}
   Mesh=LoadObject<UStaticMesh>(nullptr,UTF8_TO_TCHAR(V.as<std::string>().c_str()));
   if(!Mesh||!Mesh->IsMeshDescriptionValid(0)||!Mesh->GetMeshDescription(0)){Error=TEXT("Boolean requires a static mesh with source geometry");return false;}
   continue;
  }
  const FString Name=Key==TEXT("operation")?TEXT("BooleanOp"):Key==TEXT("embedding")?TEXT("ToolMeshEmbedding"):Key;
  FProperty* P=FindFProperty<FProperty>(UBooleanModifier::StaticClass(),*Name);
  if(!P||!P->HasAnyPropertyFlags(CPF_Edit)){Error=TEXT("Boolean property unavailable: ")+Name;return false;}
  auto Edit=MakeShared<FBooleanEdit>(P,Source);bool Valid=false;
  if(auto* E=CastField<FEnumProperty>(P))
  {
   if(V.is<std::string>())
   {
    const FString Input=UTF8_TO_TCHAR(V.as<std::string>().c_str());
    const FString Lower=Input.ToLower();
    const bool Allowed=Name==TEXT("BooleanOp")?(Lower==TEXT("trim")||Lower==TEXT("subtract")||Lower==TEXT("union")):
     Name==TEXT("ToolMeshEmbedding")?(Lower==TEXT("intersecting")||Lower==TEXT("inside")||Lower==TEXT("outside")):
     (Lower==TEXT("whentemporarilydisabled")||Lower==TEXT("never")||Lower==TEXT("always"));
    for(int32 I=0;Allowed&&I<E->GetEnum()->NumEnums();++I)if(E->GetEnum()->GetNameStringByIndex(I).Equals(Input,ESearchCase::IgnoreCase))
    {E->GetUnderlyingProperty()->SetIntPropertyValue(Edit->Value,E->GetEnum()->GetValueByIndex(I));Valid=true;break;}
   }
  }
  else if(auto* B=CastField<FBoolProperty>(P)){if(V.is<bool>()){B->SetPropertyValue(Edit->Value,V.as<bool>());Valid=true;}}
  else if(auto* N=CastField<FNumericProperty>(P))
  {
   if(V.is<double>())
   {
    const double Number=V.as<double>();const double Max=Name==TEXT("PreOpSimplifierStrength")?100000.:1.;
    if(FMath::IsFinite(Number)&&Number>=0&&Number<=Max){N->SetFloatingPointPropertyValue(Edit->Value,Number);Valid=true;}
   }
  }
  else if(auto* Struct=CastField<FStructProperty>(P);Struct&&(Struct->Struct==TVariantStructure<FVector3d>::Get()||Struct->Struct==TBaseStructure<FVector>::Get()))
  {
   if(V.is<sol::table>())
   {
    auto Table=V.as<sol::table>();auto& Vector=*static_cast<FVector3d*>(Edit->Value);
    Valid=CheckKeys(Table,{TEXT("x"),TEXT("y"),TEXT("z")},Error);
    const char* Axes[]={"x","y","z"};
    for(int32 I=0;I<3&&Valid;++I){sol::object Axis=Table[Axes[I]];if(Axis.valid()&&Axis!=sol::lua_nil){if(!Axis.is<double>()){Valid=false;break;}Vector[I]=Axis.as<double>();}Valid=FMath::IsFinite(Vector[I])&&Vector[I]>=0&&Vector[I]<=100000;}
   }
  }
  else if(auto* Array=CastField<FArrayProperty>(P);Array&&Name==TEXT("WeightChannels"))
  {
   if(V.is<sol::table>())
   {
    auto* EntryProperty=CastField<FStructProperty>(Array->Inner);if(!EntryProperty||EntryProperty->Struct!=FBooleanModifierWeightEntry::StaticStruct()){Error=TEXT("Boolean channel schema changed");return false;}
    auto Rows=V.as<sol::table>();FScriptArrayHelper Values(Array,Edit->Value);Values.EmptyValues();TSet<FName> Names;int32 Count=0;Valid=Rows.size()<=24;if(Valid)Values.AddValues(static_cast<int32>(Rows.size()));
    for(const auto& RowPair:Rows)
    {
     if(!Valid||!RowPair.first.is<int>()||RowPair.first.as<int>()<1||RowPair.first.as<int>()>static_cast<int>(Rows.size())||!RowPair.second.is<sol::table>()){Valid=false;break;}
     auto Row=RowPair.second.as<sol::table>();
     if(!CheckKeys(Row,{TEXT("channel"),TEXT("source"),TEXT("color_index"),TEXT("weight_channel"),TEXT("value")},Error)){Valid=false;break;}
     sol::object ChannelValue=Row["channel"],ModeValue=Row["source"];
     if(!ChannelValue.is<std::string>()||(ModeValue.valid()&&ModeValue!=sol::lua_nil&&!ModeValue.is<std::string>())){Valid=false;break;}
     FName Channel(UTF8_TO_TCHAR(ChannelValue.as<std::string>().c_str()));
     if(Names.Contains(Channel)||!Terrain->GetMeshPartitionDefinition()||!Terrain->GetMeshPartitionDefinition()->GetChannelNames().Contains(Channel)){Valid=false;break;}
     Names.Add(Channel);auto& Entry=*reinterpret_cast<FBooleanModifierWeightEntry*>(Values.GetRawPtr(RowPair.first.as<int>()-1));Entry.ChannelName=FChannelName(Channel);
     const std::string Mode=Row.get_or("source",std::string("constant"));
     if(Mode=="constant"){Entry.SourceMode=EBooleanModifierChannelSourceMode::Constant;sol::object X=Row["value"];if(!X.is<double>()||!FMath::IsFinite(X.as<double>())||X.as<double>()<0||X.as<double>()>1){Valid=false;break;}Entry.WriteValue=X.as<double>();}
     else if(Mode=="vertex_color"){Entry.SourceMode=EBooleanModifierChannelSourceMode::VertexColor;sol::object X=Row["color_index"];if(!X.is<int>()||X.as<int>()<0||X.as<int>()>3){Valid=false;break;}Entry.VertexColorIndex=X.as<int>();}
     else if(Mode=="vertex_weight"){Entry.SourceMode=EBooleanModifierChannelSourceMode::VertexWeight;sol::object X=Row["weight_channel"];if(!X.is<std::string>()||X.as<std::string>().empty()){Valid=false;break;}Entry.SourceWeightChannelName=FName(UTF8_TO_TCHAR(X.as<std::string>().c_str()));}
     else {Valid=false;break;}
     ++Count;
    }
    Valid&=Count==static_cast<int32>(Rows.size());
   }
  }
  if(!Valid){Error=TEXT("Invalid typed Boolean option: ")+Key;return false;}
  if(!Edit->Staged.IsIdentical(P->ContainerPtrToValuePtr<void>(Source)))Edits.Add(Edit);
 }
 return true;
}
void ApplyBoolean(UE::MeshPartition::UBooleanModifier* C,const FBooleanEdits& Edits,UStaticMesh* Mesh)
{
 using namespace UE::MeshPartition;
 for(const auto& Edit:Edits)
 {
  C->PreEditChange(Edit->Property);Edit->Staged.Commit(Edit->Property->ContainerPtrToValuePtr<void>(C));
  FPropertyChangedEvent Event(Edit->Property,EPropertyChangeType::ValueSet);C->PostEditChangeProperty(Event);
 }
 if(C->GetStaticMesh()!=Mesh||C->GetMeshSourceMode()!=EModifierMeshSourceMode::StaticMesh){C->SetMeshSourceMode(EModifierMeshSourceMode::StaticMesh);C->SetStaticMesh(Mesh);}
}
sol::table Handle(sol::state& L, FLuaSessionData& S, const FString& Path)
{
 using namespace UE::MeshPartition;
 sol::table H = L.create_table(); H["path"] = Str(Path);
 H.set_function("help", [&L](sol::object, sol::optional<std::string>) {
  sol::table R = L.create_table();
  R["scope"] = "Loaded UE 5.8 Mesh Terrain actor workflows. Source sculpt/paint and compiled builds are separate domains: help('MeshTerrainEdit') and help('MeshTerrainBuild'). Heightmap import, section topology editing, remaining brush families, unloaded-source discovery, and cooked-output certification remain incomplete.";
  R["source_editing"] = "Open modifier component IDs with open_mesh_terrain_source(id); create_mesh_terrain_sculpt(terrain.path, options) creates a projected sculpt modifier. Native inflate/smooth and named channel painting are bounded operations; consult help('MeshTerrainEdit').";
  R["methods"] = "info(), list('terrains'|'modifiers'|'modifier_types', {offset=0,limit=100}), set_definition(asset_path), add('noise',{properties={Intensity=100}}), add('boolean',{mesh=asset_path,operation='trim'|'subtract'|'union'}), configure(modifier_id,{Intensity=200}), configure_common(modifier_id,{disabled=false,priority=1,layer='layer_from_definition',location={x=0,y=0,z=0},scale={x=1,y=1,z=1},rotation={x=0,y=0,z=0}}), remove(modifier_id). Rotation x/y/z means pitch/yaw/roll degrees.";
  R["boolean_options"]="add('boolean', options) and configure_boolean(id, options) support mesh, operation=trim|subtract|union, embedding=intersecting|inside|outside; PreOpSimplifierStrength:0..100000cm; bSimplifierConstrainBoundary/Seams, bSimplifyAlongNewEdges, bWeldSharedEdges; TargetWindingThreshold/ToolWindingThreshold:0..1; ExpandSectionInclusionBounds/ExpandOperatorBounds:{x,y,z} each0..100000cm; bDrawLocalBounds/bDrawWorldBounds/bDrawWireMesh; DrawSolidMesh=WhenTemporarilyDisabled|Never|Always. WeightChannels replaces up to24 unique definition channels: {channel,source='constant',value=0..1} or source='vertex_color',color_index=0..3 or source='vertex_weight',weight_channel=name. Native transfer skips absent mesh source attributes; verify source channels before choosing those modes. Empty table is a no-op. Readback boolean_properties uses native serialized property values. Embedding inside targets underground cavities; intersecting assumes terrain crosses local bounds; outside assumes no external enclosure. Trim leaves open edges, subtract creates caps. Priority/layer/transform/disabled remain configure_common.";
  R["noise_properties"] = "Intensity, Falloff, FBMOctaves, FBMLacunarity, FBMGain, FBMSmoothness, FBMGamma, NoiseRotation";
  return R;
 });
 H.set_function("info", [&L,&S,Path](sol::object) -> sol::object {
  AMeshPartition* T = Resolve(Path);
  if (!T && !Path.IsEmpty()) return Fail(L,S,TEXT("Terrain handle is stale or not loaded"));
  sol::table R = L.create_table(); R["world_partition"] = World() && World()->GetWorldPartition();
  R["scope"] = "loaded_editor_actors"; R["includes_unloaded"] = false;
  R["kind"] = T ? "terrain" : "discovery";
  if (!T) R["next_step"] = "list('terrains') returns exact loaded actor paths; open_mesh_terrain(path) opens a terrain for authoring";
  if (T) { R["path"] = Str(Path); R["label"] = Str(T->GetActorLabel()); R["modifier_count"] = Modifiers(T).Num(); R["definition"] = T->GetMeshPartitionDefinition() ? Str(T->GetMeshPartitionDefinition()->GetPathName()) : ""; }
  return sol::make_object(L,R);
 });
 H.set_function("list", [&L,&S,Path](sol::object, std::string What, sol::optional<sol::table> Options) -> sol::object {
  const int Offset = Options ? Options->get_or("offset",0) : 0;
  const int Limit = Options ? Options->get_or("limit",100) : 100;
  if (Offset < 0 || Limit < 1 || Limit > 500) return Fail(L,S,TEXT("offset must be >= 0; limit must be 1..500"));
  sol::table R = L.create_table(), Items = L.create_table(); int Total = 0, Count = 0;
  if (What == "terrains" && World())
  {
   TArray<AMeshPartition*> All;
   for (TActorIterator<AMeshPartition> It(World()); It; ++It) All.Add(*It);
   All.Sort([](const AMeshPartition& A, const AMeshPartition& B){return A.GetPathName() < B.GetPathName();});
   Total = All.Num();
   for (int I = Offset; I < Total && Count < Limit; ++I) { sol::table Item = L.create_table(); Item["path"] = Str(All[I]->GetPathName()); Item["label"] = Str(All[I]->GetActorLabel()); Items[++Count] = Item; }
  }
  else if (What == "modifier_types")
  {
   TArray<UClass*> Classes;
   for (TObjectIterator<UClass> It; It; ++It)
    if (It->IsChildOf(UModifierComponent::StaticClass()) && !It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) Classes.Add(*It);
   Classes.Sort([](const UClass& A,const UClass& B){return A.GetPathName() < B.GetPathName();});
   Total = Classes.Num();
   for (int I=Offset; I<Total && Count<Limit; ++I)
   {
    sol::table Item=L.create_table(); Item["class"]=Str(Classes[I]->GetPathName());
    Item["creatable"]=IsCreatableModifierClass(Classes[I]);
    Item["kind"]=Str(ModifierKindOf(Classes[I]));
    Item["mesh_based"]=Classes[I]->IsChildOf(UMeshBasedModifierBase::StaticClass());
    Item["properties"]=ModifierSettings(L,Classes[I]->GetDefaultObject());
    Items[++Count]=Item;
   }
  }
  else if (What == "modifiers")
  {
   AMeshPartition* T = Resolve(Path); if (!T) return Fail(L,S,TEXT("Open a loaded terrain path first"));
   auto All = Modifiers(T); Total = All.Num();
   for (int I = Offset; I < Total && Count < Limit; ++I) Items[++Count] = ModifierInfo(L,All[I]);
  }
  else return Fail(L,S,TEXT("list supports terrains, modifiers, and modifier_types in an editor world"));
  R["items"] = Items; R["total"] = Total; R["offset"] = Offset; R["count"] = Count; R["has_more"] = Offset + Count < Total; R["includes_unloaded"] = false;
  return sol::make_object(L,R);
 });
 H.set_function("set_definition", [&L,&S,Path](sol::object,std::string Asset) -> sol::object {
  AMeshPartition* T = Resolve(Path);
  if (!T) return Fail(L,S,TEXT("Expected a loaded terrain outside PIE"));
  auto* D = LoadObject<UMeshPartitionDefinition>(nullptr, UTF8_TO_TCHAR(Asset.c_str()));
  if (!T || !D) return Fail(L,S,TEXT("Expected a loaded terrain and valid MeshPartitionDefinition asset path"));
  if (T->GetMeshPartitionDefinition() == D) return sol::make_object(L,true);
  if (!S.EnsureAssetEditable(T,TEXT("mesh_terrain.set_definition"))) return sol::make_object(L,sol::lua_nil);
  FScopedTransaction Tx(NSLOCTEXT("NeoStack","TerrainDefinition","Set terrain definition"));
  T->Modify(); if (T->GetMeshPartitionComponent()) T->GetMeshPartitionComponent()->Modify();
  T->SetMeshPartitionDefinition(D); T->MarkPackageDirty(); return sol::make_object(L,true);
 });
 H.set_function("add", [&L,&S,Path](sol::object,std::string Kind,sol::optional<sol::table> Options) -> sol::object {
  AMeshPartition* T = Resolve(Path);
  if (!T) return Fail(L,S,TEXT("Open a loaded terrain path first"));
  UClass* GenericClass=nullptr;
  if (Kind != "noise" && Kind != "boolean")
  {
   GenericClass=ResolveModifierClass(UTF8_TO_TCHAR(Kind.c_str()));
   if (!GenericClass)
   {
    TArray<FString> Kinds; for (UClass* Class : CreatableModifierClasses()) Kinds.Add(ModifierKindOf(Class));
    return Fail(L,S,TEXT("Unknown modifier kind '")+FString(UTF8_TO_TCHAR(Kind.c_str()))+TEXT("'. Kinds: ")+FString::Join(Kinds,TEXT(", ")));
   }
  }
  TArray<FNumberEdit> Edits; FBooleanEdits BooleanEdits; TArray<FReflectedEdit> Reflected; FString Error;
  if (Options && !CheckKeys(*Options,Kind == "noise" ? TSet<FString>{TEXT("properties")} : GenericClass ? TSet<FString>{TEXT("properties"),TEXT("mesh")} : BooleanKeys(),Error)) return Fail(L,S,Error);
  sol::optional<sol::table> Properties = Options ? Options->get<sol::optional<sol::table>>("properties") : sol::nullopt;
  if (Kind == "noise" && Properties && !StageNoise(*Properties,Edits,Error)) return Fail(L,S,Error);
  if (GenericClass && Properties && !StageReflected(*Properties,GenericClass,Reflected,Error)) return Fail(L,S,Error);
  UStaticMesh* Mesh=nullptr;
  if (GenericClass && Options)
  {
   sol::object MeshOption=(*Options)["mesh"];
   if (MeshOption.valid() && MeshOption!=sol::lua_nil)
   {
    if (!GenericClass->IsChildOf(UMeshBasedModifierBase::StaticClass())) return Fail(L,S,TEXT("mesh is only accepted by mesh-based modifiers (see list('modifier_types').mesh_based)"));
    if (!MeshOption.is<std::string>()) return Fail(L,S,TEXT("mesh must be a static mesh asset path"));
    Mesh=NeoLuaAsset::Resolve<UStaticMesh>(UTF8_TO_TCHAR(MeshOption.as<std::string>().c_str()));
    if (!Mesh) return Fail(L,S,TEXT("Static mesh not found"));
   }
  }
  if(Kind=="boolean")
  {
   sol::table O=Options?*Options:L.create_table();
   sol::table Staged=L.create_table();for(const auto& Pair:O)Staged[Pair.first]=Pair.second;
   sol::object OperationValue=Staged["operation"];if(!OperationValue.valid()||OperationValue==sol::lua_nil)Staged["operation"]="trim";
   if(!StageBoolean(Staged,GetMutableDefault<UBooleanModifier>(),T,BooleanEdits,Mesh,Error))return Fail(L,S,Error);
   if(!Mesh){return Fail(L,S,TEXT("boolean requires mesh"));}
  }
  if (!S.EnsureAssetEditable(T,TEXT("mesh_terrain.add")) || !S.EnsureAssetEditable(World()->PersistentLevel,TEXT("mesh_terrain.add"))) return sol::make_object(L,sol::lua_nil);
  FDirtySnapshot Dirty; Dirty.Add(T); Dirty.Add(World()->PersistentLevel);
  FScopedTransaction Tx(NSLOCTEXT("NeoStack","TerrainNoise","Add terrain modifier"));
  T->Modify(); World()->PersistentLevel->Modify();
  FActorSpawnParameters Params; Params.ObjectFlags = RF_Transactional; Params.bCreateActorPackage = true;
  auto* A = World()->SpawnActor<AModifierActor>(AModifierActor::StaticClass(),T->GetActorTransform(),Params);
  if (!A) { Tx.Cancel(); Dirty.Restore(); return Fail(L,S,TEXT("Could not spawn modifier actor")); }
  A->Modify(); A->bIsEditorOnlyActor = true;
  A->SetActorLabel(GenericClass ? TEXT("MeshTerrain")+GenericClass->GetName() : Kind == "noise" ? TEXT("MeshTerrainNoise") : TEXT("MeshTerrainBoolean"));
  UModifierComponent* C = GenericClass ? NewObject<UModifierComponent>(A,GenericClass,*GenericClass->GetName(),RF_Transactional)
   : Kind == "noise" ? static_cast<UModifierComponent*>(NewObject<UNoiseModifier>(A,TEXT("NoiseModifier"),RF_Transactional)) : static_cast<UModifierComponent*>(NewObject<UBooleanModifier>(A,TEXT("BooleanModifier"),RF_Transactional));
  C->Modify(); C->SetupAttachment(A->GetRootComponent()); C->OnComponentCreated(); A->AddInstanceComponent(C); A->Modifier = C;
  C->SetIgnoreChanged(true);
  if (auto* N = Cast<UNoiseModifier>(C)) ApplyNoise(N,Edits);
  if (auto* B = Cast<UBooleanModifier>(C))
  {
   ApplyBoolean(B,BooleanEdits,Mesh);
  }
  if (GenericClass)
  {
   ApplyReflected(C,Reflected);
   if (auto* MeshBased = Cast<UMeshBasedModifierBase>(C); MeshBased && Mesh) { MeshBased->SetMeshSourceMode(EModifierMeshSourceMode::StaticMesh); MeshBased->SetStaticMesh(Mesh); }
  }
  C->RegisterComponent(); C->BP_SetAffectedMegaMesh(T); C->SetIgnoreChanged(false);
  C->OnChanged(C->ComputeBounds(),EChangeType::StateChange); A->MarkPackageDirty();
  return sol::make_object(L,ModifierInfo(L,C));
 });
 H.set_function("configure_boolean",[&L,&S,Path](sol::object,std::string Id,sol::table O)->sol::object {
  AMeshPartition* T=Resolve(Path);auto* C=Cast<UBooleanModifier>(ResolveModifier(T,Id));
  if(!C)return Fail(L,S,TEXT("Expected a Boolean modifier belonging to this terrain"));
  FBooleanEdits Edits;UStaticMesh* Mesh=nullptr;FString Error;
  if(!StageBoolean(O,C,T,Edits,Mesh,Error))return Fail(L,S,Error);
  sol::object MeshOption=O["mesh"];
  if(Edits.IsEmpty()&&(!MeshOption.valid()||MeshOption==sol::lua_nil))return sol::make_object(L,ModifierInfo(L,C));
  if(C->GetMeshSourceMode()!=EModifierMeshSourceMode::StaticMesh && (!MeshOption.valid()||MeshOption==sol::lua_nil))return Fail(L,S,TEXT("configure_boolean requires an explicit mesh when replacing a non-static mesh source"));
  const bool MeshChanged=Mesh!=C->GetStaticMesh()||C->GetMeshSourceMode()!=EModifierMeshSourceMode::StaticMesh;
  if(Edits.IsEmpty()&&!MeshChanged)return sol::make_object(L,ModifierInfo(L,C));
  if(!S.EnsureAssetEditable(C,TEXT("mesh_terrain.configure_boolean")))return sol::make_object(L,sol::lua_nil);
  // Native setters/events cannot report failure; all allocations, types and
  // values are staged before writes, so there is no partial failure to cancel.
  FScopedTransaction Tx(NSLOCTEXT("NeoStack","TerrainBooleanEdit","Configure terrain Boolean"));
  C->GetOwner()->Modify();C->Modify();TArray<FBox> Bounds=C->ComputeBounds();
  C->SetIgnoreChanged(true);ApplyBoolean(C,Edits,Mesh);C->SetIgnoreChanged(false);
  Bounds.Append(C->ComputeBounds());C->OnChanged(Bounds,EChangeType::StateChange);C->MarkPackageDirty();
  return sol::make_object(L,ModifierInfo(L,C));
 });
 // Reflected settings for any non-base modifier (noise/boolean keep their typed verbs as well).
 H.set_function("configure_modifier",[&L,&S,Path](sol::object,std::string Id,sol::table O)->sol::object {
  AMeshPartition* T=Resolve(Path); UModifierComponent* C=ResolveModifier(T,Id);
  if (!C || C->IsBase()) return Fail(L,S,TEXT("Expected a non-base modifier belonging to this terrain"));
  FString Error; if (!CheckKeys(O,{TEXT("properties"),TEXT("mesh")},Error)) return Fail(L,S,Error);
  TArray<FReflectedEdit> Edits; UStaticMesh* Mesh=nullptr;
  sol::optional<sol::table> Properties=O.get<sol::optional<sol::table>>("properties");
  if (Properties && !StageReflected(*Properties,C->GetClass(),Edits,Error)) return Fail(L,S,Error);
  sol::object MeshOption=O["mesh"];
  if (MeshOption.valid() && MeshOption!=sol::lua_nil)
  {
   auto* MeshBased=Cast<UMeshBasedModifierBase>(C);
   if (!MeshBased) return Fail(L,S,TEXT("mesh is only accepted by mesh-based modifiers"));
   if (!MeshOption.is<std::string>()) return Fail(L,S,TEXT("mesh must be a static mesh asset path"));
   Mesh=NeoLuaAsset::Resolve<UStaticMesh>(UTF8_TO_TCHAR(MeshOption.as<std::string>().c_str()));
   if (!Mesh) return Fail(L,S,TEXT("Static mesh not found"));
   if (MeshBased->GetMeshSourceMode()==EModifierMeshSourceMode::StaticMesh && MeshBased->GetStaticMesh()==Mesh) Mesh=nullptr;
  }
  if (Edits.IsEmpty() && !Mesh) return sol::make_object(L,ModifierInfo(L,C));
  if (!S.EnsureAssetEditable(C,TEXT("mesh_terrain.configure_modifier"))) return sol::make_object(L,sol::lua_nil);
  FScopedTransaction Tx(NSLOCTEXT("NeoStack","TerrainModifierEdit","Configure terrain modifier"));
  C->GetOwner()->Modify(); C->Modify(); TArray<FBox> Bounds=C->ComputeBounds();
  C->SetIgnoreChanged(true);
  ApplyReflected(C,Edits);
  if (Mesh) { auto* MeshBased=CastChecked<UMeshBasedModifierBase>(C); MeshBased->SetMeshSourceMode(EModifierMeshSourceMode::StaticMesh); MeshBased->SetStaticMesh(Mesh); }
  C->SetIgnoreChanged(false);
  Bounds.Append(C->ComputeBounds()); C->OnChanged(Bounds,EChangeType::StateChange); C->MarkPackageDirty();
  return sol::make_object(L,ModifierInfo(L,C));
 });
 H.set_function("configure_common", [&L,&S,Path](sol::object,std::string Id,sol::table O) -> sol::object {
  AMeshPartition* T=Resolve(Path); UModifierComponent* C=ResolveModifier(T,Id);
  if (!C || C->IsBase()) return Fail(L,S,TEXT("Expected a non-base modifier belonging to this terrain"));
  FString Error;
  if (!CheckKeys(O,{TEXT("priority"),TEXT("layer"),TEXT("location"),TEXT("rotation"),TEXT("scale"),TEXT("disabled")},Error)) return Fail(L,S,Error);
  sol::object DisabledValue=O["disabled"];
  if (DisabledValue.valid() && DisabledValue != sol::lua_nil && !DisabledValue.is<bool>()) return Fail(L,S,TEXT("disabled must be boolean"));
  const bool bDisabled=O.get_or("disabled",C->GetIsDisabledFlag());
  const double Priority=O.get_or("priority",C->GetPriority());
  const FString Layer=UTF8_TO_TCHAR(O.get_or("layer",Str(C->GetPriorityLayer().ToString())).c_str());
  if (!FMath::IsFinite(Priority)) return Fail(L,S,TEXT("priority must be finite"));
  sol::object LayerValue=O["layer"];
  if (LayerValue.valid() && LayerValue != sol::lua_nil && (!T->GetMeshPartitionDefinition() || !T->GetMeshPartitionDefinition()->GetModifierTypePriorities().Contains(FName(*Layer)))) return Fail(L,S,TEXT("layer must exist in the terrain definition"));
  FVector Location=C->GetComponentLocation(), Scale=C->GetComponentScale(); FRotator Rot=C->GetComponentRotation(); FVector Rotation(Rot.Pitch,Rot.Yaw,Rot.Roll);
  auto ReadVector=[&](const char* Key,FVector& V,bool Positive) {
   sol::object Obj=O[Key]; if (!Obj.valid() || Obj == sol::lua_nil) return true;
   if (!Obj.is<sol::table>()) return false;
   sol::table Table=Obj.as<sol::table>();
   if (!CheckKeys(Table,{TEXT("x"),TEXT("y"),TEXT("z")},Error)) return false;
   const double X=Table.get_or("x",V.X),Y=Table.get_or("y",V.Y),Z=Table.get_or("z",V.Z);
   if (!FMath::IsFinite(X)||!FMath::IsFinite(Y)||!FMath::IsFinite(Z)||(Positive&&(X<=0||Y<=0||Z<=0))) return false;
   V=FVector(X,Y,Z); return true;
  };
  if (!ReadVector("location",Location,false)||!ReadVector("rotation",Rotation,false)||!ReadVector("scale",Scale,true)) return Fail(L,S,TEXT("Transforms require finite x/y/z tables; scale must be positive; rotation x/y/z means pitch/yaw/roll degrees"));
  if (Priority == C->GetPriority() && FName(*Layer) == C->GetPriorityLayer() && bDisabled == C->GetIsDisabledFlag() &&
      Location == C->GetComponentLocation() && Scale == C->GetComponentScale() && Rotation == FVector(Rot.Pitch,Rot.Yaw,Rot.Roll))
   return sol::make_object(L,ModifierInfo(L,C));
  if (!S.EnsureAssetEditable(C,TEXT("mesh_terrain.configure_common"))) return sol::make_object(L,sol::lua_nil);
  FScopedTransaction Tx(NSLOCTEXT("NeoStack","TerrainCommonEdit","Configure terrain modifier"));
  C->GetOwner()->Modify(); C->Modify(); TArray<FBox> Bounds=C->ComputeBounds();
  C->SetIgnoreChanged(true); C->SetPriority(Priority); C->SetPriorityLayer(FName(*Layer)); C->SetIsDisabledFlag(bDisabled);
  C->SetWorldTransform(FTransform(FRotator(Rotation.X,Rotation.Y,Rotation.Z),Location,Scale));
  C->SetIgnoreChanged(false); Bounds.Append(C->ComputeBounds()); C->OnChanged(Bounds,EChangeType::StateChange); C->MarkPackageDirty();
  return sol::make_object(L,ModifierInfo(L,C));
 });
 H.set_function("configure", [&L,&S,Path](sol::object,std::string Id,sol::table Properties) -> sol::object {
  AMeshPartition* T = Resolve(Path); UNoiseModifier* C = Cast<UNoiseModifier>(ResolveModifier(T,Id));
  if (!C) return Fail(L,S,TEXT("Expected a noise modifier belonging to this terrain"));
  TArray<FNumberEdit> Edits; FString Error; if (!StageNoise(Properties,Edits,Error)) return Fail(L,S,Error);
  Edits.RemoveAll([C](const FNumberEdit& E) { const void* Value=E.Property->ContainerPtrToValuePtr<void>(C); return E.Value == (E.Property->IsFloatingPoint() ? E.Property->GetFloatingPointPropertyValue(Value) : static_cast<double>(E.Property->GetSignedIntPropertyValue(Value))); });
  if (Edits.IsEmpty()) return sol::make_object(L,ModifierInfo(L,C));
  if (!S.EnsureAssetEditable(C,TEXT("mesh_terrain.configure"))) return sol::make_object(L,sol::lua_nil);
  FScopedTransaction Tx(NSLOCTEXT("NeoStack","TerrainNoiseEdit","Configure terrain noise"));
  C->GetOwner()->Modify(); C->Modify(); C->SetIgnoreChanged(true); ApplyNoise(C,Edits); C->SetIgnoreChanged(false);
  C->OnChanged(C->ComputeBounds(),EChangeType::StateChange); C->MarkPackageDirty();
  return sol::make_object(L,ModifierInfo(L,C));
 });
 H.set_function("remove", [&L,&S,Path](sol::object,std::string Id) -> sol::object {
  UModifierComponent* C = ResolveModifier(Resolve(Path),Id);
  if (!C || C->IsBase() || !Cast<AModifierActor>(C->GetOwner())) return Fail(L,S,TEXT("remove supports non-base modifiers that live on dedicated modifier actors"));
  AActor* A = C->GetOwner(); if (!S.EnsureAssetEditable(A,TEXT("mesh_terrain.remove"))) return sol::make_object(L,sol::lua_nil);
  FDirtySnapshot Dirty; Dirty.Add(A); Dirty.Add(C); Dirty.Add(World()->PersistentLevel);
  FScopedTransaction Tx(NSLOCTEXT("NeoStack","TerrainNoiseRemove","Remove terrain noise"));
  A->Modify(); C->Modify();
  if (!World()->EditorDestroyActor(A,true)) { Tx.Cancel(); Dirty.Restore(); return Fail(L,S,TEXT("Editor could not destroy modifier")); }
  return sol::make_object(L,true);
 });
 return H;
}
}

const TArray<FLuaFunctionDoc>& GetMeshTerrainLuaDocs()
{
 static const TArray<FLuaFunctionDoc> Docs {
  {TEXT("open_mesh_terrain(actor_path?)"),TEXT("Open a loaded Mesh Terrain actor by exact object path; omit path for discovery. Methods include configure_boolean(id, options); help().boolean_options lists typed Boolean fields, limits, and native weight transfer semantics."),TEXT("terrain handle or nil")},
  {TEXT("create_mesh_terrain({definition, label?, size_x?, size_y?, quads_x?, quads_y?, sections_x?, sections_y?})"),TEXT("Create a bounded rectangular terrain at world origin in a World Partition editor world. definition is required. Defaults: 10000cm square, 64x64 quads, 1x1 sections. Maximum 256x256 quads and 64 sections. Does not save or compile."),TEXT("terrain handle or nil")}
 }; return Docs;
}
void BindMeshTerrainLua(sol::state& L, FLuaSessionData& S)
{
 using namespace UE::MeshPartition;
 L.set_function("open_mesh_terrain", [&L,&S](sol::optional<std::string> Input) -> sol::object {
  if (!IsInGameThread() || !World()) return Fail(L,S,TEXT("Requires the editor world on the game thread"));
  const FString Path = Input ? UTF8_TO_TCHAR(Input->c_str()) : TEXT("");
  if (!Path.IsEmpty() && !Resolve(Path)) return Fail(L,S,TEXT("Terrain not found; use open_mesh_terrain():list('terrains') for exact loaded paths"));
  return sol::make_object(L,Handle(L,S,Path));
 });
 L.set_function("create_mesh_terrain", [&L,&S](sol::table O) -> sol::object {
  UWorld* W = World(); if (!IsInGameThread() || !W || !W->GetWorldPartition() || GEditor->PlayWorld) return Fail(L,S,TEXT("Requires a World Partition editor world outside PIE"));
  FString Error;
  if (!CheckKeys(O,{TEXT("definition"),TEXT("label"),TEXT("size_x"),TEXT("size_y"),TEXT("quads_x"),TEXT("quads_y"),TEXT("sections_x"),TEXT("sections_y")},Error)) return Fail(L,S,Error);
  for (const char* Key : {"quads_x","quads_y","sections_x","sections_y"})
  {
   sol::object V = O[Key];
   if (V.valid() && V != sol::lua_nil && (!V.is<double>() || !FMath::IsFinite(V.as<double>()) || V.as<double>() != FMath::FloorToDouble(V.as<double>()) || V.as<double>() < 1 || V.as<double>() > 256))
    return Fail(L,S,TEXT("Quad and section counts must be integers in the documented range"));
  }
  int QX = O.get_or("quads_x",64), QY = O.get_or("quads_y",64), SX = O.get_or("sections_x",1), SY = O.get_or("sections_y",1);
  double X = O.get_or("size_x",10000.0), Y = O.get_or("size_y",10000.0);
  if (QX < 1 || QY < 1 || QX > 256 || QY > 256 || SX < 1 || SY < 1 || SX > QX || SY > QY || SX > 64 || SY > 64 || SX*SY > 64 || !FMath::IsFinite(X) || !FMath::IsFinite(Y) || X <= 0 || Y <= 0 || X > 1e7 || Y > 1e7) return Fail(L,S,TEXT("Invalid dimensions: quads 1..256, positive size <= 100km, 1..64 sections not exceeding quad counts"));
  if (FMath::DivideAndRoundUp(QX,SX)*(SX-1) >= QX || FMath::DivideAndRoundUp(QY,SY)*(SY-1) >= QY)
   return Fail(L,S,TEXT("Section grid would create an empty tail section; use fewer sections or quad counts divisible by section counts"));
  const std::string Asset = O.get_or("definition",std::string());
  auto* D = Asset.empty() ? nullptr : LoadObject<UMeshPartitionDefinition>(nullptr,UTF8_TO_TCHAR(Asset.c_str()));
  if (!D) return Fail(L,S,TEXT("definition must reference a valid MeshPartitionDefinition asset"));
  TArray<NSAIMeshTerrainImport::FSourceSection> Staged;
  const auto Sections=FRectangleGeneratorUtils::ComputeSectionInfos(FInt32Point(QX,QY),FInt32Point(SX,SY));
  for(const auto& Section:Sections)
  {
   auto& Output=Staged.AddDefaulted_GetRef();TFunction<double(FVector2f)> Height;
   FRectangleGeneratorUtils::GenerateSectionMesh(Output.Mesh,Section,FVector(X,Y,0),Height);
   const FVector2d Center=(Section.MinUV+Section.MaxUV)*.5;
   Output.WorldTransform=FTransform(FVector(Center.X*X-X/2,Center.Y*Y-Y/2,0));
  }
  AMeshPartition* T=nullptr;TArray<FString> SourceIds;
  const FString Label=UTF8_TO_TCHAR(O.get_or("label",std::string("MeshTerrain")).c_str());
  // Preserve rectangle's existing256quads/64sections envelope; PNG import uses
  // the helper's stricter65536 default including duplicated boundary vertices.
  if(!NSAIMeshTerrainImport::CommitSources(nullptr,D,MoveTemp(Staged),Label,S,T,SourceIds,Error,82240))return Fail(L,S,Error);
  S.Log(TEXT("[OK] mesh_terrain -> created unsaved source terrain; preview builds asynchronously, compiled runtime build not performed"));
  return sol::make_object(L,Handle(L,S,T->GetPathName()));
 });
}
}
#endif
