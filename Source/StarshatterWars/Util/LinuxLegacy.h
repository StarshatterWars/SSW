#pragma once

// Compatibility for the original simulation's fixed-width data and bounded
// ANSI buffers. Keep this local to SSW. No OS input or window APIs on Linux.
#if PLATFORM_LINUX
#include <cstdarg>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <strings.h>

using HANDLE = void*;
struct PALETTEENTRY { uint8 peRed, peGreen, peBlue, peFlags; };
inline void FillMemory(void* D,size_t N,uint8 V) { FMemory::Memset(D,V,N); }
using BYTE = uint8;
using WORD = uint16;
using DWORD = uint32;
using UINT = uint32;

inline void ZeroMemory(void* D, size_t N) { FMemory::Memzero(D,N); }
inline void CopyMemory(void* D,const void* S,size_t N) { FMemory::Memcpy(D,S,N); }
inline int _stricmp(const char* A,const char* B) { return strcasecmp(A,B); }
inline int _strnicmp(const char* A,const char* B,size_t N) { return strncasecmp(A,B,N); }
inline int fopen_s(FILE** Out,const char* Path,const char* Mode)
{
    if (!Out) return EINVAL;
    *Out=std::fopen(Path,Mode);
    return *Out ? 0 : errno;
}

constexpr size_t _TRUNCATE = size_t(-1);
inline int strncpy_s(char* D,size_t N,const char* S,size_t Limit)
{
    if (!D || !N) return EINVAL;
    if (!S) { D[0]=0; return EINVAL; }
    const size_t Count=strnlen(S,FMath::Min(N,Limit));
    if (Count==N && Limit!=_TRUNCATE) { D[0]=0; return ERANGE; }
    const size_t Size=FMath::Min(Count,N-1);
    FMemory::Memcpy(D,S,Size);
    D[Size]=0;
    return Count==N ? ERANGE : 0;
}
template<size_t N> inline int strncpy_s(char (&D)[N],const char* S,size_t Limit)
{ return strncpy_s(D,N,S,Limit); }
inline int strcpy_s(char* D,size_t N,const char* S) { return strncpy_s(D,N,S,N); }
template<size_t N> inline int strcpy_s(char (&D)[N],const char* S) { return strcpy_s(D,N,S); }
inline int strcat_s(char* D,size_t N,const char* S)
{
    if (!D || !N) return EINVAL;
    const size_t Offset=strnlen(D,N);
    if (Offset==N || strcpy_s(D+Offset,N-Offset,S)) { D[0]=0; return ERANGE; }
    return 0;
}
template<size_t N> inline int strcat_s(char (&D)[N],const char* S) { return strcat_s(D,N,S); }
inline int SSWFormatBuffer(char* D,size_t N,const char* Format,va_list Values)
{
    if (!D || !N) return -1;
    const int Count=std::vsnprintf(D,N,Format,Values);
    if (Count<0 || size_t(Count)>=N) { D[0]=0; return -1; }
    return Count;
}
inline int sprintf_s(char* D,size_t N,const char* Format,...)
{
    va_list Values;
    va_start(Values,Format);
    const int Count=SSWFormatBuffer(D,N,Format,Values);
    va_end(Values);
    return Count;
}
template<size_t N> inline int sprintf_s(char (&D)[N],const char* Format,...)
{
    va_list Values;
    va_start(Values,Format);
    const int Count=SSWFormatBuffer(D,N,Format,Values);
    va_end(Values);
    return Count;
}

// Numeric bindings in existing player profiles use Windows virtual key codes.
constexpr int DT_CALCRECT = 0x00000400;
constexpr int DT_VCENTER = 0x00000004;
constexpr int VK_ADD = 0x6B;
constexpr int VK_BACK = 0x08;
constexpr int VK_CONTROL = 0x11;
constexpr int VK_DECIMAL = 0x6E;
constexpr int VK_DELETE = 0x2E;
constexpr int VK_DIVIDE = 0x6F;
constexpr int VK_DOWN = 0x28;
constexpr int VK_END = 0x23;
constexpr int VK_F1 = 0x70;
constexpr int VK_F10 = 0x79;
constexpr int VK_F11 = 0x7A;
constexpr int VK_F12 = 0x7B;
constexpr int VK_F2 = 0x71;
constexpr int VK_F3 = 0x72;
constexpr int VK_F4 = 0x73;
constexpr int VK_F5 = 0x74;
constexpr int VK_F6 = 0x75;
constexpr int VK_F7 = 0x76;
constexpr int VK_F8 = 0x77;
constexpr int VK_F9 = 0x78;
constexpr int VK_HOME = 0x24;
constexpr int VK_INSERT = 0x2D;
constexpr int VK_LEFT = 0x25;
constexpr int VK_MBUTTON = 0x04;
constexpr int VK_MENU = 0x12;
constexpr int VK_MULTIPLY = 0x6A;
constexpr int VK_NEXT = 0x22;
constexpr int VK_NUMPAD0 = 0x60;
constexpr int VK_NUMPAD1 = 0x61;
constexpr int VK_NUMPAD2 = 0x62;
constexpr int VK_NUMPAD3 = 0x63;
constexpr int VK_NUMPAD4 = 0x64;
constexpr int VK_NUMPAD5 = 0x65;
constexpr int VK_NUMPAD6 = 0x66;
constexpr int VK_NUMPAD7 = 0x67;
constexpr int VK_NUMPAD8 = 0x68;
constexpr int VK_NUMPAD9 = 0x69;
constexpr int VK_PAUSE = 0x13;
constexpr int VK_PRIOR = 0x21;
constexpr int VK_RIGHT = 0x27;
constexpr int VK_SEPARATOR = 0x6C;
constexpr int VK_SHIFT = 0x10;
constexpr int VK_SPACE = 0x20;
constexpr int VK_SUBTRACT = 0x6D;
constexpr int VK_TAB = 0x09;
constexpr int VK_UP = 0x26;
#endif
