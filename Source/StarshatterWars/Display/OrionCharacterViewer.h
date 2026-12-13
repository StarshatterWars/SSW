#pragma once

#include "Templates/SharedPointer.h"

class SWidget;
class UGameInstance;

TSharedRef<SWidget> MakeOrionCharacterViewer(UGameInstance* Game);
