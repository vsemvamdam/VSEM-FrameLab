#pragma once
#include <windows.h>
#include <functional>
#include <array>
#include <condition_variable>
#include <algorithm>
#include <iterator>
#include <cassert>
#include <cstdint>
#include <memory>
#include <string>
#include <limits>
#include <evntrace.h>
#include <evntcons.h>
#include <tdh.h>
#ifdef __MINGW32__
enum { TDH_INTYPE_UNICODESTRING=1,TDH_INTYPE_ANSISTRING,TDH_INTYPE_INT8,TDH_INTYPE_UINT8,TDH_INTYPE_INT16,TDH_INTYPE_UINT16,TDH_INTYPE_INT32,TDH_INTYPE_UINT32,TDH_INTYPE_POINTER=16,TDH_INTYPE_SID=19,TDH_INTYPE_SIZET=308,TDH_INTYPE_WBEMSID=310,DecodingSourceTlg=3 };
inline PWSTR TEI_PROPERTY_NAME(PTRACE_EVENT_INFO p,EVENT_PROPERTY_INFO* v) {return v->NameOffset?reinterpret_cast<PWSTR>((PBYTE)p+v->NameOffset):nullptr;}
#ifndef MAX_EVENT_FILTER_EVENT_ID_COUNT
#define MAX_EVENT_FILTER_EVENT_ID_COUNT 64
struct EVENT_FILTER_EVENT_ID {BOOLEAN FilterIn;UCHAR Reserved;USHORT Count;USHORT Events[1];};
#endif
#ifndef EVENT_FILTER_TYPE_EVENT_ID
#define EVENT_FILTER_TYPE_EVENT_ID 0x80000200
#endif
#endif
#ifdef __MINGW32__
#define EVENT_ENABLE_PROPERTY_IGNORE_KEYWORD_0 0x10
#endif
#include <atomic>
#ifdef __MINGW32__
constexpr DWORD D3DPRESENT_DONOTFLIP=4,D3DPRESENT_FLIPRESTART=8,D3DPRESENT_FORCEIMMEDIATE=256;
#endif
