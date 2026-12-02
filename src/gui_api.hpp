#pragma once
#include <cstdint>
// UTF-8 JSON and callbacks; all returned strings are owned by the engine and
// valid until the next query on that thread. Callbacks never outlive bmd_play.
struct BmdCallbacks {
    void* context;
    int (*stop)(void*);
    void (*log)(void*,const char*);
    void (*frame)(void*,const unsigned char*,int,int,int,double,double);
    int (*repeat_still)(void*)=nullptr;
    void (*preparation)(void*,int)=nullptr;
    void (*timeline)(void*,double,double)=nullptr;
};
using BmdQuery = const char* (*)(const char*);
using BmdCancelableQuery = const char* (*)(const char*,void*,int (*)(void*));
using BmdPlay = int (*)(const char*,const BmdCallbacks*);
using BmdMasterVolume = int (*)(void*);
using BmdPlayLive = int (*)(const char*,const BmdCallbacks*,BmdMasterVolume);
struct BmdDiagnosticCallbacks {void* context;int (*stop)(void*);void (*image)(void*,const char*,const unsigned char*,int,int,int);};
// Worker-owned handle; text=nullptr closes it. image is top-down BGRA.
using BmdDiagnostic=const char* (*)(void**,const char*,const BmdDiagnosticCallbacks*);
