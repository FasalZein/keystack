#pragma once
#import <Cocoa/Cocoa.h>

/// Studio never guesses a user's profile. Only live boot supplies a config directory.
NSURL *SBStudioConfigDir(void);
BOOL SBStudioIsDemo(void);
