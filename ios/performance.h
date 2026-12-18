#pragma once
#import <UIKit/UIKit.h>
#include "power.h"

@interface PerformanceMenu : NSObject
@property(nonatomic, readonly) BOOL open;
@property(nonatomic, readonly) PowerProfile profile;
- (instancetype)initWithWindow:(UIWindow *)window;
- (void)layoutIn:(CGRect)safe start:(CGRect)start right:(CGRect)right;
- (void)sampleFrames:(uint64_t)frames now:(uint64_t)now;
- (void)resetSample;
@end
