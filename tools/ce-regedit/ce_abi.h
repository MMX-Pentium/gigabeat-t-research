#ifndef CE_ABI_H
#define CE_ABI_H
/* Windows CE 5.0, 32-bit ARM. No desktop Windows SDK types are used. */
typedef unsigned long DWORD;
typedef unsigned int UINT;
typedef int BOOL;
typedef long LONG;
typedef unsigned char BYTE;
typedef unsigned short WCHAR;
typedef void *HANDLE;
typedef HANDLE HKEY;
typedef HANDLE HWND;
typedef HANDLE HDC;
typedef HANDLE HINSTANCE;
typedef HANDLE HBRUSH;
typedef unsigned int WPARAM;
typedef long LPARAM;
typedef long LRESULT;
typedef DWORD COLORREF;
typedef struct { LONG x,y; } POINT;
typedef struct { LONG left,top,right,bottom; } RECT;
typedef struct { DWORD lo,hi; } FILETIME;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime,ftLastAccessTime,ftLastWriteTime;
    DWORD nFileSizeHigh,nFileSizeLow,dwOID; WCHAR cFileName[260]; } CE_FIND_DATA;
typedef LRESULT (*WNDPROC)(HWND,UINT,WPARAM,LPARAM);
typedef struct { UINT style; WNDPROC lpfnWndProc; int cbClsExtra,cbWndExtra;
    HINSTANCE hInstance; HANDLE hIcon,hCursor; HBRUSH hbrBackground;
    const WCHAR *lpszMenuName,*lpszClassName; } WNDCLASSW;
typedef struct { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; } MSG;
typedef struct { HDC hdc; BOOL fErase; RECT rcPaint; BOOL fRestore,fIncUpdate; unsigned char rgbReserved[32]; } PAINTSTRUCT;
typedef struct { HANDLE hProcess,hThread; DWORD dwProcessId,dwThreadId; } PROCESS_INFORMATION;
#define NULL ((void *)0)
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define WM_DESTROY 2
#define WM_PAINT 15
#define WM_CLOSE 16
#define WM_ACTIVATE 6
#define WM_KEYDOWN 0x100
#define WM_SYSKEYDOWN 0x104
#define WM_HOTKEY 0x312
#define VK_BACK 8
#define VK_RETURN 13
#define VK_ESCAPE 27
#define VK_LEFT 37
#define VK_UP 38
#define VK_RIGHT 39
#define VK_DOWN 40
#define VK_HOME 0x24
#define VK_LWIN 0x5b
#define VK_RWIN 0x5c
#define VK_PLAY 0xfa
#define VK_MEDIA_PLAY_PAUSE 0xb3
#define DT_LEFT 0
#define DT_SINGLELINE 0x20
#define DT_END_ELLIPSIS 0x8000
#define TRANSPARENT 1
#define DEFAULT_GUI_FONT 17
#define RGB(r,g,b) ((COLORREF)((r)|((g)<<8)|((b)<<16)))
/* File API */
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define FILE_ATTRIBUTE_NORMAL 0x80
#define FILE_ATTRIBUTE_READONLY 0x1
#define FILE_ATTRIBUTE_ROM 0x40
#define FILE_ATTRIBUTE_DIRECTORY 0x10
/* Registry API */
#define HKEY_CLASSES_ROOT ((HKEY)0x80000000UL)
#define HKEY_CURRENT_USER ((HKEY)0x80000001UL)
#define HKEY_LOCAL_MACHINE ((HKEY)0x80000002UL)
#define HKEY_USERS ((HKEY)0x80000003UL)
#define ERROR_SUCCESS 0
#define ERROR_MORE_DATA 234
#define ERROR_NO_MORE_ITEMS 259
#define REG_NONE 0
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_MULTI_SZ 7
#define REG_CREATED_NEW_KEY 1
#define REG_OPENED_EXISTING_KEY 2
extern BOOL ReadFile(HANDLE,void *,DWORD,DWORD *,void *);
extern BOOL WriteFile(HANDLE,const void *,DWORD,DWORD *,void *);
extern DWORD SetFilePointer(HANDLE,LONG,LONG *,DWORD);
extern BOOL FlushFileBuffers(HANDLE);
extern BOOL CloseHandle(HANDLE);
extern DWORD GetLastError(void);
extern HANDLE CreateFileW(const WCHAR *,DWORD,DWORD,void *,DWORD,DWORD,HANDLE);
extern BOOL DeleteFileW(const WCHAR *);
extern DWORD GetFileAttributesW(const WCHAR *);
extern HANDLE FindFirstFileW(const WCHAR *,CE_FIND_DATA *);
extern BOOL FindNextFileW(HANDLE,CE_FIND_DATA *);
extern BOOL FindClose(HANDLE);
extern BOOL MoveFileW(const WCHAR *,const WCHAR *);
extern BOOL CopyFileW(const WCHAR *,const WCHAR *,BOOL);
extern BOOL CreateProcessW(const WCHAR *,WCHAR *,void *,void *,BOOL,DWORD,void *,const WCHAR *,void *,PROCESS_INFORMATION *);
extern LONG RegOpenKeyExW(HKEY,const WCHAR *,DWORD,DWORD,HKEY *);
extern LONG RegCreateKeyExW(HKEY,const WCHAR *,DWORD,WCHAR *,DWORD,DWORD,void *,HKEY *,DWORD *);
extern LONG RegCloseKey(HKEY);
extern LONG RegEnumKeyExW(HKEY,DWORD,WCHAR *,DWORD *,DWORD *,WCHAR *,DWORD *,FILETIME *);
extern LONG RegEnumValueW(HKEY,DWORD,WCHAR *,DWORD *,DWORD *,DWORD *,BYTE *,DWORD *);
extern LONG RegQueryValueExW(HKEY,const WCHAR *,DWORD *,DWORD *,BYTE *,DWORD *);
extern LONG RegSetValueExW(HKEY,const WCHAR *,DWORD,DWORD,const BYTE *,DWORD);
extern LONG RegDeleteKeyW(HKEY,const WCHAR *);
extern LONG RegDeleteValueW(HKEY,const WCHAR *);
extern LONG RegQueryInfoKeyW(HKEY,WCHAR *,DWORD *,DWORD *,DWORD *,DWORD *,DWORD *,DWORD *,DWORD *,DWORD *,DWORD *,FILETIME *);
extern LONG RegFlushKey(HKEY);
/* GUI API */
extern HINSTANCE GetModuleHandleW(const WCHAR *);
extern unsigned short RegisterClassW(const WNDCLASSW *);
extern HWND CreateWindowExW(DWORD,const WCHAR *,const WCHAR *,DWORD,int,int,int,int,HWND,HANDLE,HINSTANCE,void *);
extern LRESULT DefWindowProcW(HWND,UINT,WPARAM,LPARAM);
extern BOOL ShowWindow(HWND,int);
extern BOOL UpdateWindow(HWND);
extern BOOL SetForegroundWindow(HWND);
extern HWND SetFocus(HWND);
extern BOOL GetMessageW(MSG *,HWND,UINT,UINT);
extern BOOL TranslateMessage(const MSG *);
extern LRESULT DispatchMessageW(const MSG *);
extern void PostQuitMessage(int);
extern BOOL DestroyWindow(HWND);
extern int GetSystemMetrics(int);
extern BOOL InvalidateRect(HWND,const RECT *,BOOL);
extern HDC BeginPaint(HWND,PAINTSTRUCT *);
extern BOOL EndPaint(HWND,const PAINTSTRUCT *);
extern BOOL GetClientRect(HWND,RECT *);
extern int SetBkMode(HDC,int);
extern COLORREF SetTextColor(HDC,COLORREF);
extern int FillRect(HDC,const RECT *,HBRUSH);
extern HBRUSH CreateSolidBrush(COLORREF);
extern BOOL DeleteObject(HANDLE);
extern int DrawTextW(HDC,const WCHAR *,int,RECT *,UINT);
extern HANDLE SelectObject(HDC,HANDLE);
extern HANDLE GetStockObject(int);
extern void ExitThread(DWORD);
/* CE API definitions: https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms892378(v=msdn.10)
   MSG: https://learn.microsoft.com/sv-se/previous-versions/windows/embedded/ms931459(v=msdn.10) */
typedef char abi_find_data_size[(sizeof(CE_FIND_DATA)==560)?1:-1];
typedef char abi_msg_size[(sizeof(MSG)==28)?1:-1];
typedef char abi_wndclass_size[(sizeof(WNDCLASSW)==40)?1:-1];
typedef char abi_paint_size[(sizeof(PAINTSTRUCT)==64)?1:-1];
#endif
