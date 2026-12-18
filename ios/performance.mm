#import "performance.h"
#include <atomic>
#include <cmath>

namespace {
std::atomic<int> stageTicks{1};
NSString *const modeKey = @"FrameMode";

UIColor *accent() {
    return [UIColor colorWithRed:0.31 green:0.86 blue:1 alpha:1];
}
void roundView(UIView *view, CGFloat radius, UIColor *border) {
    view.layer.cornerCurve = kCACornerCurveContinuous;
    view.layer.cornerRadius = radius;
    view.layer.borderWidth = 1;
    view.layer.borderColor = border.CGColor;
}
UILabel *caption(UIView *parent, CGFloat size, UIFontWeight weight, UIColor *color) {
    UILabel *label = [UILabel new];
    label.textColor = color;
    label.font = [UIFont systemFontOfSize:size weight:weight];
    label.adjustsFontSizeToFitWidth = YES;
    label.minimumScaleFactor = 0.8;
    [parent addSubview:label];
    return label;
}
}

extern "C" int ios_min_stage_ticks(void) {
    return stageTicks.load(std::memory_order_relaxed);
}

@implementation PerformanceMenu {
    UIButton *_badge, *_rows[3];
    UIView *_shade, *_card;
    UILabel *_status, *_counter;
    UIImageView *_marks[3];
    FrameMode _mode;
    uint64_t _lastTime, _lastFrames;
}

- (instancetype)initWithWindow:(UIWindow *)window {
    if (!(self = [super init])) return nil;
    NSInteger saved = [NSUserDefaults.standardUserDefaults integerForKey:modeKey];
    _mode = saved >= 0 && saved <= 2 ? FrameMode(saved) : FrameMode::Auto;

    _badge = [UIButton buttonWithType:UIButtonTypeSystem];
    _badge.tintColor = accent();
    _badge.accessibilityLabel = @"Настройки частоты кадров";
    _badge.accessibilityIdentifier = @"fpsMenu";
    [_badge addTarget:self action:@selector(show) forControlEvents:UIControlEventTouchUpInside];
    [window addSubview:_badge];
    // Keep a 44 pt hit area around the smaller in-game readout.
    UIView *pill = [[UIView alloc] initWithFrame:CGRectMake(0, 7, 90, 30)];
    pill.userInteractionEnabled = NO;
    pill.backgroundColor = [UIColor colorWithRed:.025 green:.07 blue:.15 alpha:.86];
    roundView(pill, 15, [accent() colorWithAlphaComponent:.56]);
    [_badge addSubview:pill];
    UIImageView *icon = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:@"slider.horizontal.3"]];
    icon.frame = CGRectMake(10, 7, 16, 16);
    icon.contentMode = UIViewContentModeScaleAspectFit;
    [pill addSubview:icon];
    _counter = caption(pill, 13, UIFontWeightBold, UIColor.whiteColor);
    _counter.frame = CGRectMake(29, 0, 54, 30);
    _counter.textAlignment = NSTextAlignmentCenter;
    _counter.font = [UIFont monospacedDigitSystemFontOfSize:13 weight:UIFontWeightBold];
    _counter.text = @"— FPS";

    _shade = [[UIView alloc] initWithFrame:window.bounds];
    _shade.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    _shade.hidden = YES;
    _shade.accessibilityViewIsModal = YES;
    _shade.backgroundColor = [UIColor colorWithWhite:0 alpha:.54];
    [window addSubview:_shade];
    UIButton *dismiss = [[UIButton alloc] initWithFrame:_shade.bounds];
    dismiss.autoresizingMask = _shade.autoresizingMask;
    dismiss.isAccessibilityElement = NO;
    [dismiss addTarget:self action:@selector(close) forControlEvents:UIControlEventTouchUpInside];
    [_shade addSubview:dismiss];
    _card = [UIView new];
    _card.backgroundColor = [UIColor colorWithRed:.042 green:.084 blue:.16 alpha:.99];
    roundView(_card, 26, [UIColor colorWithWhite:1 alpha:.18]);
    [_shade addSubview:_card];

    auto title = caption(_card, 23, UIFontWeightBold, UIColor.whiteColor);
    title.text = @"Частота кадров";
    title.frame = CGRectMake(22, 14, 240, 32);
    UIButton *close = [UIButton buttonWithType:UIButtonTypeSystem];
    close.tintColor = [UIColor colorWithWhite:1 alpha:.75];
    [close setImage:[UIImage systemImageNamed:@"xmark.circle.fill"
        withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:25]] forState:UIControlStateNormal];
    close.accessibilityLabel = @"Продолжить игру";
    close.frame = CGRectMake(364, 8, 44, 44);
    [close addTarget:self action:@selector(close) forControlEvents:UIControlEventTouchUpInside];
    [_card addSubview:close];

    NSArray *names = @[@"Авто", @"30 FPS", @"60 FPS"];
    NSArray *details = @[@"До 60 FPS, при нагреве — 30", @"Меньше нагрев и расход заряда", @"При нагреве ниже разрешение"];
    NSArray *symbols = @[@"wand.and.stars", @"leaf.fill", @"speedometer"];
    for (int i = 0; i < 3; i++) {
        UIButton *row = _rows[i] = [UIButton buttonWithType:UIButtonTypeSystem];
        row.frame = CGRectMake(14, 57 + 63*i, 392, 57);
        row.tag = i;
        row.accessibilityLabel = [NSString stringWithFormat:@"%@. %@", names[i], details[i]];
        row.accessibilityIdentifier = @[@"modeAuto", @"mode30", @"mode60"][i];
        [row addTarget:self action:@selector(choose:) forControlEvents:UIControlEventTouchUpInside];
        [row addTarget:self action:@selector(press:) forControlEvents:UIControlEventTouchDown | UIControlEventTouchDragEnter];
        [row addTarget:self action:@selector(releaseRow:) forControlEvents:UIControlEventTouchDragExit |
            UIControlEventTouchCancel | UIControlEventTouchUpInside | UIControlEventTouchUpOutside];
        [_card addSubview:row];
        UIImageView *image = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:symbols[i]]];
        image.frame = CGRectMake(16, 16, 25, 25);
        image.contentMode = UIViewContentModeScaleAspectFit;
        [row addSubview:image];
        auto name = caption(row, 17, UIFontWeightSemibold, UIColor.whiteColor);
        name.frame = CGRectMake(56, 7, 275, 21);
        name.text = names[i];
        auto detail = caption(row, 13, UIFontWeightRegular, [UIColor colorWithWhite:1 alpha:.75]);
        detail.frame = CGRectMake(56, 29, 288, 19);
        detail.text = details[i];
        _marks[i] = [UIImageView new];
        _marks[i].frame = CGRectMake(352, 17, 23, 23);
        [row addSubview:_marks[i]];
    }
    _status = caption(_card, 13, UIFontWeightMedium, accent());
    _status.frame = CGRectMake(12, 249, 396, 24);
    _status.textAlignment = NSTextAlignmentCenter;
    [self refresh];
    return self;
}

- (void)layoutIn:(CGRect)safe start:(CGRect)start right:(CGRect)right {
    CGFloat x = (CGRectGetMaxX(start) + CGRectGetMinX(right) - 90) / 2;
    _badge.frame = CGRectMake(round(x), round(CGRectGetMidY(start)) - 22, 90, 44);
    _card.bounds = CGRectMake(0, 0, 420, 284);
    _card.center = CGPointMake(CGRectGetMidX(safe), CGRectGetMidY(safe));
}

- (void)refresh {
    NSProcessInfo *info = NSProcessInfo.processInfo;
    Heat heat = Heat(info.thermalState);
    _profile = powerProfile(_mode, heat, info.lowPowerModeEnabled);
    stageTicks.store(60 / _profile.fps, std::memory_order_relaxed);
    for (int i = 0; i < 3; i++) {
        BOOL selected = i == int(_mode);
        UIButton *row = _rows[i];
        row.accessibilityTraits = UIAccessibilityTraitButton | (selected ? UIAccessibilityTraitSelected : 0);
        row.tintColor = selected ? accent() : [UIColor colorWithWhite:1 alpha:.65];
        row.backgroundColor = selected ? [accent() colorWithAlphaComponent:.15] : [UIColor colorWithWhite:1 alpha:.065];
        roundView(row, 15, selected ? accent() : UIColor.clearColor);
        _marks[i].image = [UIImage systemImageNamed:selected ? @"checkmark.circle.fill" : @"circle"];
    }
    NSString *reason = heat >= Heat::Hot ? @"Сильный нагрев" :
        heat == Heat::Warm ? @"Умеренный нагрев" :
        info.lowPowerModeEnabled ? @"Энергосбережение" : @"Температура в норме";
    _status.text = [NSString stringWithFormat:@"%@   ·   Лимит %d FPS", reason, _profile.fps];
}
- (void)press:(UIButton *)row { row.alpha = .65; }
- (void)releaseRow:(UIButton *)row { row.alpha = 1; }
- (void)choose:(UIButton *)row {
    _mode = FrameMode(row.tag);
    [NSUserDefaults.standardUserDefaults setInteger:row.tag forKey:modeKey];
    [self refresh];
}
- (void)show {
    [self refresh];
    _open = YES;
    _shade.hidden = NO;
    if (!UIAccessibilityIsReduceMotionEnabled()) {
        _card.transform = CGAffineTransformMakeScale(.95, .95);
        [UIView animateWithDuration:.2 delay:0 usingSpringWithDamping:1 initialSpringVelocity:0
            options:UIViewAnimationOptionAllowUserInteraction | UIViewAnimationOptionBeginFromCurrentState
            animations:^{ self->_card.transform = CGAffineTransformIdentity; } completion:nil];
    }
    UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification, _rows[int(_mode)]);
}
- (void)close {
    _open = NO;
    _shade.hidden = YES;
    [self refresh];
    [self resetSample];
    UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification, _badge);
}
- (void)resetSample { _lastTime = 0; }
- (void)sampleFrames:(uint64_t)frames now:(uint64_t)now {
    const auto elapsed = now - _lastTime;
    if (_lastTime && elapsed < 1000000000) return;
    if (_lastTime) {
        NSString *text = [NSString stringWithFormat:@"%.0f FPS", (frames - _lastFrames)*1.e9 / elapsed];
        if (![_counter.text isEqualToString:text]) _counter.text = _badge.accessibilityValue = text;
    }
    _lastFrames = frames;
    _lastTime = now;
    NSProcessInfo *info = NSProcessInfo.processInfo;
    auto next = powerProfile(_mode, Heat(info.thermalState), info.lowPowerModeEnabled);
    if (next.fps != _profile.fps || next.shortSide != _profile.shortSide) [self refresh];
}
@end
