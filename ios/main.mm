#import <UIKit/UIKit.h>
#import <AVFoundation/AVFoundation.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include "renderer.h"
#import "performance.h"
#include "touch_overlay.h"
#include "touch_pad.h"
#include "mixer.h"
#include "pace.h"
#include "audio_clock.h"
#include "music.h"
#include <atomic>
#include <array>
#include <thread>
#include <mach/mach.h>
#include <pthread.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <cstring>

extern "C" int ios_game(const char *, const char *, const char *);
namespace {
SDL_Window *window;
SDL_AudioStream *audio;
AudioClock audioClock;
sa2_touch::Overlay *overlay;
UIWindow *ui;
PerformanceMenu *performance;
bool menuPaused, resetPace;
UILabel *labels[8], *knob;
CGRect safe;
int video[2], cancelPipe[2], pace[2];
bool background, interrupted, done;
std::atomic<bool> ended;
uint32_t sequence;
TouchPad touchPad;
CGPoint restingCenter;
sa2_di_pad previous{};
uint64_t lastPump;
int frame;
bool selftest;

void sendPad(bool cancelled = false) {
    sa2_input::PadState pad{};
    sa2_touch::pad(overlay, &pad);
    if (background)
        pad = {};
    const uint16_t bits[] = {0, 4096, 8192, 16384, 32768, 16, 0, 0};
    for (int j = 1; j <= 7; j++) {
        bool down = j == 6 ? pad.lt : j == 7 ? pad.rt : (pad.buttons & bits[j]) != 0;
        labels[j].alpha = down ? 0.98 : 0.62;
    }
    CGFloat range = sa2_touch::stick_radius(overlay, safe.size.width, safe.size.height);
    float ox=0,oy=0;
    CGPoint origin = restingCenter;
    if (sa2_touch::stick_origin(overlay,&ox,&oy)) {
        origin.x = safe.origin.x + ox*safe.size.width;
        origin.y = safe.origin.y + oy*safe.size.height;
    }
    labels[0].center = origin;
    knob.center = CGPointMake(origin.x + range * pad.lx / 32768., origin.y - range * pad.ly / 32768.);
    sa2_di_pad next{};
    next.connected=1;
    next.buttons=pad.buttons;
    next.lt=pad.lt;
    next.rt=pad.rt;
    next.lx=pad.lx;
    next.ly=pad.ly;
    if (cancelled || next.lx!=previous.lx || next.ly!=previous.ly || next.buttons!=previous.buttons ||
        next.lt!=previous.lt || next.rt!=previous.rt) {
        touchPad.publish(next,cancelled);
        previous=next;
        ++sequence;
    }
}
void resetPad() {
    if (!overlay) return;
    sa2_touch::deactivate(overlay);
    sendPad(true);
}
UILabel *button(NSString *text, UIColor *color) {
    auto l = [UILabel new];
    l.userInteractionEnabled = NO;
    l.text = text;
    l.textAlignment = NSTextAlignmentCenter;
    l.backgroundColor = color;
    l.textColor = UIColor.whiteColor;
    l.clipsToBounds = YES;
    l.layer.borderColor = [UIColor colorWithWhite:1 alpha:.86].CGColor;
    l.layer.borderWidth = 1.6;
    [ui addSubview:l];
    return l;
}
void layout() {
    safe = UIEdgeInsetsInsetRect(ui.bounds, ui.safeAreaInsets);
    sa2_touch::set_size(overlay, safe.size.width, safe.size.height);
    sa2_touch::Settings cfg;
    cfg.precision_touch = true;
    cfg.scale = std::clamp<float>(410 / safe.size.height, 0.84, 1.35);
    sa2_touch::set_settings(overlay, cfg);
    for (int j = 0; j < 8; j++) {
        float x, y, w, h;
        sa2_touch::control_box(overlay, safe.size.width, safe.size.height, (sa2_touch::Control)j, &x, &y, &w,
                               &h);
        auto l = labels[j];
        l.bounds = CGRectMake(0, 0, 2 * w, 2 * h);
        l.center = CGPointMake(safe.origin.x + x, safe.origin.y + y);
        l.layer.cornerRadius = std::min(w, h);
        l.font = [UIFont systemFontOfSize:j == 5 ? 12 : std::min(21.f, h) weight:UIFontWeightBold];
    }
    [performance layoutIn:safe start:labels[5].frame right:labels[7].frame];
    restingCenter=labels[0].center;
    labels[0].alpha = 0.4;
    knob.alpha = 0.64;
    CGFloat radius = sa2_touch::stick_radius(overlay, safe.size.width, safe.size.height) * 0.46;
    knob.bounds = CGRectMake(0, 0, radius * 2, radius * 2);
    knob.layer.cornerRadius = radius;
    sendPad();
}
void controls() {
    ui = (__bridge UIWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                                     SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr);
    overlay = sa2_touch::create(nullptr, nullptr);
    NSArray *names = @[ @"", @"A", @"B", @"X", @"Y", @"START", @"L", @"R" ];
    auto dark = [UIColor colorWithRed:.05 green:.13 blue:.24 alpha:.82];
    NSArray *colors = @[
        dark, UIColor.systemGreenColor, UIColor.systemRedColor, UIColor.systemBlueColor,
        UIColor.systemOrangeColor, dark, dark, dark
    ];
    for (int j = 0; j < 8; j++)
        labels[j] = button(names[j], colors[j]);
    knob = button(@"", UIColor.systemBlueColor);
    performance = [[PerformanceMenu alloc] initWithWindow:ui];
    layout();
}
void audioState() {
    music::appPaused(background || menuPaused || interrupted);
    if (!audio)
        return;
    audioClock.reset();
    if (background || menuPaused || interrupted) {
        SDL_PauseAudioStreamDevice(audio);
        SDL_ClearAudioStream(audio);
    } else {
        [[AVAudioSession sharedInstance] setActive:YES error:nil];
        SDL_ResumeAudioStreamDevice(audio);
    }
}
void touch(SDL_Event e) {
    if (performance.open || menuPaused || background) return;
    auto &t = e.tfinger;
    t.x = (t.x * ui.bounds.size.width - safe.origin.x) / safe.size.width;
    t.y = (t.y * ui.bounds.size.height - safe.origin.y) / safe.size.height;
    if (sa2_touch::handle_event(overlay, e))
        sendPad(e.type==SDL_EVENT_FINGER_CANCELED);
}
Sa2ServiceDecision pump(void *) {
    if (SDL_GetTicksNS() - lastPump < 4000000 && !ended)
        return Sa2ServiceDecision::Continue;
    do {
      @autoreleasepool {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_TERMINATING:
                done = true;
                break;
            case SDL_EVENT_WILL_ENTER_BACKGROUND:
                background = true;
                resetPad();
                audioState();
                break;
            case SDL_EVENT_DID_ENTER_FOREGROUND:
                background = false;
                interrupted = false;
                audioState();
                layout();
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                resetPad();
                break;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
                layout();
                break;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_CANCELED:
            case SDL_EVENT_FINGER_UP:
                touch(e);
                break;
            }
        }
        if (menuPaused != performance.open) {
            menuPaused = performance.open;
            resetPad();
            audioState();
        }
        lastPump = SDL_GetTicksNS();
        if (background || menuPaused) {
            // Withhold the next pace token while UIKit handles the menu.
            resetPace = true;
            [performance resetSample];
            SDL_Delay(background ? 80 : 16);
        }
      }
    } while ((background || menuPaused) && !done && !ended);
    return done || ended ? Sa2ServiceDecision::Cancel : Sa2ServiceDecision::Continue;
}
void testInput() {
    // Exercise the overlay and pipe with synthetic fingers only in an explicit test run.
    if (!selftest)
        return;
    for (int start : {135, 240, 340, 440, 540, 640, 740, 840, 940, 1040, 1140, 1240, 1340, 1440, 1540}) {
        if (frame != start && frame != start + 6)
            continue;
        CGPoint center =
            labels[start <= 240 || (!getenv("SA2_TEST_SPAWN_LEVEL") && start >= 640 && start <= 940) ? 5 : 1]
                .center;
        SDL_Event e{};
        e.type = frame == start ? SDL_EVENT_FINGER_DOWN : SDL_EVENT_FINGER_UP;
        e.tfinger.fingerID = 321;
        e.tfinger.touchID = 123;
        e.tfinger.x = center.x / ui.bounds.size.width;
        e.tfinger.y = center.y / ui.bounds.size.height;
        touch(e);
    }
}
int play() {
    auto fm = NSFileManager.defaultManager;
    NSString *root = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"Game"];
#ifdef OPENSA2_RUNTIME_ONLY
    if (![fm fileExistsAtPath:[root stringByAppendingPathComponent:@"game.ops"]]) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "OpenSA2",
            "Game data required. Use ios/pack.py on your computer with your own PC game files, "
            "then sign and install the resulting IPA. See README-iOS.md.", window);
        return 0;
    }
#endif
    NSString *save =
        [NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES) firstObject];
    NSString *config = [save stringByAppendingPathComponent:@"Config"];
    if (![fm createDirectoryAtPath:config withIntermediateDirectories:YES attributes:nil error:nil])
        return 2;
    for (NSString *name in @[ @"UserConfig.cfg", @"Keyboard.cfg" ]) {
        NSString *dest = [config stringByAppendingPathComponent:name];
        if (![fm fileExistsAtPath:dest] && ![fm copyItemAtPath:[root stringByAppendingPathComponent:name]
                                                        toPath:dest
                                                         error:nil])
            return 3;
    }
    if (pipe(video) || pipe(cancelPipe) || pipe(pace))
        return 4;

    signal(SIGPIPE, SIG_IGN);
    setenv("SA2_PLAY_FRAMESKIP", "auto", 0);
    setenv("SA2_GUEST_CMDLINE", "-r", 1);

    setenv("OPENSA2_VIDEO", std::to_string(video[1]).c_str(), 1);
    setenv("SA2_REC_PACE_FD", std::to_string(pace[0]).c_str(), 1);
    setenv("SA2_REC_TRACE",
           [NSTemporaryDirectory() stringByAppendingPathComponent:@"game.stream"].fileSystemRepresentation,
           1);
    selftest = getenv("OPENSA2_TEST") != nullptr;
    // Explicit, local device smoke test. No input replay or personal data.
    NSString *diagnostic = getenv("OPENSA2_DIAGNOSTICS")
        ? [NSTemporaryDirectory() stringByAppendingPathComponent:@"opensa2-run.txt"] : nil;
    if (diagnostic) {
        NSString *log = [NSTemporaryDirectory() stringByAppendingPathComponent:@"opensa2-runtime.log"];
        int logFD = open(log.fileSystemRepresentation, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (logFD >= 0) {
            dup2(logFD, STDERR_FILENO);
            close(logFD);
            setvbuf(stderr, nullptr, _IONBF, 0);
        }
        fprintf(stderr, "OpenSA2 start pid=%d\n", getpid());
    }
    [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationDidEnterBackgroundNotification
        object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) {
            background = true;
            resetPad();
            audioState();
        }];
    [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationDidBecomeActiveNotification
        object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) {
            background = interrupted = false;
            audioState();
        }];
    controls();
    SDL_AudioSpec spec{SDL_AUDIO_F32, 2, 48000};
    audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!audio)
        fprintf(stderr, "audio unavailable: %s\n", SDL_GetError());
    music::init();
    audioState();
    [NSNotificationCenter.defaultCenter
        addObserverForName:AVAudioSessionInterruptionNotification
                    object:nil
                     queue:NSOperationQueue.mainQueue
                usingBlock:^(NSNotification *event) {
                  interrupted = [event.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue] ==
                                AVAudioSessionInterruptionTypeBegan;
                  audioState();
                }];
    std::string base = root.fileSystemRepresentation, writable = save.fileSystemRepresentation;
    DisplayCadence cadence;
    metalConfigureFrame(performance.profile.shortSide, true);
    // Let the game prepare frame N+1 while Metal encodes frame N.
    // The following frame still waits for presentation, bounding input lag.
    if (write(pace[1], "F", 1) != 1) return 6;
    std::thread([base, writable] {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        int code = ios_game(base.c_str(), writable.c_str(), (base + "/game.ops").c_str());
        fprintf(stderr, "game exit %d\n", code);
        ended = true;
    }).detach();
    Sa2StreamReader stream;
    Sa2Mixer mix;
    Sa2Record record;
    mix.set_store_check_every(64);
    mix.set_limiter(true);
    stream.set_live_hashing(false);
    auto result = stream.open_live(video[0], cancelPipe[0], pump, nullptr, 8);
    Sa2Pace schedule(1.0, 0.055);
    int mode = -1, level = -1;
    uint64_t samples = 0, lastReport = SDL_GetTicksNS(), lastRendered = 0;
    float peak = 0;
    while (result.status == Sa2ReadStatus::Ready && !done) {
        @autoreleasepool {
            do {
                result = stream.next_live(&record);
                if (result.status != Sa2ReadStatus::Ready)
                    break;
                if (record.kind == SA2S_AUDIO)
                    mix.on_audio(record, stream);
                else if (record.kind == SA2S_FRAME) {
                    frame++;
                    if (diagnostic && (frame < 10 || frame % 30 == 0)) {
                        task_vm_info_data_t vm{};
                        mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
                        task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &n);
                        fprintf(stderr, "frame=%d physical=%llu MB virtual=%llu MB\n", frame,
                            (uint64_t)vm.phys_footprint >> 20, (uint64_t)vm.virtual_size >> 20);
                    }
                    testInput();
                    mix.on_frame(record.virtual_us);
                    auto &pcm = mix.block();
                    if (audio && !interrupted && !background && !pcm.empty()) {
                        int queued = std::max(0, SDL_GetAudioStreamQueued(audio)) / 8;
                        if (queued > 9600) {
                            SDL_ClearAudioStream(audio);
                            audioClock.reset();
                            queued = 0;
                        }
                        auto &block = audioClock.fit(pcm, SDL_GetTicksNS(), queued);
                        if (SDL_PutAudioStreamData(audio, block.data(), int(block.size() * sizeof(float))))
                            samples += block.size() / 2;
                        if (selftest)
                            for (float v : pcm)
                                peak = std::max(peak, std::abs(v));
                    }
                    mix.clear_block();
                    if (pump(nullptr) == Sa2ServiceDecision::Cancel)
                        break;
                    const double now = double(SDL_GetTicksNS()) / 1e9;
                    if (resetPace) {
                        schedule = Sa2Pace(1.0, 0.055);
                        lastReport = SDL_GetTicksNS();
                        lastRendered = metalRenderedFrames();
                        resetPace = false;
                    }
                    auto slot = schedule.schedule(record.virtual_us, now);
                    if (slot.target > now)
                        SDL_DelayNS(uint64_t(std::min(0.100, slot.target - now) * 1e9));
                    // Sample touches received during frame pacing before
                    // releasing the game thread for its next input poll.
                    if (pump(nullptr) == Sa2ServiceDecision::Cancel) break;
                    metalPresent();
                    [performance sampleFrames:metalRenderedFrames() now:SDL_GetTicksNS()];
                    const auto profile = performance.profile;
                    metalConfigureFrame(profile.shortSide, cadence.drawNext(record.virtual_us, profile.fps));
                    schedule.presented(record.virtual_us, slot, double(SDL_GetTicksNS()) / 1e9);
                    if (write(pace[1], "F", 1) != 1)
                        return 6;
                    if ((selftest || diagnostic) && frame % 120 == 0 && SDL_GetTicksNS() - lastReport >= 1000000000) {
                        auto report = SDL_GetTicksNS();
                        auto rendered = metalRenderedFrames();
                        double fps = (rendered - lastRendered) * 1.e9 / double(report - lastReport);
                        fprintf(stderr, "frame %d audio %llu peak %.4f input %u music %llu fps %.1f\n",
                            frame, samples, peak, sequence, music::frames(), fps);
                        if (diagnostic) {
                            NSString *line = [NSString stringWithFormat:
                                @"frame=%d presented=%llu mode=%d level=%d fps=%.1f music=%llu musicOutput=%llu input=%u limit=%d pixels=%d",
                                frame, rendered, mode, level, fps,
                                music::frames(), music::audibleFrames(), sequence, profile.fps, profile.shortSide];
                            [line writeToFile:diagnostic atomically:YES encoding:NSUTF8StringEncoding error:nil];
                        }
                        lastReport = report;
                        lastRendered = rendered;
                    }
                } else if (record.kind == SA2S_NOTE) {
                    if (diagnostic) sscanf(record.note.c_str(), "state mode=%d level=%d", &mode, &level);
                    fprintf(stderr, "%s\n", record.note.c_str());
                } else
                    metalRecord(record);
            } while (record.kind != SA2S_FRAME && !done);
        }
    }
    if (!done)
        fprintf(stderr, "stream stopped: %s\n", result.detail.c_str());
    return done ? 0 : 5;
}
} // namespace
extern "C" void ios_read_touch_pad(sa2_di_pad *out) {
    *out = touchPad.sample(SDL_GetTicksNS());
}
int main(int argc, char **argv) {
    @autoreleasepool {
        SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
        SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "2");
        SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "playback");
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS))
            return 1;
        window = SDL_CreateWindow("OpenSA2", 1280, 720,
                                  SDL_WINDOW_FULLSCREEN | SDL_WINDOW_METAL | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!window || !metalStart(window)) {
            fprintf(stderr, "%s\n", SDL_GetError());
            return 2;
        }
        SDL_DisableScreenSaver();
        int rc = play();
        if (rc) {
            fprintf(stderr, "OpenSA2 stopped %d\n", rc);
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OpenSA2",
                                     "The game stopped. Check the device log for details.", window);
        }
        return rc;
    }
}
