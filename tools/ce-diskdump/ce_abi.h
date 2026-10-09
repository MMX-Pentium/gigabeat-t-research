#ifndef CE_ABI_H
#define CE_ABI_H
/* Minimal CE 5.0 ARM ABI for DiskDump: filesystem-only, no GUI. */
typedef unsigned long DWORD;
typedef int BOOL;
typedef unsigned short WCHAR;
typedef void *HANDLE;
typedef struct { DWORD lo, hi; } FILETIME;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwOID; WCHAR cFileName[260]; } CE_FIND_DATA;
#define NULL ((void *)0)
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define FILE_ATTRIBUTE_DIRECTORY 0x10
extern HANDLE FindFirstFileW(const WCHAR *, CE_FIND_DATA *);
extern BOOL FindNextFileW(HANDLE, CE_FIND_DATA *);
extern BOOL FindClose(HANDLE);
extern DWORD GetLastError(void);
extern DWORD GetFileAttributesW(const WCHAR *);
extern BOOL CopyFileW(const WCHAR *, const WCHAR *, BOOL);
extern BOOL CreateDirectoryW(const WCHAR *);
extern HANDLE CreateFileW(const WCHAR *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
extern BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
extern BOOL FlushFileBuffers(HANDLE);
extern BOOL CloseHandle(HANDLE);
extern BOOL DeleteFileW(const WCHAR *);
extern BOOL MoveFileW(const WCHAR *, const WCHAR *);
extern void ExitThread(DWORD);
typedef char abi_find_data_size[(sizeof(CE_FIND_DATA) == 560) ? 1 : -1];
#endif
