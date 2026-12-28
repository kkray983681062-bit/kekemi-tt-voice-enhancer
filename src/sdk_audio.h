#ifndef TT_SDK_AUDIO_H
#define TT_SDK_AUDIO_H

#include <windows.h>
#include <stdint.h>
#include "telemetry_core.h"

typedef struct {
    unsigned char sha256[32];
    TTLayout layout;
    uintptr_t constructor_rva;
    unsigned char constructor[7];
    uintptr_t quality_rva;
    unsigned char quality[8];
} EngineProfile;

typedef struct {
    unsigned char sha256[32];
    DWORD image_size;
    uintptr_t capture_rva, mode_write_rva, encoder_write_rva, audio_root;
    uintptr_t device_vtable, engine_vtable, encoder_vtable, sessions_offset;
} TTChannelLayout;

typedef struct {
    BOOL quality, channels;
    DWORD image_size, header, timestamp;
    EngineProfile rate;
    TTChannelLayout stereo;
} TTSDKAudio;

/* Reads a local ZEGO SDK file as data, without loading or calling the library.
   No dispatch to a new build unless the required audio feature checks agree. */
BOOL tt_sdk_audio_file(const wchar_t *path, TTSDKAudio *out);

#endif
