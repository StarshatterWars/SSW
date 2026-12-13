#pragma once
#include "CoreMinimal.h"
#include <sol/sol.hpp>
// Small staging-only helpers. No UObject writes, engine-version assumptions or
// terrain-bridge dependencies; callers must commit only after every field passes.
namespace NSAIWaterMutation
{
inline bool Keys(const sol::table& T,const TSet<FString>& Allowed,FString& Error)
{
 for(const auto& P:T)if(!P.first.is<std::string>()||!Allowed.Contains(UTF8_TO_TCHAR(P.first.as<std::string>().c_str()))){Error=TEXT("Unknown option");return false;}return true;
}
inline bool FloatValue(double Value,float& Out,FString& Error,double Min=-TNumericLimits<float>::Max(),double Max=TNumericLimits<float>::Max())
{
 if(!FMath::IsFinite(Value)||Value<Min||Value>Max){Error=TEXT("Numeric value is non-finite or outside its supported range");return false;}
 Out=static_cast<float>(Value);if(!FMath::IsFinite(Out)){Error=TEXT("Numeric value cannot be represented as a finite float");return false;}return true;
}
inline bool Float(const sol::table& T,const char* Key,float& Out,FString& Error,double Min=-TNumericLimits<float>::Max(),double Max=TNumericLimits<float>::Max())
{
 sol::object V=T[Key];if(!V.valid()||V==sol::lua_nil)return true;
 if(!V.is<double>()){Error=TEXT("Expected numeric option: ")+FString(UTF8_TO_TCHAR(Key));return false;}return FloatValue(V.as<double>(),Out,Error,Min,Max);
}
inline bool Bool(const sol::table& T,const char* Key,bool& Out,FString& Error)
{
 sol::object V=T[Key];if(!V.valid()||V==sol::lua_nil)return true;
 if(!V.is<bool>()){Error=TEXT("Expected boolean option: ")+FString(UTF8_TO_TCHAR(Key));return false;}Out=V.as<bool>();return true;
}
inline bool Table(const sol::table& T,const char* Key,sol::optional<sol::table>& Out,FString& Error)
{
 sol::object V=T[Key];if(!V.valid()||V==sol::lua_nil)return true;
 if(!V.is<sol::table>()){Error=TEXT("Expected table option: ")+FString(UTF8_TO_TCHAR(Key));return false;}Out=V.as<sol::table>();return true;
}
inline bool Vector(const sol::table& T,FVector& Out,FString& Error)
{
 for(const auto& P:T)
 {
  if(P.first.is<std::string>()){const auto K=P.first.as<std::string>();if(K!="x"&&K!="y"&&K!="z"){Error=TEXT("Vector requires x/y/z or indices1..3");return false;}}
  else if(!P.first.is<int>()||P.first.as<int>()<1||P.first.as<int>()>3){Error=TEXT("Vector requires x/y/z or indices1..3");return false;}
 }
 const char* Names[]={"x","y","z"};for(int32 I=0;I<3;++I){sol::object V=T[Names[I]];if(!V.valid()||V==sol::lua_nil)V=T[I+1];Out[I]=0;if(V.valid()&&V!=sol::lua_nil){if(!V.is<double>()){Error=TEXT("Vector coordinates must be numeric");return false;}Out[I]=V.as<double>();}if(!FMath::IsFinite(Out[I])||FMath::Abs(Out[I])>1e8){Error=TEXT("Vector coordinates must be finite within+/-100000000cm");return false;}}
 return true;
}
}
