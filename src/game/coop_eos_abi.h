#pragma once
// the room codes' add-on (eos_plugin/: blackxr_eos.dll, libblackxr_eos.so): epic online services behind a plain C
// interface, built apart with the sdk and the product's ids (coop-online.toml, never in git) and shipped beside the
// game, which loads it at run time (coop_online.cpp). no epic header or id in the game's own source. all calls on the
// game thread
#include <stdint.h>

#define BXE_VERSION 1

#if defined(_WIN32)
#define BXE_EXPORT extern "C" __declspec(dllexport)
#else
#define BXE_EXPORT extern "C" __attribute__((visibility("default")))
#endif

typedef void (*bxe_log_fn)(const char* line);

enum { BXE_TEXT_CODE = 0, BXE_TEXT_STATUS = 1, BXE_TEXT_ERROR = 2 };

// the functions the game looks up, by name
typedef int (*bxe_version_fn)(void);
// host: 1 makes a room (its code then from bxe_text), 0 joins `code`. build: rooms only meet their own (protocol and
// disc). cache: a writable folder (the sign-in kept there). false: bxe_text(ERROR) says why
typedef int (*bxe_start_fn)(int host, const char* code, const char* build, const char* name, const char* cache,
                             int max_members, bxe_log_fn log);
typedef void (*bxe_void_fn)(void);
typedef int (*bxe_int_fn)(void);
typedef uint64_t (*bxe_partner_fn)(void);
typedef int (*bxe_text_fn)(int which, char* out, int cap);
typedef int (*bxe_send_fn)(uint64_t peer, const void* data, int bytes);
typedef int (*bxe_receive_fn)(uint64_t* peer, void* data, int cap);  // bytes, -1 none
typedef int (*bxe_name_fn)(uint64_t peer, char* out, int cap);
