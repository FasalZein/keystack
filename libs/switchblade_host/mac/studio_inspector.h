// The native status menu reads lazily and uses synthetic processes in demo.
#pragma once
#import <Cocoa/Cocoa.h>

NSMenuItem *SBStudioPortsMenu(NSURL *configDir, BOOL demo);
