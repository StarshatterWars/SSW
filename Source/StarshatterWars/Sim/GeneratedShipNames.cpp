#include "GeneratedShipNames.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool FGeneratedShipNames::Load(const FString& JsonFile,FString& Error)
{
 FString Text;TSharedPtr<FJsonObject> Root;
 if(!FFileHelper::LoadFileToString(Text,*JsonFile) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Root) || !Root)
 {Error=TEXT("Ship-name vocabulary could not be read.");return false;}
 TArray<FString> First,Second;
 if(!Root->TryGetStringArrayField(TEXT("prefixes"),First) || !Root->TryGetStringArrayField(TEXT("suffixes"),Second) || First.IsEmpty() || Second.IsEmpty())
 {Error=TEXT("Ship names require non-empty prefixes and suffixes.");return false;}
 for(const auto* Words:{&First,&Second})for(const FString& Word:*Words)
     if(Word.IsEmpty() || Word.Len()>32 || Word.Contains(TEXT("\n")) || Word.Contains(TEXT("\r")))
     {Error=TEXT("Invalid ship-name vocabulary entry.");return false;}
 Prefixes=MoveTemp(First);Suffixes=MoveTemp(Second);Error.Reset();return true;
}
FString FGeneratedShipNames::ForHull(FGuid Id)const
{
 if(!Id.IsValid() || Prefixes.IsEmpty() || Suffixes.IsEmpty())return {};
 // Mix all four words before selecting both parts so sequential freight IDs use the full catalog.
 uint64 Hash=(uint64(Id.A)<<32)|Id.B;
 const uint64 Tail=(uint64(Id.C)<<32)|Id.D;
 Hash^=Tail+0x9e3779b97f4a7c15ULL+(Hash<<6)+(Hash>>2);
 Hash=(Hash^(Hash>>30))*0xbf58476d1ce4e5b9ULL;
 Hash=(Hash^(Hash>>27))*0x94d049bb133111ebULL;
 Hash^=Hash>>31;
 const uint64 PrefixCount=uint64(Prefixes.Num());
 return Prefixes[Hash%PrefixCount]+TEXT(" ")+Suffixes[(Hash/PrefixCount)%uint64(Suffixes.Num())];
}
