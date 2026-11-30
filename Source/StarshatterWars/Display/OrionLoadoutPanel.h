#pragma once

#include "Templates/SharedPointer.h"

class SWidget;
class UMissionWeaponDlg;

TSharedRef<SWidget> MakeOrionLoadoutPanel(UMissionWeaponDlg& Editor);
