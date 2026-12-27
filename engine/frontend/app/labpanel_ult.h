// labpanel_ult.h — the lab mode panel's Ultimate tabs (labpanel_ult.cpp): fighter_param and vl.prc values, and ATTACK arguments.
#pragma once
#ifdef SM_IMGUI
extern "C" {
#include "fsession.h"
#include "labctl.h"
}

void labpanel_ult_fighters(LabCtl *lab, const FSession *s);
void labpanel_ult_moves(LabCtl *lab, const FSession *s);
// The Recent tab's editor range and shipped value for an Ultimate key (SM_PK_ULT_*); false when the fighter is not in the match.
bool labpanel_ult_range(const World &w, u32 key, u32 owner, f32 *lo, f32 *hi, f32 *ship, bool *whole);
#endif
