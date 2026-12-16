#ifndef MCPSP_SAVE_PROMPT_H
#define MCPSP_SAVE_PROMPT_H

#include "client/gui/screens/menu.h"

// Heritage-style PS2 save storage prompt shown before the title screen.
// Returns PS2_SAVE_TARGET_MC0 / MASS / NONE after validating the selection.
int ps2RunSaveSetupPrompt(MenuState& s);

#endif
