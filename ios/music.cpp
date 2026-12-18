// Looping tracks use an SDL pull stream. The device consumes samples on its
// own clock even when the game thread is blocked waiting for a Metal present.
// Voices, one-shot cues and SFX stay on OpenSA2's original stream.
#include "music.h"
#include "adx.h"
#include "sa2_files.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <utility>
namespace music {
namespace {
SDL_AudioStream *stream;
AdxTrack track;
uint32_t cursor;
// The callback owns the cursor. Track replacement and pause events take the
// same lock SDL holds for the callback. Only the guest thread touches routed.
bool routed, suspended, paused;
std::atomic<uint64_t> delivered, audible;
void SDLCALL monitor(void*, const SDL_AudioSpec* spec, float* buffer, int bytes) {
    for(int i=0;i<bytes/4;i++){
        if(std::abs(buffer[i])>0.001f){
            audible.fetch_add(bytes/(4*spec->channels),std::memory_order_relaxed);
            break;
        }
    }
}
void SDLCALL fill(void *, SDL_AudioStream *s, int requested, int) {
    if (paused || suspended || track.pcm.empty()) return;
    const int stride=2*track.channels;
    while(requested>0){
        if(cursor==track.end){
            if(!track.looping)return;
            cursor=track.loopStart;
        }
        const int n=std::min<int>((requested+stride-1)/stride,track.end-cursor);
        if(n<=0||!SDL_PutAudioStreamData(s,track.pcm.data()+cursor*track.channels,n*stride))return;
        cursor+=n;
        requested-=n*stride;
        delivered.fetch_add(n,std::memory_order_relaxed);
    }
}
}
void init(){
    SDL_AudioSpec format{SDL_AUDIO_S16,2,32000};
    stream=SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,&format,fill,nullptr);
    if(stream && SDL_getenv("OPENSA2_DIAGNOSTICS"))
        SDL_SetAudioPostmixCallback(SDL_GetAudioStreamDevice(stream),monitor,nullptr);
    if(!stream)fprintf(stderr,"Music uses the guest mixer: %s\n",SDL_GetError());
}
void stop(){
    if(!stream)return;
    routed=false;
    SDL_LockAudioStream(stream);
    SDL_ClearAudioStream(stream);
    track.pcm.clear();
    cursor=0;
    SDL_UnlockAudioStream(stream);
}
bool start(const char *file){
    stop();
    if(!stream||!file||strpbrk(file,"/\\:")||strstr(file,".."))return false;
    char guest[256],host[SA2_VFS_PATH_MAX];
    snprintf(guest,sizeof guest,"resource\\gd_PC\\ADX\\%s",file);
    AdxTrack next;
    if(sa2_vfs_map(guest,host,sizeof host,nullptr,0,nullptr)!=SA2_VFS_OK||!next.read(host)){
        fprintf(stderr,"Music fallback for %s\n",file);
        return false;
    }
    SDL_AudioSpec format{SDL_AUDIO_S16,next.channels,next.rate};
    SDL_LockAudioStream(stream);
    bool ok=SDL_SetAudioStreamFormat(stream,&format,nullptr)&&SDL_SetAudioStreamGain(stream,0.65f);
    if(ok){
        track=std::move(next);
        cursor=0;
        paused=false;
    }
    bool resume=!suspended;
    SDL_UnlockAudioStream(stream);
    if(!ok||(resume&&!SDL_ResumeAudioStreamDevice(stream))){
        fprintf(stderr,"Music fallback: %s\n",SDL_GetError());
        stop();
        return false;
    }
    routed=true;
    fprintf(stderr,"SDL music: %s, %d Hz, %d channels\n",file,format.freq,format.channels);
    return true;
}
bool gain(float level){
    if (!routed)return false;
    if(SDL_SetAudioStreamGain(stream,std::clamp(level,0.f,1.f)))return true;
    stop();
    return false;
}
void appPaused(bool value){
    if(!stream)return;
    SDL_LockAudioStream(stream);
    suspended=value;
    SDL_UnlockAudioStream(stream);
    if(value)SDL_PauseAudioStreamDevice(stream);
    else SDL_ResumeAudioStreamDevice(stream);
}
void gamePaused(bool value){
    if(!stream)return;
    SDL_LockAudioStream(stream);
    paused=value;
    SDL_UnlockAudioStream(stream);
}
uint64_t audibleFrames(){return audible.load(std::memory_order_relaxed);}
uint64_t frames(){return delivered.load(std::memory_order_relaxed);}
}
