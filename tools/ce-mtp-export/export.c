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
typedef BOOL (*ENUM_VOLUMES)(void *,WCHAR *,DWORD);
static ENUM_VOLUMES enumVolumes;
static WCHAR databasePath[260],backupPath[260];
static unsigned char backupBuffer[4096],verifyBuffer[4096];
static volatile DWORD backupVerified,recoveryState,recoveryError;
static BOOL databaseOpened,databaseFailed;
static HANDLE databaseMutex;static BOOL databaseMutexOwned;
static BOOL engineBootstrapTried;
static void *resolve(HANDLE,const WCHAR *);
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
    if(databaseFailed)return 0;
    *id=0;currentItem=0;lastApi=L"DB FindOrCreateItem";
    h=findItem(nativeLib,type,1,path,(len(path)+1)*2,id);currentItem=*id;
    if(h==0){lastApi=L"DB existing item; skipped";lastError=183;++skipped;return 0;}if(h<0){databaseFailed=1;fail((DWORD)h);return 0;}
    lastApi=L"DB SetProperty name (2)";h=setProperty(*id,2,name,(len(name)+1)*2);if(h<0){databaseFailed=1;fail((DWORD)h);return 0;}
    lastApi=L"DB SetProperty title (25)";h=setProperty(*id,0x19,name,(len(name)+1)*2);if(h<0){databaseFailed=1;fail((DWORD)h);return 0;}
    if(parent){lastApi=parent==0xffffffffUL?L"DB Relate root (0)":L"DB Relate child";h=relate(*id,parent==0xffffffffUL?0:parent);if(h<0){databaseFailed=1;fail((DWORD)h);return 0;}}
    /* ROM contract: bit0x20 / WORD at +0x18 = ObjectInfo protection status. */
    options[0]=0x20;options[6]=1;
    /* Native root filter uses parent0; explicit OI parent sentinel normalizes to0. */
    if(parent==0xffffffffUL){options[0]|=1;options[1]=0xffffffffUL;}
    lastApi=parent==0xffffffffUL?L"DB Adjust root":L"DB Adjust child";h=adjustItem(nativeLib,*id,options);if(h<0){databaseFailed=1;fail((DWORD)h);return 0;}
    return 1;
}
static BOOL enough(DWORD size){U64 avail={0},total={0},unused={0};
    if(bytesCopied>0x20000000UL||size>0x20000000UL-bytesCopied){budgetStop=1;++skipped;lastError=223;return 0;}
    lastApi=L"GetDiskFreeSpaceExW";if(!freeSpace(L"\\Hard Disk2",&avail,&total,&unused)){fail(GetLastError());return 0;}
    if(!avail.hi&&(avail.lo<0x01000000UL||size>avail.lo-0x01000000UL)){budgetStop=1;++skipped;lastError=112;return 0;}return 1;
}
static BOOL equalI(const WCHAR *a,const WCHAR *b){while(*a||*b){WCHAR x=*a++,y=*b++;if(x>='A'&&x<='Z')x+=32;if(y>='A'&&y<='Z')y+=32;if(x!=y)return 0;}return 1;}
static BOOL readSetting(HANDLE root,const WCHAR *key,const WCHAR *name,WCHAR *value,DWORD cap){HANDLE h;DWORD type=0,size=cap*2,i;LONG e;
    e=RegOpenKeyExW(root,key,0,0,&h);if(e){fail((DWORD)e);return 0;}
    e=RegQueryValueExW(h,name,NULL,&type,(unsigned char *)value,&size);RegCloseKey(h);
    if(e){fail((DWORD)e);return 0;}if(type!=1||size<2||size>cap*2||(size&1)||value[size/2-1]){fail(13);return 0;}
    for(i=0;i+1<size/2;++i)if(!value[i]){fail(13);return 0;}return 1;
}
static BOOL databaseLocation(void){WCHAR classId[64],key[128],root[260];
    lastApi=L"Read MediaLibrary class";
    if(!readSetting((HANDLE)0x80000002UL,L"Software\\Microsoft\\Portable Media Center\\Plugins",L"MediaLibrary",classId,64))return 0;
    if(!equalI(classId,L"{f1061ec9-aa03-4350-b0b3-020218d700c4}")){lastApi=L"Unknown DB class; stopped";fail(50);return 0;}
    copy(key,L"CLSID\\",128);append(key,classId,128);append(key,L"\\Settings",128);lastApi=L"Read MediaRoot";
    if(!readSetting((HANDLE)0x80000000UL,key,L"MediaRoot",root,260))return 0;
    /* Restrict recovery targets to the two understood local-volume roots. */
    if(!equalI(root,L"\\Hard Disk")&&!equalI(root,L"\\Hard Disk2")){lastApi=L"Unknown MediaRoot; stopped";fail(50);return 0;}
    if(!join(databasePath,root,L"MediaLibrary.edb")){fail(206);return 0;}
    return 1;
}
/* Enum does not load the EDB engine. Only probe a known absent private path. */
static BOOL bootstrapDatabaseEngine(void){
    typedef BOOL (*MOUNT_DB)(void *,WCHAR *,void *,DWORD);
    typedef BOOL (*UNMOUNT_DB)(void *);
    MOUNT_DB mount;UNMOUNT_DB unmount;DWORD guid[4]={0xff,0,0,0},attr,e;WCHAR probe[260];HANDLE core=GetModuleHandleW(L"coredll.dll");
    engineBootstrapTried=1;
    if(!core){lastApi=L"Find coredll module";e=GetLastError();fail(e?e:6);return 0;}
    mount=(MOUNT_DB)resolve(core,L"CeMountDBVolEx");if(!mount){fail(lastError);return 0;}
    unmount=(UNMOUNT_DB)resolve(core,L"CeUnmountDBVol");if(!unmount){fail(lastError);return 0;}
    lastApi=L"Check private EDB probe";if(!join(probe,snapshot,L"__edb_probe__.edb")){fail(206);return 0;}
    SetLastError(0);attr=GetFileAttributesW(probe);e=GetLastError();
    if(attr!=0xffffffffUL){fail(183);return 0;}if(e!=2&&e!=3){fail(e?e:31);return 0;}
    /* OPEN_EXISTING=3: never use CREATE/OPEN_ALWAYS/TRUNCATE on this path. */
    lastApi=L"Load EDB (open only)";SetLastError(0);
    if(mount(guid,probe,NULL,3)){
        lastApi=L"Unexpected probe mount";
        /* The public API writes the new volume GUID to its output parameter. */
        if((guid[0]&0xff)!=0xff||(guid[0]==0xff&&!guid[1]&&!guid[2]&&!guid[3])||
           (!guid[0]&&!guid[1]&&!guid[2]&&!guid[3])||
           (guid[0]==0xffffffffUL&&guid[1]==0xffffffffUL&&guid[2]==0xffffffffUL&&guid[3]==0xffffffffUL)){fail(13);return 0;}
        SetLastError(0);if(!unmount(guid)){e=GetLastError();fail(e?e:31);return 0;}
        fail(183);return 0;
    }
    e=GetLastError();if(e!=2&&e!=3){fail(e?e:31);return 0;}
    return 1; /* Still must enumerate and prove that the target DB is unmounted. */
}
/* EDB invalid GUID is ff00... (not the all-ff CEDB sentinel). */
static BOOL databaseUnmounted(void){DWORD guid[4]={0xff,0,0,0},i,e;WCHAR path[260];lastApi=L"Check DB mounts";
    for(i=0;i<512;++i){path[0]=0;path[259]=0;
        SetLastError(0);
        if(!enumVolumes(guid,path,260)){e=GetLastError();if(e==259)return 1;
            if(e==50&&i==0&&!engineBootstrapTried){if(!bootstrapDatabaseEngine())return 0;
                guid[0]=0xff;guid[1]=guid[2]=guid[3]=0;i=0xffffffffUL;lastApi=L"Check DB mounts (retry)";continue;}
            fail(e?e:31);return 0;}
        if(path[0]!='\\'||path[259]){fail(13);return 0;}
        for(DWORD j=0;path[j];++j)if(path[j]=='/'||(path[j]=='.'&&path[j+1]=='.')||(j&&path[j]=='\\'&&path[j-1]=='\\')){fail(13);return 0;}
        if(equalI(path,databasePath)){lastApi=L"DB mounted; stopped";fail(32);return 0;}
    }fail(31);return 0;
}
/* Source stays exclusively open through copying and byte-for-byte verification. */
static BOOL backupDatabase(void){HANDLE src=INVALID_HANDLE_VALUE,dst=INVALID_HANDLE_VALUE;DWORD high=0,size,left,n,got,written,j;BOOL ok=0;WCHAR partial[260];
    lastApi=L"DB open exclusive read";src=CreateFileW(databasePath,0x80000000UL,0,NULL,3,0x80,NULL);
    if(src==INVALID_HANDLE_VALUE){fail(GetLastError());goto finish;}
    lastApi=L"DB backup size";size=GetFileSize(src,&high);if(high||!size||size>0x20000000UL){fail(223);goto finish;}
    if(!enough(size))goto finish;
    if(!join(backupPath,snapshot,L"MediaLibrary.before.edb")){fail(206);goto finish;}
    if(len(backupPath)+8>=260){fail(206);goto finish;}copy(partial,backupPath,260);append(partial,L".partial",260);
    lastApi=L"Create DB backup";dst=CreateFileW(partial,0x40000000UL,0,NULL,1,0x80,NULL);
    if(dst==INVALID_HANDLE_VALUE){fail(GetLastError());goto finish;}bytesCopied+=size;
    left=size;while(left){if(cancelled())goto finish;n=left>4096?4096:left;
        lastApi=L"Read DB backup source";if(!ReadFile(src,backupBuffer,n,&got,NULL)){fail(GetLastError());goto finish;}if(got!=n){fail(38);goto finish;}
        lastApi=L"Write DB backup";if(!WriteFile(dst,backupBuffer,n,&written,NULL)){fail(GetLastError());goto finish;}if(written!=n){fail(29);goto finish;}left-=n;
    }
    lastApi=L"Flush DB backup";if(!FlushFileBuffers(dst)){fail(GetLastError());goto finish;}
    if(!CloseHandle(dst)){dst=INVALID_HANDLE_VALUE;fail(GetLastError());goto finish;}dst=INVALID_HANDLE_VALUE;
    lastApi=L"Reopen DB backup";dst=CreateFileW(partial,0x80000000UL,0,NULL,3,0x80,NULL);if(dst==INVALID_HANDLE_VALUE){fail(GetLastError());goto finish;}
    lastApi=L"Rewind DB source";if(SetFilePointer(src,0,NULL,0)!=0){fail(31);goto finish;}
    left=size;while(left){if(cancelled())goto finish;n=left>4096?4096:left;lastApi=L"Verify DB backup bytes";
        if(!ReadFile(src,backupBuffer,n,&got,NULL)||!ReadFile(dst,verifyBuffer,n,&written,NULL)){fail(GetLastError());goto finish;}
        if(got!=n||written!=n){fail(38);goto finish;}for(j=0;j<n;++j)if(backupBuffer[j]!=verifyBuffer[j]){fail(23);goto finish;}left-=n;
    }
    lastApi=L"Verify DB backup EOF";
    if(!ReadFile(src,backupBuffer,1,&got,NULL)||!ReadFile(dst,verifyBuffer,1,&written,NULL)){fail(GetLastError());goto finish;}
    if(got||written){fail(23);goto finish;}
    if(!databaseUnmounted())goto finish;ok=1;
finish:
    if(dst!=INVALID_HANDLE_VALUE&&!CloseHandle(dst)){if(ok)fail(GetLastError());ok=0;}
    if(src!=INVALID_HANDLE_VALUE&&!CloseHandle(src)){if(ok)fail(GetLastError());ok=0;}
    if(ok){lastApi=L"Commit verified DB backup";if(!MoveFileW(partial,backupPath)){fail(GetLastError());ok=0;}}
    backupVerified=ok;update();return ok;
}
static BOOL sameFiles(const WCHAR *a,const WCHAR *b,DWORD *error){HANDLE first=INVALID_HANDLE_VALUE,second=INVALID_HANDLE_VALUE;DWORD high=0,otherHigh=0,size,other,left,n,got,read,j;BOOL ok=0;
    *error=0;first=CreateFileW(a,0x80000000UL,0,NULL,3,0x80,NULL);if(first==INVALID_HANDLE_VALUE){*error=GetLastError();goto finish;}
    second=CreateFileW(b,0x80000000UL,0,NULL,3,0x80,NULL);if(second==INVALID_HANDLE_VALUE){*error=GetLastError();goto finish;}
    size=GetFileSize(first,&high);other=GetFileSize(second,&otherHigh);
    if(high||otherHigh||size!=other||size>0x20000000UL){*error=23;goto finish;}
    left=size;while(left){n=left>4096?4096:left;
        if(!ReadFile(first,backupBuffer,n,&got,NULL)||!ReadFile(second,verifyBuffer,n,&read,NULL)){*error=GetLastError();goto finish;}
        if(got!=n||read!=n){*error=38;goto finish;}for(j=0;j<n;++j)if(backupBuffer[j]!=verifyBuffer[j]){*error=23;goto finish;}left-=n;
    }
    if(!ReadFile(first,backupBuffer,1,&got,NULL)||!ReadFile(second,verifyBuffer,1,&read,NULL)){*error=GetLastError();goto finish;}
    if(got||read){*error=23;goto finish;}ok=1;
finish:
    if(second!=INVALID_HANDLE_VALUE&&!CloseHandle(second)){*error=GetLastError();ok=0;}
    if(first!=INVALID_HANDLE_VALUE&&!CloseHandle(first)){*error=GetLastError();ok=0;}return ok;
}
static void recoverMissingDatabase(void){DWORD attr,e;
    /* Native init has returned and its own failed-init cleanup has completed. */
    recoveryState=1;lastApi=L"Check DB after init failure";
    attr=GetFileAttributesW(databasePath);if(attr!=0xffffffffUL){
        if(sameFiles(databasePath,backupPath,&e))recoveryState=2;
        else if(e==23||e==38)recoveryState=5;
        else{recoveryError=e;recoveryState=3;}return;}
    e=GetLastError();if(e!=2&&e!=3){recoveryError=e;recoveryState=3;return;}
    if(!databaseUnmounted()){recoveryError=lastError;recoveryState=3;return;}
    lastApi=L"Restore missing DB";
    {WCHAR partial[260];HANDLE h;
        if(len(databasePath)+16>=260){recoveryError=206;recoveryState=3;return;}
        copy(partial,databasePath,260);append(partial,L".restore.partial",260);
        if(!CopyFileW(backupPath,partial,1)){recoveryError=GetLastError();recoveryState=3;return;}
        h=CreateFileW(partial,0x40000000UL,0,NULL,3,0x80,NULL);if(h==INVALID_HANDLE_VALUE){recoveryError=GetLastError();recoveryState=3;return;}
        if(!FlushFileBuffers(h)){recoveryError=GetLastError();CloseHandle(h);recoveryState=3;return;}
        if(!CloseHandle(h)){recoveryError=GetLastError();recoveryState=3;return;}
        if(!sameFiles(backupPath,partial,&e)){recoveryError=e;recoveryState=3;return;}
        if(!databaseUnmounted()){recoveryError=lastError;recoveryState=3;return;}
        if(!MoveFileW(partial,databasePath)){recoveryError=GetLastError();recoveryState=3;return;}
    }
    /* Verified bytes restored; application-level EDB recovery is still unproven. */
    recoveryState=4;
}
static BOOL closeDatabase(void){HRESULT hr;if(!databaseOpened)return 1;
    lastApi=L"DB Uninitialize";hr=((HRESULT(*)(void *))(*(void ***)lib)[0x10/4])(lib);databaseOpened=0;
    if(hr!=0){fail((DWORD)hr);return 0;}return 1;
}
static void exportFile(const WCHAR *src,const WCHAR *dst,const WCHAR *name,DWORD parent,DWORD high,DWORD low){DWORD id;
    currentItem=parent;
    if(databaseFailed||budgetStop||cancelled())return;if(high||!enough(low)){if(high)++skipped;update();return;}
    /* Reserve the whole attempt: a failed CopyFile may leave partial output. */
    bytesCopied+=low;
    currentItem=parent;lastApi=L"CopyFileW";if(!CopyFileW(src,dst,1)){fail(GetLastError());return;}
    if(registerItem(0x0b,dst,name,parent,&id))++copied;update();
}
static BOOL nextFile(HANDLE f,CE_FIND_DATA *fd,DWORD *error){BOOL ok=FindNextFileW(f,fd);if(!ok)*error=GetLastError();return ok;}
static void walk(const WCHAR *src,const WCHAR *dst,DWORD parent,unsigned depth){
    WCHAR pattern[260],from[260],to[260];CE_FIND_DATA fd;HANDLE f;DWORD id,endError=18;
    if(databaseFailed||budgetStop||depth>=32||cancelled()){++skipped;return;}if(!join(pattern,src,L"*")){++skipped;return;}
    currentItem=parent;lastApi=L"FindFirstFileW tree";f=FindFirstFileW(pattern,&fd);if(f==INVALID_HANDLE_VALUE){fail(GetLastError());return;}
    do{if(databaseFailed||budgetStop||cancelled())break;if(equal(fd.cFileName,L".")||equal(fd.cFileName,L".."))continue;
        if(!join(from,src,fd.cFileName)||!join(to,dst,fd.cFileName)){++skipped;continue;}
        /* The live EDB is mounted now; its verified pre-init backup is kept separately. */
        if(equalI(from,databasePath)){++skipped;continue;}
        /* All snapshot trees are excluded: prevents copying our own growing output. */
        if(equal(src,L"\\Hard Disk2")&&exportPrefix(fd.cFileName)){++skipped;continue;}
        if(fd.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){currentItem=parent;lastApi=L"CreateDirectoryW child";if(!CreateDirectoryW(to,NULL)){fail(GetLastError());continue;}
            if(registerItem(8,to,fd.cFileName,parent,&id))walk(from,to,id,depth+1);
        }else exportFile(from,to,fd.cFileName,parent,fd.nFileSizeHigh,fd.nFileSizeLow);
    }while(nextFile(f,&fd,&endError));
    if(!databaseFailed&&!budgetStop&&!cancelled()&&endError!=18){lastApi=L"FindNextFileW";fail(endError);}FindClose(f);
}
static void exportRoot(const WCHAR *root,const WCHAR *name,DWORD parent,BOOL nkOnly){WCHAR dst[260],path[260];DWORD id;CE_FIND_DATA fd;HANDLE f;
    if(databaseFailed||budgetStop||cancelled())return;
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
    enumVolumes=(ENUM_VOLUMES)resolve(GetModuleHandleW(L"coredll.dll"),L"CeEnumDBVolumes");if(!enumVolumes)goto done;
    stage=2;lastApi=L"PmcCreateMediaLibrary";update();hr=createLib(&base);if(hr<0||!base){lastError=hr<0?(DWORD)hr:0x80004003UL;goto done;}
    lastApi=L"QueryInterface known library IID";
    hr=((HRESULT(*)(void *,const IID *,void **))(*(void ***)base)[0])(base,&libraryIID,&checked);
    if(hr<0||!checked){lastError=hr<0?(DWORD)hr:0x80004002UL;goto done;}lib=checked;nativeLib=base;base=NULL;
    stage=3;lastApi=L"Create snapshot directory";update();for(attempt=0;attempt<100;++attempt){decimal(suffix,GetTickCount()+attempt);copy(name,L"MtpExport-",64);append(name,suffix,64);if(!join(snapshot,L"\\Hard Disk2",name)){lastError=206;goto done;}
        if(CreateDirectoryW(snapshot,NULL))break;if(GetLastError()!=183){lastError=GetLastError();goto done;}}
    if(attempt==100){lastError=183;goto done;}
    stage=6;lastApi=L"Lock DB initialization";update();databaseMutex=CreateMutexW(NULL,0,L"PMC/MediaLibraryInit");if(!databaseMutex){fail(GetLastError());goto done;}
    {DWORD wait=WaitForSingleObject(databaseMutex,0);if(wait==0||wait==0x80)databaseMutexOwned=1;if(wait!=0){fail(wait==258?170:wait==0x80?735:GetLastError());goto done;}}
    if(cancelled()||!databaseLocation()||!databaseUnmounted()||!backupDatabase()||cancelled()||!databaseUnmounted())goto done;
    stage=7;lastApi=L"DB Initialize";update();hr=((HRESULT(*)(void *))(*(void ***)lib)[0x0c/4])(lib);
    if(hr>=0)databaseOpened=1;
    if(hr!=0){fail((DWORD)hr);if(closeDatabase())recoverMissingDatabase();goto done;}
    stage=3;update();
    if(!registerItem(8,snapshot,name,0xffffffffUL,&rootId))goto done;
    stage=4;lastApi=L"Copy / register snapshot files";update();if(mode==0)exportRoot(L"\\Hard Disk",L"Hard Disk",rootId,1);
    else{if(mode==1||mode==3)exportRoot(L"\\Hard Disk",L"Hard Disk",rootId,0);if(mode==2||mode==3)exportRoot(L"\\Hard Disk2",L"Hard Disk2",rootId,0);}
    if(databaseFailed||cancelled()||!copied)goto done;
    /* Flush/unmount our DB before waking the USB client that will open it again. */
    if(!closeDatabase())goto done;
    if(databaseMutexOwned){lastApi=L"Release DB initialization lock";if(!ReleaseMutex(databaseMutex)){fail(GetLastError());goto done;}databaseMutexOwned=0;}
    /* Global startup event only after checked DB and registered snapshot tree. */
    stage=5;lastApi=L"Signal PMC/Started";started=CreateEventW(NULL,1,0,L"PMC/Started");if(!started){lastError=GetLastError();goto done;}
    if(!EventModify(started,3)){lastError=GetLastError();goto done;}completed=1;
done:
    closeDatabase();
    if(databaseMutexOwned){ReleaseMutex(databaseMutex);databaseMutexOwned=0;}
    if(databaseMutex){CloseHandle(databaseMutex);databaseMutex=NULL;}
    if(base)((DWORD(*)(void *))(*(void ***)base)[2])(base);
    if(lib){((DWORD(*)(void *))(*(void ***)lib)[2])(lib);lib=NULL;}
    if(nativeLib){((DWORD(*)(void *))(*(void ***)nativeLib)[2])(nativeLib);nativeLib=NULL;}
    if(helper){FreeLibrary(helper);helper=NULL;}if(com)coDone();if(ole){FreeLibrary(ole);ole=NULL;}
    running=0;PostMessageW(window,WM_APP+1,0,0);return 0;
}
static void text(HDC dc,int y,const WCHAR *s,int w){RECT r={4,y,w-4,y+20};DrawTextW(dc,s,-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS);}
static void line(HDC dc,int y,const WCHAR *s,DWORD value,int w){WCHAR b[100],n[12];copy(b,s,100);decimal(n,value);append(b,n,100);text(dc,y,b,w);}
static void paint(HWND hwnd){PAINTSTRUCT ps;RECT r;WCHAR e[40],n[12];HDC dc=BeginPaint(hwnd,&ps);HANDLE old;GetClientRect(hwnd,&r);FillRect(dc,&r,brush);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(240,240,255));old=SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));
    text(dc,2,L"MtpExport - DB guard 2",r.right);text(dc,24,stopping?L"Stopping; wait for file/API call":running?L"Exporting...":completed?L"PMC/Started signaled (candidate)":stage?L"Ended; inspect error / partial files":L"Up/Down selects; OK starts",r.right);
    text(dc,46,selected==0?L"> nk.bin only (default)":selected==1?L"> Hard Disk tree":selected==2?L"> Hard Disk2 tree":L"> Both trees",r.right);
    line(dc,68,L"Stage: ",stage,r.right);line(dc,90,L"Files copied/published: ",copied,r.right);line(dc,112,L"Skipped: ",skipped,r.right);line(dc,134,L"Failures: ",failed,r.right);hex(n,failureApi?failureError:lastError);copy(e,L"Error: ",40);append(e,n,40);text(dc,156,e,r.right);
    text(dc,178,failureApi?failureApi:lastApi,r.right);text(dc,200,L"Back: hide / keep alive",r.right);text(dc,222,L"Play: stop / exit",r.right);
    if(backupVerified){const WCHAR *p=snapshot;WCHAR name[100];for(const WCHAR *q=snapshot;*q;++q)if(*q=='\\')p=q+1;copy(name,L"Backup: ",100);append(name,p,100);text(dc,244,name,r.right);}
    else text(dc,244,L"512 MiB cap; reserve 16 MiB",r.right);
    if(failureApi)line(dc,266,L"Failed item ID: ",failureItem,r.right);
    if(recoveryState==3){WCHAR status[60],code[12];copy(status,L"DB restore error: ",60);hex(code,recoveryError);append(status,code,60);text(dc,288,status,r.right);}
    else if(recoveryState==2)text(dc,288,L"DB matches backup; stopped",r.right);
    else if(recoveryState==4)text(dc,288,L"DB copied back; stopped",r.right);
    else if(recoveryState==5)text(dc,288,L"DB changed; backup kept",r.right);
    else if(recoveryState)text(dc,288,L"DB init failed; backup kept",r.right);
    else if(databaseFailed)text(dc,288,L"DB update failed; stopped",r.right);
    else if(backupVerified)text(dc,288,L"DB backup verified / kept",r.right);
    if(old)SelectObject(dc,old);EndPaint(hwnd,&ps);
}
static void show(void){ShowWindow(window,5);SetForegroundWindow(window);SetFocus(window);InvalidateRect(window,NULL,0);}
static void stop(void){stopping=1;if(worker&&running){EventModify(stopEvent,3);update();}else DestroyWindow(window);}
static void key(DWORD k){HWND filer;if(k==VK_PLAY||k==VK_MEDIA_PLAY_PAUSE||k==0x73){stop();return;}if(k==VK_BACK||k==VK_ESCAPE){ShowWindow(window,0);filer=FindWindowW(L"GigabeatKeyFiler",NULL);if(filer){SetForegroundWindow(filer);SetFocus(filer);}return;}
    if(!stage&&!running){if(k==VK_UP)selected=(selected+3)%4;if(k==VK_DOWN)selected=(selected+1)%4;if(k==VK_RETURN){mode=selected;running=1;worker=CreateThread(NULL,0x20000,run,NULL,0,NULL);if(!worker){running=0;stage=1;lastError=GetLastError();}}}InvalidateRect(window,NULL,0);
}
static LRESULT procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){switch(msg){case WM_PAINT:paint(hwnd);return 0;case WM_KEYDOWN:case WM_SYSKEYDOWN:key(wp);return 0;case WM_HOTKEY:key(((DWORD)lp>>16)&0xffff);return 0;case WM_APP:InvalidateRect(hwnd,NULL,0);return 0;case WM_APP+1:if(stopping)DestroyWindow(hwnd);else InvalidateRect(hwnd,NULL,0);return 0;case WM_APP+2:show();return 0;case WM_CLOSE:stop();return 0;case WM_DESTROY:PostQuitMessage(0);return 0;}return DefWindowProcW(hwnd,msg,wp,lp);}
void entry(void){WNDCLASSW wc={0};MSG msg;DWORD e;int result;HWND existing;
    alive=CreateEventW(NULL,0,0,L"Gigabeat/MtpExport/Alive");e=GetLastError();if(!alive)ExitThread(e);if(e==183){existing=FindWindowW(cls,NULL);if(existing)PostMessageW(existing,WM_APP+2,0,0);CloseHandle(alive);ExitThread(0);}
    stopEvent=CreateEventW(NULL,1,0,NULL);if(!stopEvent){e=GetLastError();CloseHandle(alive);ExitThread(e);}brush=CreateSolidBrush(RGB(18,24,32));wc.lpfnWndProc=procedure;wc.hInstance=GetModuleHandleW(NULL);wc.lpszClassName=cls;
    if(!RegisterClassW(&wc))ExitThread(GetLastError());window=CreateWindowExW(0,cls,L"MtpExport",0x90000000UL,0,0,GetSystemMetrics(0),GetSystemMetrics(1),NULL,NULL,wc.hInstance,NULL);if(!window)ExitThread(GetLastError());show();UpdateWindow(window);
    while((result=GetMessageW(&msg,NULL,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}if(worker){EventModify(stopEvent,3);WaitForSingleObject(worker,INFINITE);CloseHandle(worker);}if(started)CloseHandle(started);CloseHandle(stopEvent);CloseHandle(alive);DeleteObject(brush);ExitThread(result<0?GetLastError():0);
}
