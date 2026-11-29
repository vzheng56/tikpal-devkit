// fake_voice.c: the test sets g_voice (and what asking again makes it, g_voice_then; whether it is time to, g_voice_due)
// and reads g_voice_saves, g_voice_asks.
#pragma once
#include "yk_voice_consent.h"
#include "yk_voice_store.h"

extern yk_voice_consent_t g_voice, g_voice_then;
extern int g_voice_saves, g_voice_asks;
extern bool g_voice_due;
