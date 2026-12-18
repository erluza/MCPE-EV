#ifndef MCPSP_CLIENT_GUI_CLASSIC_JAVA_INVENTORY_H
#define MCPSP_CLIENT_GUI_CLASSIC_JAVA_INVENTORY_H

#include "client/gui/screens/menu.h"
#include <pspctrl.h>

void classicInventoryPrepare();
void classicJavaOptionChanged(int enabled);

void classicJavaInventoryDraw(MenuState& s);
void classicJavaInventoryInput(MenuState& s, unsigned int pressed, unsigned int held,
                               const SceCtrlData& pad);

void classicJavaWorkbenchOpen();
bool classicJavaCraftingIsOpen();
void classicJavaCraftingDraw(MenuState& s);
void classicJavaCraftingInput(MenuState& s, unsigned int pressed, unsigned int held,
                              const SceCtrlData& pad);

void classicJavaCloseAll(bool dropItems);

#endif
