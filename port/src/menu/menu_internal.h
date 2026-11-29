// What the menus share among themselves: the settings menu owns Dear
// ImGui's context and draws every menu in one frame of it.

#ifndef MENU_INTERNAL_H
#define MENU_INTERNAL_H

#include <stdint.h>

// Whether ImGui is set up, without which no menu opens
bool AreMenusReady();

// Lays the main menu out over the whole window: its background, and, unless
// the settings menu covers it, its buttons
void LayOutMainMenu(uint32_t width, uint32_t height, bool isCovered);

#endif
