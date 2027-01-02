#include "plugin_log.h"
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#define COBJMACROS
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdbool.h>
#include <wchar.h>
static wchar_t path[PLUGIN_PATH_SIZE];
wchar_t *plugin_log_path(void) { return path; }

// All log writes occur under lock.
void log_line(const char *format, ...)
{
    if (!path[0])
        return;
    SYSTEMTIME time;
    GetLocalTime(&time);
    char line[2048];
    int n = snprintf(line,sizeof(line),"[%04u-%02u-%02u %02u:%02u:%02u.%03u] ",
        time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds);
    if(n<0 || n>=(int)sizeof(line)-1) return;
    va_list args;
    va_start(args,format);
    int len=vsnprintf(line+n,sizeof(line)-n,format,args);
    va_end(args);
    if(len<0) return;
    n += len < (int)sizeof(line)-n ? len : (int)sizeof(line)-n-1;
    line[n++]='\n';
    static SRWLOCK log_lock=SRWLOCK_INIT;
    AcquireSRWLockExclusive(&log_lock);
    bool ok=false;
    for(unsigned attempt=0;attempt<2;attempt++) {
        HANDLE f=CreateFileW(path,FILE_APPEND_DATA|FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
        if(f==INVALID_HANDLE_VALUE) break;
        LARGE_INTEGER size;
        if(!GetFileSizeEx(f,&size)){CloseHandle(f);break;}
        if(size.QuadPart+n<=512*1024) {
            DWORD wrote=0;
            ok=WriteFile(f,line,(DWORD)n,&wrote,NULL) && wrote==(DWORD)n;
            CloseHandle(f);
            break;
        }
        CloseHandle(f);
        wchar_t old[PLUGIN_PATH_SIZE+8];
        if(attempt || swprintf(old,PLUGIN_PATH_SIZE+8,L"%ls.1",path)<0 ||
           !MoveFileExW(path,old,MOVEFILE_REPLACE_EXISTING)) break;
    }
    ReleaseSRWLockExclusive(&log_lock);
    if(!ok) OutputDebugStringA("Flatline: log write or rotation failed\n");
}
