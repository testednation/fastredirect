/*
 * Everything SDK header — VoidTools Everything 1.4/1.5
 *
 * This header declares the Everything IPC/SDK function signatures used by
 * voidsearch. At runtime the functions are resolved via GetProcAddress from
 * Everything64.dll (or Everything32.dll on 32-bit), so this header is used
 * only to give the compiler type information — the import library is NOT
 * linked at build time.
 *
 * Full API reference: https://www.voidtools.com/support/everything/sdk/
 */

#ifndef EVERYTHING_H
#define EVERYTHING_H

#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- search flags ---- */
#define EVERYTHING_SORT_NAME_ASCENDING              1
#define EVERYTHING_SORT_NAME_DESCENDING             2
#define EVERYTHING_SORT_PATH_ASCENDING              3
#define EVERYTHING_SORT_PATH_DESCENDING             4
#define EVERYTHING_SORT_SIZE_ASCENDING              5
#define EVERYTHING_SORT_SIZE_DESCENDING             6
#define EVERYTHING_SORT_DATE_MODIFIED_ASCENDING     13
#define EVERYTHING_SORT_DATE_MODIFIED_DESCENDING    14

#define EVERYTHING_REQUEST_FILE_NAME                0x00000001
#define EVERYTHING_REQUEST_PATH                     0x00000002
#define EVERYTHING_REQUEST_FULL_PATH_AND_FILE_NAME  0x00000004
#define EVERYTHING_REQUEST_EXTENSION                0x00000008
#define EVERYTHING_REQUEST_SIZE                     0x00000010
#define EVERYTHING_REQUEST_DATE_MODIFIED            0x00000040
#define EVERYTHING_REQUEST_DATE_CREATED             0x00000080
#define EVERYTHING_REQUEST_ATTRIBUTES               0x00000100
#define EVERYTHING_REQUEST_FILE_LIST_FILE_NAME      0x00000200
#define EVERYTHING_REQUEST_RUN_COUNT                0x00000400
#define EVERYTHING_REQUEST_DATE_RUN                 0x00000800

/* ---- error codes ---- */
#define EVERYTHING_OK                               0
#define EVERYTHING_ERROR_MEMORY                     1
#define EVERYTHING_ERROR_IPC                        2
#define EVERYTHING_ERROR_REGISTERCLASSEX           3
#define EVERYTHING_ERROR_CREATEWINDOW               4
#define EVERYTHING_ERROR_CREATETHREAD               5
#define EVERYTHING_ERROR_INVALIDINDEX               6
#define EVERYTHING_ERROR_INVALIDCALL                7
#define EVERYTHING_ERROR_INVALIDREQUEST             8
#define EVERYTHING_ERROR_INVALIDPARAMETER           9

/* ---- function pointer typedefs ---- */
typedef void  (WINAPI *PFN_Everything_SetSearchW)(LPCWSTR lpSearchString);
typedef void  (WINAPI *PFN_Everything_SetMatchPath)(BOOL bEnable);
typedef void  (WINAPI *PFN_Everything_SetMatchCase)(BOOL bEnable);
typedef void  (WINAPI *PFN_Everything_SetMatchWholeWord)(BOOL bEnable);
typedef void  (WINAPI *PFN_Everything_SetRegex)(BOOL bEnable);
typedef void  (WINAPI *PFN_Everything_SetMax)(DWORD dwMax);
typedef void  (WINAPI *PFN_Everything_SetOffset)(DWORD dwOffset);
typedef void  (WINAPI *PFN_Everything_SetSort)(DWORD dwSort);
typedef void  (WINAPI *PFN_Everything_SetRequestFlags)(DWORD dwRequestFlags);
typedef BOOL  (WINAPI *PFN_Everything_QueryW)(BOOL bWait);
typedef DWORD (WINAPI *PFN_Everything_GetNumResults)(void);
typedef DWORD (WINAPI *PFN_Everything_GetTotResults)(void);
typedef LPCWSTR(WINAPI *PFN_Everything_GetResultFileNameW)(DWORD nIndex);
typedef LPCWSTR(WINAPI *PFN_Everything_GetResultPathW)(DWORD nIndex);
typedef BOOL  (WINAPI *PFN_Everything_GetResultFullPathNameW)(DWORD nIndex, LPWSTR buf, DWORD bufsize);
typedef BOOL  (WINAPI *PFN_Everything_GetResultSize)(DWORD nIndex, LARGE_INTEGER *lpSize);
typedef BOOL  (WINAPI *PFN_Everything_GetResultDateModified)(DWORD nIndex, FILETIME *lpDateModified);
typedef DWORD (WINAPI *PFN_Everything_GetResultAttributes)(DWORD nIndex);
typedef DWORD (WINAPI *PFN_Everything_GetLastError)(void);
typedef void  (WINAPI *PFN_Everything_Reset)(void);
typedef void  (WINAPI *PFN_Everything_CleanUp)(void);

/* ---- runtime-loaded function pointer table ---- */
typedef struct _EVERYTHING_PROCS {
    PFN_Everything_SetSearchW           SetSearchW;
    PFN_Everything_SetMatchPath         SetMatchPath;
    PFN_Everything_SetMatchCase         SetMatchCase;
    PFN_Everything_SetMatchWholeWord    SetMatchWholeWord;
    PFN_Everything_SetRegex             SetRegex;
    PFN_Everything_SetMax               SetMax;
    PFN_Everything_SetOffset            SetOffset;
    PFN_Everything_SetSort              SetSort;
    PFN_Everything_SetRequestFlags      SetRequestFlags;
    PFN_Everything_QueryW               QueryW;
    PFN_Everything_GetNumResults        GetNumResults;
    PFN_Everything_GetTotResults        GetTotResults;
    PFN_Everything_GetResultFileNameW   GetResultFileNameW;
    PFN_Everything_GetResultPathW       GetResultPathW;
    PFN_Everything_GetResultFullPathNameW GetResultFullPathNameW;
    PFN_Everything_GetResultSize        GetResultSize;
    PFN_Everything_GetResultDateModified GetResultDateModified;
    PFN_Everything_GetResultAttributes  GetResultAttributes;   /* optional */
    PFN_Everything_GetLastError         GetLastError;
    PFN_Everything_Reset                Reset;
    PFN_Everything_CleanUp              CleanUp;
} EVERYTHING_PROCS;

#ifdef __cplusplus
}
#endif

#endif /* EVERYTHING_H */
