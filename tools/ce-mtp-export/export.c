/* Snapshot-only native PMC MTP exporter. Source files never become MTP URLs. */
#include "ce_abi.h"
typedef LONG HRESULT;
typedef HRESULT (*CREATE_LIB)(void **);
typedef HRESULT (*FIND_ITEM)(void *,DWORD,DWORD,const void *,DWORD,DWORD *);
typedef HRESULT (*ADJUST_ITEM)(void *,DWORD,const void *);
typedef HRESULT (*CO_INIT)(void *,DWORD);
typedef void (*CO_DONE)(void);
typedef BOOL (*FREE_SPACE)(const WCHAR *,void *,void *,void *);
typedef struct {DWORD lo,hi;} U64;
typedef struct {DWORD a;unsigned short b,c;unsigned char d[8];} IID;
static const IID libraryIID={0x9cc61fee,0x5285,0x45de,{0xa3,0xea,0xbf,0x3c,0xa8,0x88,0xfe,0x8b}};
static HWND window;static HANDLE worker,stopEvent,alive,started;static HBRUSH brush;
static CREATE_LIB createLib;static FIND_ITEM findItem;static ADJUST_ITEM adjustItem;
static CO_INIT coInit;static CO_DONE coDone;static FREE_SPACE freeSpace;
static HANDLE helper,ole;static void *lib,*nativeLib;static WCHAR snapshot[260];
static volatile DWORD mode,running,completed,copied,skipped,failed,lastError,stage,bytesCopied;
static DWORD selected;static int stopping;static BOOL budgetStop;
static const WCHAR * volatile lastApi=L"Not started";
static WCHAR resolveLabel[160];
static const WCHAR * volatile failureApi;static DWORD currentItem;static volatile DWORD failureItem,failureError;
static const WCHAR cls[]=L"GigabeatMtpExport";
static unsigned len(const WCHAR *s){unsigned n=0;while(s[n])++n;return n;}
static void copy(WCHAR *d,const WCHAR *s,unsigned cap){unsigned i=0;while(s[i]&&i+1<cap){d[i]=s[i];++i;}d[i]=0;}
static void append(WCHAR *d,const WCHAR *s,unsigned cap){unsigned n=len(d);if(n<cap)copy(d+n,s,cap-n);}
static int equal(const WCHAR *a,const WCHAR *b){while(*a&&*a==*b){++a;++b;}return *a==*b;}
static BOOL exportPrefix(const WCHAR *s){static const WCHAR p[]=L"mtpexport-";unsigned i;for(i=0;p[i];++i){WCHAR c=s[i];if(c>='A'&&c<='Z')c+=32;if(c!=p[i])return 0;}return 1;}
static BOOL join(WCHAR *d,const WCHAR *a,const WCHAR *b){if(len(a)+len(b)+2>260)return 0;copy(d,a,260);append(d,L"\\",260);append(d,b,260);return 1;}
static void decimal(WCHAR *d,DWORD v){WCHAR t[12];unsigned n=0,i=0;do{t[n++]=(WCHAR)('0'+v%10);v/=10;}while(v);while(n)d[i++]=t[--n];d[i]=0;}
static void hex(WCHAR *d,DWORD v){static const WCHAR h[]=L"0123456789ABCDEF";unsigned i;d[0]='0';d[1]='x';for(i=0;i<8;++i)d[i+2]=h[(v>>(28-i*4))&15];d[10]=0;}
static void update(void){PostMessageW(window,WM_APP,0,0);}
static BOOL cancelled(void){DWORD r=WaitForSingleObject(stopEvent,0);if(r==WAIT_TIMEOUT)return 0;if(r!=WAIT_OBJECT_0)lastError=GetLastError();return 1;}
static void fail(DWORD e){++failed;lastError=e;if(!failureApi){failureError=e;failureItem=currentItem;failureApi=lastApi;}update();}
static HRESULT setProperty(DWORD id,DWORD prop,const void *value,DWORD size){return ((HRESULT(*)(void *,DWORD,DWORD,const void *,DWORD))(*(void ***)lib)[0x38/4])(lib,id,prop,value,size);}
static HRESULT relate(DWORD id,DWORD parent){return ((HRESULT(*)(void *,DWORD,DWORD,DWORD))(*(void ***)lib)[0x4c/4])(lib,id,4,parent);}
/* Return success only for newly created records. Existing records are untouched. */
static BOOL registerItem(DWORD type,const WCHAR *path,const WCHAR *name,DWORD parent,DWORD *id){
    HRESULT h;DWORD options[9]={0};
    *id=0;currentItem=0;lastApi=L"DB FindOrCreateItem";
    h=findItem(nativeLib,type,1,path,(len(path)+1)*2,id);currentItem=*id;
    if(h==0){lastApi=L"DB existing item; skipped";lastError=183;++skipped;return 0;}if(h<0){fail((DWORD)h);return 0;}
    lastApi=L"DB SetProperty name (2)";h=setProperty(*id,2,name,(len(name)+1)*2);if(h<0){fail((DWORD)h);return 0;}
    lastApi=L"DB SetProperty title (25)";h=setProperty(*id,0x19,name,(len(name)+1)*2);if(h<0){fail((DWORD)h);return 0;}
    if(parent){lastApi=parent==0xffffffffUL?L"DB Relate root (0)":L"DB Relate child";h=relate(*id,parent==0xffffffffUL?0:parent);if(h<0){fail((DWORD)h);return 0;}}
    /* ROM contract: bit0x20 / WORD at +0x18 = ObjectInfo protection status. */
    options[0]=0x20;options[6]=1;
    /* Native root filter uses parent0; explicit OI parent sentinel normalizes to0. */
    if(parent==0xffffffffUL){options[0]|=1;options[1]=0xffffffffUL;}
    lastApi=parent==0xffffffffUL?L"DB Adjust root":L"DB Adjust child";h=adjustItem(nativeLib,*id,options);if(h<0){fail((DWORD)h);return 0;}
    return 1;
}
static BOOL enough(DWORD size){U64 avail={0},total={0},unused={0};
    if(bytesCopied>0x20000000UL||size>0x20000000UL-bytesCopied){budgetStop=1;++skipped;lastError=223;return 0;}
    lastApi=L"GetDiskFreeSpaceExW";if(!freeSpace(L"\\Hard Disk2",&avail,&total,&unused)){fail(GetLastError());return 0;}
    if(!avail.hi&&(avail.lo<0x01000000UL||size>avail.lo-0x01000000UL)){budgetStop=1;++skipped;lastError=112;return 0;}return 1;
}
static void exportFile(const WCHAR *src,const WCHAR *dst,const WCHAR *name,DWORD parent,DWORD high,DWORD low){DWORD id;
    currentItem=parent;
    if(budgetStop||cancelled())return;if(high||!enough(low)){if(high)++skipped;update();return;}
    /* Reserve the whole attempt: a failed CopyFile may leave partial output. */
    bytesCopied+=low;
    currentItem=parent;lastApi=L"CopyFileW";if(!CopyFileW(src,dst,1)){fail(GetLastError());return;}
    if(registerItem(0x0b,dst,name,parent,&id))++copied;update();
}
static BOOL nextFile(HANDLE f,CE_FIND_DATA *fd,DWORD *error){BOOL ok=FindNextFileW(f,fd);if(!ok)*error=GetLastError();return ok;}
static void walk(const WCHAR *src,const WCHAR *dst,DWORD parent,unsigned depth){
    WCHAR pattern[260],from[260],to[260];CE_FIND_DATA fd;HANDLE f;DWORD id,endError=18;
    if(budgetStop||depth>=32||cancelled()){++skipped;return;}if(!join(pattern,src,L"*")){++skipped;return;}
    currentItem=parent;lastApi=L"FindFirstFileW tree";f=FindFirstFileW(pattern,&fd);if(f==INVALID_HANDLE_VALUE){fail(GetLastError());return;}
    do{if(budgetStop||cancelled())break;if(equal(fd.cFileName,L".")||equal(fd.cFileName,L".."))continue;
        if(!join(from,src,fd.cFileName)||!join(to,dst,fd.cFileName)){++skipped;continue;}
        /* All snapshot trees are excluded: prevents copying our own growing output. */
        if(equal(src,L"\\Hard Disk2")&&exportPrefix(fd.cFileName)){++skipped;continue;}
        if(fd.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){currentItem=parent;lastApi=L"CreateDirectoryW child";if(!CreateDirectoryW(to,NULL)){fail(GetLastError());continue;}
            if(registerItem(8,to,fd.cFileName,parent,&id))walk(from,to,id,depth+1);
        }else exportFile(from,to,fd.cFileName,parent,fd.nFileSizeHigh,fd.nFileSizeLow);
    }while(nextFile(f,&fd,&endError));
    if(!budgetStop&&!cancelled()&&endError!=18){lastApi=L"FindNextFileW";fail(endError);}FindClose(f);
}
static void exportRoot(const WCHAR *root,const WCHAR *name,DWORD parent,BOOL nkOnly){WCHAR dst[260],path[260];DWORD id;CE_FIND_DATA fd;HANDLE f;
    if(budgetStop||cancelled())return;
    currentItem=parent;lastApi=L"CreateDirectoryW volume";if(!join(dst,snapshot,name)){fail(206);return;}if(!CreateDirectoryW(dst,NULL)){fail(GetLastError());return;}
    if(!registerItem(8,dst,name,parent,&id))return;
    if(!nkOnly){walk(root,dst,id,0);return;}
    currentItem=id;lastApi=L"FindFirstFileW nk.bin";if(!join(path,root,L"nk.bin")){fail(206);return;}f=FindFirstFileW(path,&fd);if(f==INVALID_HANDLE_VALUE){fail(GetLastError());return;}FindClose(f);
    if(fd.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){fail(267);return;}if(!join(dst,dst,L"nk.bin")){fail(206);return;}
    exportFile(path,dst,L"nk.bin",id,fd.nFileSizeHigh,fd.nFileSizeLow);
}
static void *resolve(HANDLE module,const WCHAR *name){void *p;copy(resolveLabel,L"Find: ",160);append(resolveLabel,name,160);lastApi=resolveLabel;p=GetProcAddressW(module,name);if(!p){lastError=GetLastError();if(!lastError)lastError=127;}return p;}
static DWORD run(void *ignored){HRESULT hr;void *base=NULL,*checked=NULL;DWORD rootId;WCHAR suffix[12],name[64];BOOL com=0;unsigned attempt;(void)ignored;
    stage=1;lastApi=L"Load ole32.dll";update();ole=LoadLibraryW(L"\\Windows\\ole32.dll");if(!ole){lastError=GetLastError();goto done;}
    coInit=(CO_INIT)resolve(ole,L"CoInitializeEx");if(!coInit)goto done;
    coDone=(CO_DONE)resolve(ole,L"CoUninitialize");if(!coDone)goto done;
    lastApi=L"Call: CoInitializeEx";hr=coInit(NULL,0);if(hr<0){lastError=(DWORD)hr;goto done;}com=1;
    lastApi=L"Load mlHelper.dll";helper=LoadLibraryW(L"\\Windows\\mlHelper.dll");if(!helper){lastError=GetLastError();goto done;}
    createLib=(CREATE_LIB)resolve(helper,L"PmcCreateMediaLibrary");if(!createLib)goto done;
    findItem=(FIND_ITEM)resolve(helper,L"FindOrCreateItem");if(!findItem)goto done;
    adjustItem=(ADJUST_ITEM)resolve(helper,L"AdjustItemForMtp");if(!adjustItem)goto done;
    freeSpace=(FREE_SPACE)resolve(GetModuleHandleW(L"coredll.dll"),L"GetDiskFreeSpaceExW");if(!freeSpace)goto done;
    stage=2;lastApi=L"PmcCreateMediaLibrary";update();hr=createLib(&base);if(hr<0||!base){lastError=hr<0?(DWORD)hr:0x80004003UL;goto done;}
    lastApi=L"QueryInterface known library IID";
    hr=((HRESULT(*)(void *,const IID *,void **))(*(void ***)base)[0])(base,&libraryIID,&checked);
    if(hr<0||!checked){lastError=hr<0?(DWORD)hr:0x80004002UL;goto done;}lib=checked;nativeLib=base;base=NULL;
    stage=3;lastApi=L"Create snapshot directory";update();for(attempt=0;attempt<100;++attempt){decimal(suffix,GetTickCount()+attempt);copy(name,L"MtpExport-",64);append(name,suffix,64);if(!join(snapshot,L"\\Hard Disk2",name)){lastError=206;goto done;}
        if(CreateDirectoryW(snapshot,NULL))break;if(GetLastError()!=183){lastError=GetLastError();goto done;}}
    if(attempt==100){lastError=183;goto done;}
    if(!registerItem(8,snapshot,name,0xffffffffUL,&rootId))goto done;
    stage=4;lastApi=L"Copy / register snapshot files";update();if(mode==0)exportRoot(L"\\Hard Disk",L"Hard Disk",rootId,1);
    else{if(mode==1||mode==3)exportRoot(L"\\Hard Disk",L"Hard Disk",rootId,0);if(mode==2||mode==3)exportRoot(L"\\Hard Disk2",L"Hard Disk2",rootId,0);}
    if(cancelled()||!copied)goto done;
    /* Global startup event only after checked DB and registered snapshot tree. */
    stage=5;lastApi=L"Signal PMC/Started";started=CreateEventW(NULL,1,0,L"PMC/Started");if(!started){lastError=GetLastError();goto done;}
    if(!EventModify(started,3)){lastError=GetLastError();goto done;}completed=1;
done:
    if(base)((DWORD(*)(void *))(*(void ***)base)[2])(base);
    if(lib){((DWORD(*)(void *))(*(void ***)lib)[2])(lib);lib=NULL;}
    if(nativeLib){((DWORD(*)(void *))(*(void ***)nativeLib)[2])(nativeLib);nativeLib=NULL;}
    if(helper){FreeLibrary(helper);helper=NULL;}if(com)coDone();if(ole){FreeLibrary(ole);ole=NULL;}
    running=0;PostMessageW(window,WM_APP+1,0,0);return 0;
}
static void text(HDC dc,int y,const WCHAR *s,int w){RECT r={4,y,w-4,y+20};DrawTextW(dc,s,-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS);}
static void line(HDC dc,int y,const WCHAR *s,DWORD value,int w){WCHAR b[100],n[12];copy(b,s,100);decimal(n,value);append(b,n,100);text(dc,y,b,w);}
static void paint(HWND hwnd){PAINTSTRUCT ps;RECT r;WCHAR e[40],n[12];HDC dc=BeginPaint(hwnd,&ps);HANDLE old;GetClientRect(hwnd,&r);FillRect(dc,&r,brush);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(240,240,255));old=SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));
    text(dc,2,L"MtpExport - snapshot copies",r.right);text(dc,24,stopping?L"Stopping; wait for file/API call":running?L"Exporting...":completed?L"PMC/Started signaled (candidate)":stage?L"Ended; inspect error / partial files":L"Up/Down selects; OK starts",r.right);
    text(dc,46,selected==0?L"> nk.bin only (default)":selected==1?L"> Hard Disk tree":selected==2?L"> Hard Disk2 tree":L"> Both trees",r.right);
    line(dc,68,L"Stage: ",stage,r.right);line(dc,90,L"Files copied/published: ",copied,r.right);line(dc,112,L"Skipped: ",skipped,r.right);line(dc,134,L"Failures: ",failed,r.right);hex(n,failureApi?failureError:lastError);copy(e,L"Error: ",40);append(e,n,40);text(dc,156,e,r.right);
    text(dc,178,failureApi?failureApi:lastApi,r.right);text(dc,200,L"Back: hide / keep alive",r.right);text(dc,222,L"Play: stop / exit",r.right);text(dc,244,L"512 MiB cap; reserve 16 MiB",r.right);
    if(failureApi)line(dc,266,L"Failed item ID: ",failureItem,r.right);
    if(old)SelectObject(dc,old);EndPaint(hwnd,&ps);
}
static void show(void){ShowWindow(window,5);SetForegroundWindow(window);SetFocus(window);InvalidateRect(window,NULL,0);}
static void stop(void){stopping=1;if(worker&&running){EventModify(stopEvent,3);update();}else DestroyWindow(window);}
static void key(DWORD k){HWND filer;if(k==VK_PLAY||k==VK_MEDIA_PLAY_PAUSE||k==0x73){stop();return;}if(k==VK_BACK||k==VK_ESCAPE){ShowWindow(window,0);filer=FindWindowW(L"GigabeatKeyFiler",NULL);if(filer){SetForegroundWindow(filer);SetFocus(filer);}return;}
    if(!stage&&!running){if(k==VK_UP)selected=(selected+3)%4;if(k==VK_DOWN)selected=(selected+1)%4;if(k==VK_RETURN){mode=selected;running=1;worker=CreateThread(NULL,0,run,NULL,0,NULL);if(!worker){running=0;stage=1;lastError=GetLastError();}}}InvalidateRect(window,NULL,0);
}
static LRESULT procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){switch(msg){case WM_PAINT:paint(hwnd);return 0;case WM_KEYDOWN:case WM_SYSKEYDOWN:key(wp);return 0;case WM_HOTKEY:key(((DWORD)lp>>16)&0xffff);return 0;case WM_APP:InvalidateRect(hwnd,NULL,0);return 0;case WM_APP+1:if(stopping)DestroyWindow(hwnd);else InvalidateRect(hwnd,NULL,0);return 0;case WM_APP+2:show();return 0;case WM_CLOSE:stop();return 0;case WM_DESTROY:PostQuitMessage(0);return 0;}return DefWindowProcW(hwnd,msg,wp,lp);}
void entry(void){WNDCLASSW wc={0};MSG msg;DWORD e;int result;HWND existing;
    alive=CreateEventW(NULL,0,0,L"Gigabeat/MtpExport/Alive");e=GetLastError();if(!alive)ExitThread(e);if(e==183){existing=FindWindowW(cls,NULL);if(existing)PostMessageW(existing,WM_APP+2,0,0);CloseHandle(alive);ExitThread(0);}
    stopEvent=CreateEventW(NULL,1,0,NULL);if(!stopEvent){e=GetLastError();CloseHandle(alive);ExitThread(e);}brush=CreateSolidBrush(RGB(18,24,32));wc.lpfnWndProc=procedure;wc.hInstance=GetModuleHandleW(NULL);wc.lpszClassName=cls;
    if(!RegisterClassW(&wc))ExitThread(GetLastError());window=CreateWindowExW(0,cls,L"MtpExport",0x90000000UL,0,0,GetSystemMetrics(0),GetSystemMetrics(1),NULL,NULL,wc.hInstance,NULL);if(!window)ExitThread(GetLastError());show();UpdateWindow(window);
    while((result=GetMessageW(&msg,NULL,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}if(worker){EventModify(stopEvent,3);WaitForSingleObject(worker,INFINITE);CloseHandle(worker);}if(started)CloseHandle(started);CloseHandle(stopEvent);CloseHandle(alive);DeleteObject(brush);ExitThread(result<0?GetLastError():0);
}
