#ifndef CE_ABI_H
#define CE_ABI_H
/* CE 5.0, 32-bit ARM. No desktop Windows SDK types are used. */
typedef unsigned long DWORD;
typedef unsigned int UINT;
typedef int BOOL;
typedef long LONG;
typedef unsigned short WCHAR;
typedef void *HANDLE;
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
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define DT_LEFT 0
#define DT_SINGLELINE 0x20
#define DT_END_ELLIPSIS 0x8000
#define TRANSPARENT 1
#define DEFAULT_GUI_FONT 17
#define RGB(r,g,b) ((COLORREF)((r)|((g)<<8)|((b)<<16)))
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
extern HANDLE FindFirstFileW(const WCHAR *,CE_FIND_DATA *);
extern BOOL FindNextFileW(HANDLE,CE_FIND_DATA *);
extern BOOL FindClose(HANDLE);
extern DWORD GetLastError(void);
extern void SetLastError(DWORD);
extern BOOL CreateProcessW(const WCHAR *,WCHAR *,void *,void *,BOOL,DWORD,void *,const WCHAR *,void *,PROCESS_INFORMATION *);
extern BOOL CloseHandle(HANDLE);
extern DWORD GetFileAttributesW(const WCHAR *);
extern BOOL CopyFileW(const WCHAR *,const WCHAR *,BOOL);
extern BOOL MoveFileW(const WCHAR *,const WCHAR *);
extern BOOL DeleteFileW(const WCHAR *);
extern BOOL RemoveDirectoryW(const WCHAR *);
extern HANDLE CreateFileW(const WCHAR *,DWORD,DWORD,void *,DWORD,DWORD,HANDLE);
extern BOOL WriteFile(HANDLE,const void *,DWORD,DWORD *,void *);
extern BOOL ReadFile(HANDLE,void *,DWORD,DWORD *,void *);
extern DWORD GetFileSize(HANDLE,DWORD *);
extern DWORD SetFilePointer(HANDLE,LONG,LONG *,DWORD);
extern LONG RegOpenKeyExW(HANDLE,const WCHAR *,DWORD,DWORD,HANDLE *);
extern LONG RegQueryValueExW(HANDLE,const WCHAR *,DWORD *,DWORD *,unsigned char *,DWORD *);
extern LONG RegCloseKey(HANDLE);
extern BOOL FlushFileBuffers(HANDLE);
extern void ExitThread(DWORD);
/* CE API definitions: https://learn.microsoft.com/en-us/previous-versions/windows/embedded/ms892378(v=msdn.10)
   MSG: https://learn.microsoft.com/sv-se/previous-versions/windows/embedded/ms931459(v=msdn.10) */
typedef char abi_find_data_size[(sizeof(CE_FIND_DATA)==560)?1:-1];
typedef char abi_msg_size[(sizeof(MSG)==28)?1:-1];
typedef char abi_wndclass_size[(sizeof(WNDCLASSW)==40)?1:-1];
typedef char abi_paint_size[(sizeof(PAINTSTRUCT)==64)?1:-1];
extern HANDLE LoadLibraryW(const WCHAR *);
extern BOOL FreeLibrary(HANDLE);
extern void *GetProcAddressW(HANDLE,const WCHAR *);
extern HANDLE CreateEventW(void *,BOOL,BOOL,const WCHAR *);
extern BOOL EventModify(HANDLE,DWORD);
extern DWORD WaitForSingleObject(HANDLE,DWORD);
extern HANDLE CreateThread(void *,DWORD,DWORD (*)(void *),void *,DWORD,DWORD *);
extern HWND FindWindowW(const WCHAR *,const WCHAR *);
extern BOOL PostMessageW(HWND,UINT,WPARAM,LPARAM);
extern BOOL CreateDirectoryW(const WCHAR *,void *);
extern DWORD GetTickCount(void);
extern HANDLE CreateMutexW(void *,BOOL,const WCHAR *);
extern BOOL ReleaseMutex(HANDLE);
#define WM_APP 0x8000
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define INFINITE 0xffffffffUL
#endif
