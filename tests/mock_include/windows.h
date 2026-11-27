#pragma once
#include <cstdint>
typedef void* HWND; typedef void* HINSTANCE; typedef void* HCURSOR; typedef void* HMODULE;
typedef unsigned int UINT; typedef uintptr_t WPARAM; typedef intptr_t LPARAM; typedef intptr_t LRESULT; typedef int BOOL;
typedef const char* LPCSTR; typedef unsigned long DWORD;
struct RECT { long left, top, right, bottom; };
struct MSG { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; long pt_x, pt_y; };
#define CALLBACK
#define __uuidof(x) IID{0}
#define WINAPI
#define FALSE 0
#define TRUE 1
#define WS_OVERLAPPEDWINDOW 0x00CF0000L
#define WS_VISIBLE 0x10000000L
#define IDC_ARROW ((LPCSTR)32512)
#define WM_DESTROY 2
#define WM_CLOSE 16
#define WM_KEYDOWN 256
#define WM_KEYUP 257
#define WM_KILLFOCUS 8
#define VK_BACK 8
#define VK_RETURN 13
#define VK_UP 38
#define VK_RIGHT 39
#define VK_DOWN 40
#define VK_LEFT 37
#define PM_REMOVE 1
struct WNDCLASSA { UINT style; LRESULT (CALLBACK *lpfnWndProc)(HWND, UINT, WPARAM, LPARAM); int cbClsExtra; int cbWndExtra; HINSTANCE hInstance; HCURSOR hIcon; HCURSOR hCursor; void* hbrBackground; LPCSTR lpszMenuName; LPCSTR lpszClassName; };
inline HMODULE GetModuleHandleA(const char*) { return nullptr; }
inline HCURSOR LoadCursorA(HINSTANCE, LPCSTR) { return nullptr; }
inline unsigned short RegisterClassA(const WNDCLASSA*) { return 1; }
inline BOOL AdjustWindowRect(RECT*, DWORD, BOOL) { return TRUE; }
inline HWND CreateWindowA(LPCSTR,LPCSTR,DWORD,int,int,int,int,HWND,void*,HINSTANCE,void*) { return nullptr; }
inline LRESULT DefWindowProc(HWND,UINT,WPARAM,LPARAM) { return 0; }
inline BOOL PeekMessageA(MSG*,HWND,UINT,UINT,UINT) { return FALSE; }
inline BOOL TranslateMessage(const MSG*) { return TRUE; }
inline LRESULT DispatchMessageA(const MSG*) { return 0; }
inline void PostQuitMessage(int) {}
inline BOOL DestroyWindow(HWND) { return TRUE; }
