// Keystack submenu destinations. Private MENU_STATUS_SETTINGS selectors in app_studio.blood.
#pragma once
#import <Cocoa/Cocoa.h>

typedef NS_ENUM(int32_t, SBStudioDestination) {
    SBStudioExtensions = 1,
    SBStudioGeneral,
    SBStudioSnippets,
    SBStudioPorts,
    SBStudioActivity,
    SBStudioExpansion,
};
NSMenuItem *SBStudioMenuItem(NSURL *configDir, BOOL demo);
void SBStudioChoose(NSURL *configDir, BOOL demo, SBStudioDestination destination);
void SBStudioChooseListener(NSURL *configDir, BOOL demo, NSInteger pid, int64_t start, NSInteger port);
