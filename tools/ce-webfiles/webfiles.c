#include "ce_abi.h"
#include "generated/page.h"
typedef UINT SOCKET;
typedef struct { DWORD count; SOCKET sockets[64]; } CE_FDSET;
typedef struct { LONG seconds,microseconds; } CE_TIMEVAL;
typedef struct {unsigned short family,port; DWORD addr; char zero[8];} SOCKADDR;
int (*pStartup)(unsigned short,void*);
int (*pCleanup)(void);
SOCKET (*pSocket)(int,int,int);
int (*pBind)(SOCKET,const void*,int);
int (*pListen)(SOCKET,int);
SOCKET (*pAccept)(SOCKET,void*,int*);
int (*pRecv)(SOCKET,char*,int,int);
int (*pSend)(SOCKET,const char*,int,int);
int (*pClose)(SOCKET);
int (*pIoctl)(SOCKET,LONG,DWORD*);
int (*pWsaError)(void);
static DWORD receiveTimeout=2000;
static BOOL sendFailed;
static const WCHAR *errorStage=L"init";
int (*pSelect)(int,CE_FDSET*,CE_FDSET*,CE_FDSET*,const CE_TIMEVAL*);
int (*pShutdown)(SOCKET,int);
static HWND window;
static volatile DWORD stopFlag,errorCode;
static volatile SOCKET listener=(SOCKET)-1,client=(SOCKET)-1;
static void closeShared(volatile SOCKET *slot){SOCKET owned=(SOCKET)InterlockedExchange((volatile LONG*)slot,-1);if(owned!=(SOCKET)-1&&pClose)pClose(owned);}
char token[33];

static char header[8192],buffer[8192];
static DWORD sequence;
static UINT len(const char*s){UINT n=0;while(s[n])n++;return n;}
static UINT wlen(const WCHAR*s){UINT n=0;while(s[n])n++;return n;}
static BOOL eq(const char*a,const char*b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static BOOL pref(const char*a,const char*b){while(*b)if(*a++!=*b++)return 0;return 1;}
static char lower(char c){return c>='A'&&c<='Z'?c+32:c;}
static BOOL ieq(const char*a,const char*b){while(*a&&lower(*a)==lower(*b)){a++;b++;}return *a==*b;}
static void copy(char*d,const char*s){while((*d++=*s++));}
static void wcopy(WCHAR*d,const WCHAR*s){while((*d++=*s++));}
static void num(char*d,DWORD n){char b[12];UINT i=0,j=0;do{b[i++]=(char)('0'+n%10);n/=10;}while(n);while(i)d[j++]=b[--i];d[j]=0;}
static int hex(char c){if(c>='0'&&c<='9')return c-'0';c=lower(c);return c>='a'&&c<='f'?c-'a'+10:-1;}
BOOL basenameValid(const WCHAR*s){UINT n=wlen(s);if(!n||n>200||s[n-1]=='.'||s[n-1]==' ')return 0;if(s[0]=='.'&&(!s[1]||(s[1]=='.'&&!s[2])))return 0;for(UINT i=0;i<n;i++)if(s[i]<32||s[i]=='/'||s[i]=='\\'||s[i]==':'||s[i]=='*'||s[i]=='?'||s[i]=='"'||s[i]=='<'||s[i]=='>'||s[i]=='|')return 0;return 1;}
/* One strict URL decode, followed by canonical UTF-8 decode; never accepts
   absolute paths, empty segments, . or .., alternate separator or colon. */
BOOL decodePath(const char*s,WCHAR*out){unsigned char b[768];UINT k=0,n=0;while(*s){int c=(unsigned char)*s++;if(c=='%'){int a=hex(s[0]);if(!s[0]||!s[1]||a<0||hex(s[1])<0)return 0;c=a*16+hex(s[1]);s+=2;}if(!c||c<32||k>=767)return 0;b[k++]=(unsigned char)c;}b[k]=0;for(UINT i=0;i<k;){DWORD c=b[i++];if(c>=128){UINT count;if(c>=0xc2&&c<=0xdf){c&=31;count=1;}else if(c>=0xe0&&c<=0xef){c&=15;count=2;}else if(c>=0xf0&&c<=0xf4){c&=7;count=3;}else return 0;DWORD minimum=count==1?0x80:count==2?0x800:0x10000;if(i+count>k)return 0;while(count--){if((b[i]&0xc0)!=0x80)return 0;c=(c<<6)|(b[i++]&63);}if(c<minimum||c>0x10ffff||(c>=0xd800&&c<=0xdfff))return 0;}if(n>=220)return 0;if(c>0xffff){if(n>=219)return 0;c-=0x10000;out[n++]=(WCHAR)(0xd800+(c>>10));out[n++]=(WCHAR)(0xdc00+(c&1023));}else out[n++]=(WCHAR)c;}out[n]=0;if(!n)return 1;UINT start=0;WCHAR part[221];for(UINT i=0;i<=n;i++)if(out[i]=='/'||!out[i]){UINT z=i-start;if(!z)return 0;for(UINT j=0;j<z;j++)part[j]=out[start+j];part[z]=0;if(!basenameValid(part))return 0;start=i+1;}return 1;}
BOOL makePath(const WCHAR*relative,WCHAR*full){UINT m=wlen(relative);if(m+2>=260)return 0;const WCHAR *a=L"Hard Disk",*b=L"Hard Disk2";UINT i=0;while(a[i]&&relative[i]==a[i])i++;BOOL allowed=!a[i]&&(!relative[i]||relative[i]=='/');i=0;while(b[i]&&relative[i]==b[i])i++;allowed|=!b[i]&&(!relative[i]||relative[i]=='/');if(m&&!allowed)return 0;full[0]='\\';for(i=0;i<=m;i++)full[i+1]=relative[i]=='/'?'\\':relative[i];return 1;}
/* Accepted sockets are nonblocking. select supplies bounded waits on CE5,
   which does not support SO_RCVTIMEO/SO_SNDTIMEO. */
static int socketIO(SOCKET s,char *bytes,int size,BOOL writing){
    if(writing&&sendFailed)return -1;
    DWORD start=GetTickCount(),limit=writing?15000:receiveTimeout;
    while(!stopFlag){
        DWORD elapsed=GetTickCount()-start;if(elapsed>=limit)return -1;
        DWORD ms=limit-elapsed;if(ms>250)ms=250;
        CE_FDSET ready={0};ready.count=1;ready.sockets[0]=s;
        CE_TIMEVAL wait={(LONG)(ms/1000),(LONG)((ms%1000)*1000)};
        int readyCount=pSelect(0,writing?NULL:&ready,writing?&ready:NULL,NULL,&wait);
        if(readyCount<0)return -1;
        if(!readyCount)continue;
        int result=writing?pSend(s,bytes,size,0):pRecv(s,bytes,size,0);
        if(result>=0)return result;
        if(!pWsaError||pWsaError()!=10035)return -1;
    }
    return -1;
}
static BOOL sendAll(SOCKET s,const char*b,UINT n){while(n&&!stopFlag){int z=socketIO(s,(char*)b,(int)n,1);if(z<=0){sendFailed=1;return 0;}b+=z;n-=(UINT)z;}return n==0;}
static BOOL text(SOCKET s,const char*b){return sendAll(s,b,len(b));}
static void response(SOCKET s,UINT code,const char*type,DWORD size){char n[12];num(n,code);text(s,"HTTP/1.1 ");text(s,n);text(s," Response\r\nContent-Type: ");text(s,type);text(s,"\r\nContent-Length: ");num(n,size);text(s,n);text(s,"\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nContent-Security-Policy: default-src 'self'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'\r\n\r\n");}
static void fail(SOCKET s,UINT status,const char*msg,DWORD code){char n[12],body[256];copy(body,"{\"error\":\"");copy(body+len(body),msg);copy(body+len(body),"\",\"code\":");num(n,code);copy(body+len(body),n);copy(body+len(body),"}\n");response(s,status,"application/json; charset=utf-8",len(body));text(s,body);}
static void success(SOCKET s){response(s,200,"application/json; charset=utf-8",12);text(s,"{\"ok\":true}\n");}
/* Return query values without decoding; path is decoded exactly once below. */
static BOOL query(const char*q,const char*key,char*out,UINT cap){BOOL found=0;UINT kl=len(key);out[0]=0;while(*q){const char*start=q;while(*q&&*q!='&')q++;UINT n=(UINT)(q-start);if(n>kl&&pref(start,key)&&start[kl]=='='){if(found||n-kl>=cap)return 0;found=1;for(UINT i=0;i<n-kl-1;i++)out[i]=start[kl+1+i];out[n-kl-1]=0;}if(*q)q++;}return 1;}
static UINT utf8(WCHAR a,WCHAR b,char*out){DWORD c=a;if(a>=0xd800&&a<=0xdbff&&b>=0xdc00&&b<=0xdfff)c=0x10000+((a-0xd800)<<10)+b-0xdc00;else if(a>=0xd800&&a<=0xdfff)c=0xfffd;if(c<128){out[0]=(char)c;return 1;}if(c<2048){out[0]=(char)(0xc0|(c>>6));out[1]=(char)(0x80|(c&63));return 2;}if(c<65536){out[0]=(char)(0xe0|(c>>12));out[1]=(char)(0x80|((c>>6)&63));out[2]=(char)(0x80|(c&63));return 3;}out[0]=(char)(0xf0|(c>>18));out[1]=(char)(0x80|((c>>12)&63));out[2]=(char)(0x80|((c>>6)&63));out[3]=(char)(0x80|(c&63));return 4;}
static void jsonName(SOCKET s,const WCHAR*w){text(s,"\"");for(UINT i=0;w[i];i++){char b[8];if(w[i]=='"'||w[i]=='\\'){b[0]='\\';b[1]=(char)w[i];sendAll(s,b,2);}else if(w[i]<32){b[0]='\\';b[1]='u';b[2]='0';b[3]='0';b[4]="0123456789abcdef"[w[i]>>4];b[5]="0123456789abcdef"[w[i]&15];sendAll(s,b,6);}else{UINT n=utf8(w[i],w[i+1],b);sendAll(s,b,n);if(n==4)i++;}}text(s,"\"");}
static void listing(SOCKET s,const WCHAR*full){if(!full[1]){const char *v="{\"files\":[{\"name\":\"Hard Disk\",\"directory\":true,\"size\":0},{\"name\":\"Hard Disk2\",\"directory\":true,\"size\":0}],\"truncated\":false}\n";response(s,200,"application/json; charset=utf-8",len(v));text(s,v);return;}CE_FIND_DATA f;WCHAR pattern[260];UINT n=wlen(full);if(n+3>=260){fail(s,400,"Path too long",206);return;}wcopy(pattern,full);pattern[n]='\\';pattern[n+1]='*';pattern[n+2]=0;DWORD attr=GetFileAttributesW(full);if(attr==(DWORD)-1||!(attr&16)){fail(s,404,"Directory unavailable",GetLastError());return;}HANDLE h=FindFirstFileW(pattern,&f);if(h==INVALID_HANDLE_VALUE){DWORD e=GetLastError();if(e!=2&&e!=18){fail(s,403,"Directory enumeration failed",e?e:31);return;}}/* Stream an EOF-delimited response, one request per connection. */text(s,"HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n\r\n{\"files\":[");UINT count=0;BOOL more=h!=INVALID_HANDLE_VALUE;while(more&&!stopFlag&&!sendFailed){if(f.cFileName[0]&&!(f.cFileName[0]=='.'&&(f.cFileName[1]==0||(f.cFileName[1]=='.'&&f.cFileName[2]==0)))){if(count)text(s,",");text(s,"{\"name\":");jsonName(s,f.cFileName);text(s,",\"directory\":");text(s,(f.dwFileAttributes&16)?"true":"false");text(s,",\"size\":");char b[12];/* Files larger than 4GiB not transferable; list retains low32. */num(b,f.nFileSizeLow);text(s,b);text(s,"}");count++;if(count==4096)break;}more=FindNextFileW(h,&f);}if(h!=INVALID_HANDLE_VALUE)FindClose(h);text(s,count==4096?"],\"truncated\":true}\n":"],\"truncated\":false}\n");}
static void download(SOCKET s,const WCHAR*full){HANDLE h=CreateFileW(full,0x80000000,1,NULL,3,0,NULL);if(h==INVALID_HANDLE_VALUE){fail(s,404,"Open failed",GetLastError());return;}DWORD high=0,size=GetFileSize(h,&high);if(high||size>0x20000000UL){CloseHandle(h);fail(s,413,"File exceeds 512 MiB",223);return;}response(s,200,"application/octet-stream",size);DWORD left=size;while(left&&!stopFlag){DWORD got=0,want=left>sizeof(buffer)?sizeof(buffer):left;if(!ReadFile(h,buffer,want,&got,NULL)||!got||got>want||!sendAll(s,buffer,got))break;left-=got;}CloseHandle(h);}
static BOOL joinName(const WCHAR*dir,const WCHAR*name,WCHAR*out){UINT n=wlen(dir),m=wlen(name);if(!basenameValid(name)||n+m+2>=260)return 0;wcopy(out,dir);out[n++]='\\';wcopy(out+n,name);return 1;}
static void upload(SOCKET s,const WCHAR*full,DWORD size,const char*initial,UINT available){if(size>0x20000000UL){fail(s,413,"File exceeds 512 MiB",223);return;}if(GetFileAttributesW(full)!=(DWORD)-1){fail(s,409,"Destination exists",183);return;}DWORD e=GetLastError();if(e!=2&&e!=3){fail(s,500,"Cannot inspect destination",e);return;}WCHAR temp[260];UINT n=wlen(full);if(n+26>=260){fail(s,400,"Path too long",206);return;}wcopy(temp,full);wcopy(temp+n,L".webfiles-");char digits[12];num(digits,++sequence);UINT z=0;while(digits[z]){temp[n+10+z]=(WCHAR)digits[z];z++;}temp[n+10+z]=0;HANDLE h=CreateFileW(temp,0x40000000,0,NULL,1,0,NULL);if(h==INVALID_HANDLE_VALUE){fail(s,409,"Temporary file creation failed",GetLastError());return;}BOOL ok=1;DWORD left=size;if(available>left)ok=0;while(ok&&left&&!stopFlag){UINT got;if(available){got=available;available=0;}else{int r=socketIO(s,buffer,left>sizeof(buffer)?sizeof(buffer):(int)left,0);if(r<=0){ok=0;break;}got=(UINT)r;initial=buffer;}DWORD written=0;if(got>left||!WriteFile(h,initial,got,&written,NULL)||written!=got){ok=0;break;}left-=got;}if(stopFlag||left)ok=0;if(ok&&!FlushFileBuffers(h))ok=0;e=ok?0:GetLastError();if(!CloseHandle(h)){ok=0;e=GetLastError();}if(ok&&!MoveFileW(temp,full)){ok=0;e=GetLastError();}if(!ok){DeleteFileW(temp);fail(s,500,"Upload not committed",e?e:31);return;}success(s);}
void handleClient(SOCKET s){sendFailed=0;UINT used=0,end=0;DWORD headerStart=GetTickCount();while(used<sizeof(header)-1&&!stopFlag){DWORD elapsed=GetTickCount()-headerStart;if(elapsed>=2000)return;receiveTimeout=2000-elapsed;int n=socketIO(s,header+used,sizeof(header)-1-used,0);if(n<=0)return;used+=(UINT)n;header[used]=0;for(UINT i=3;i<used;i++)if(header[i-3]=='\r'&&header[i-2]=='\n'&&header[i-1]=='\r'&&header[i]=='\n'){end=i+1;break;}if(end)break;}if(!end){fail(s,431,"Header too large",87);return;}for(UINT i=0;i<end;i++)if(!header[i]){fail(s,400,"NUL in header",87);return;}char *method=header,*target,*version,*lines;char* p=header;while(*p&&*p!=' ')p++;if(!*p)return;*p++=0;target=p;while(*p&&*p!=' ')p++;if(!*p)return;*p++=0;version=p;while(*p&&*p!='\r')p++;if(!*p||p[1]!='\n')return;*p=0;lines=p+2;if(!eq(version,"HTTP/1.1")&&!eq(version,"HTTP/1.0")){fail(s,400,"HTTP version",87);return;}char host[256]={0},origin[280]={0};BOOL haveLength=0,bad=0;DWORD length=0;while(*lines&&lines<header+end-2){char*next=lines;while(*next&&*next!='\r')next++;if(!*next||next[1]!='\n'){bad=1;break;}*next=0;char*colon=lines;while(*colon&&*colon!=':')colon++;if(!*colon){bad=1;break;}*colon++=0;while(*colon==' '||*colon=='\t')colon++;if(ieq(lines,"Host")){if(host[0]||len(colon)>=sizeof(host))bad=1;else copy(host,colon);}else if(ieq(lines,"Origin")){if(origin[0]||len(colon)>=sizeof(origin))bad=1;else copy(origin,colon);}else if(ieq(lines,"Transfer-Encoding")||ieq(lines,"Expect")){bad=1;}else if(ieq(lines,"Content-Length")){if(haveLength||!*colon)bad=1;haveLength=1;while(*colon){if(*colon<'0'||*colon>'9'||length>0x20000000UL/10){bad=1;break;}length=length*10+(*colon++-'0');}if(length>0x20000000UL)bad=1;}lines=next+2;}if(bad){fail(s,400,"Invalid headers",87);return;}if(origin[0]){char expected[280];copy(expected,"http://");copy(expected+7,host);if(!host[0]||!eq(origin,expected)){fail(s,403,"Origin rejected",5);return;}}char *q=target;while(*q&&*q!='?')q++;if(*q)*q++=0;char key[80],raw[2304],rawName[2304];if(!query(q,"token",key,sizeof(key))||!eq(key,token)){if(eq(method,"GET")&&eq(target,"/")){response(s,200,"text/html; charset=utf-8",sizeof(page)-1);sendAll(s,page,sizeof(page)-1);}else fail(s,403,"Token required",5);return;}if(!query(q,"path",raw,sizeof(raw))||!query(q,"name",rawName,sizeof(rawName))){fail(s,400,"Invalid query",87);return;}WCHAR relative[221],name[221],full[260],dest[260];if(!decodePath(raw,relative)||!makePath(relative,full)||!decodePath(rawName,name)){fail(s,400,"Invalid path",87);return;}if(eq(method,"GET")){if(length||used>end){fail(s,400,"Unexpected body",87);return;}if(eq(target,"/")){response(s,200,"text/html; charset=utf-8",sizeof(page)-1);sendAll(s,page,sizeof(page)-1);}else if(eq(target,"/list"))listing(s,full);else if(eq(target,"/download")&&relative[0])download(s,full);else fail(s,404,"Unknown route",2);return;}if(!eq(method,"POST")||!haveLength){fail(s,405,"POST with Content-Length required",87);return;}if(!relative[0]||(!eq(target,"/upload")&&!eq(target,"/mkdir")&&wlen(relative)<=10)){fail(s,403,"Volume root protected",5);return;}if(eq(target,"/upload")){if(!joinName(full,name,dest)){fail(s,400,"Invalid name",87);return;}receiveTimeout=15000;upload(s,dest,length,header+end,used-end);return;}if(length||used>end){fail(s,400,"Unexpected body",87);return;}if(eq(target,"/mkdir")){if(!joinName(full,name,dest)){fail(s,400,"Invalid name",87);return;}if(!CreateDirectoryW(dest,NULL)){fail(s,409,"Create directory failed",GetLastError());return;}}else if(eq(target,"/delete")&&relative[0]){DWORD attr=GetFileAttributesW(full);if(attr==(DWORD)-1){fail(s,404,"Item missing",GetLastError());return;}BOOL ok=(attr&16)?RemoveDirectoryW(full):DeleteFileW(full);if(!ok){fail(s,409,"Delete failed",GetLastError());return;}}else if(eq(target,"/rename")&&relative[0]){UINT n=wlen(full);while(n&&full[n-1]!='\\')n--;full[n-1]=0;if(!joinName(full,name,dest)||!makePath(relative,full)){fail(s,400,"Invalid name",87);return;}if(!MoveFileW(full,dest)){fail(s,409,"Rename failed",GetLastError());return;}}else{fail(s,404,"Unknown route",2);return;}success(s);}
/* Flush the response half before discarding an unread request body. This
   bounded drain avoids a TCP reset masking a useful rejection response. */
void finishClient(SOCKET s){
    if(stopFlag)return;
    if(pShutdown)pShutdown(s,1);
    if(!pSelect||!pRecv)return;
    DWORD start=GetTickCount(),discarded=0;
    char drain[2048];
    while(!stopFlag&&discarded<65536&&GetTickCount()-start<500){
        CE_FDSET ready={0};ready.count=1;ready.sockets[0]=s;
        CE_TIMEVAL wait={0,50000};
        int selected=pSelect(0,&ready,NULL,NULL,&wait);
        if(selected<0)break;
        if(!selected)continue;
        UINT want=65536-discarded;if(want>sizeof(drain))want=sizeof(drain);
        int got=pRecv(s,drain,(int)want,0);
        if(got<=0)break;
        discarded+=(DWORD)got;
    }
}
static DWORD serve(void*unused){
    (void)unused;unsigned char data[512];
    HANDLE lib=LoadLibraryW(L"\\Windows\\ws2.dll");
    if(!lib){errorCode=GetLastError();PostMessageW(window,WM_APP,0,0);return 0;}
#define RESOLVE(var,n) var=(void*)GetProcAddressW(lib,L##n);if(!var){errorCode=127;goto done;}
    RESOLVE(pStartup,"WSAStartup");RESOLVE(pCleanup,"WSACleanup");
    RESOLVE(pSocket,"socket");RESOLVE(pBind,"bind");RESOLVE(pListen,"listen");
    RESOLVE(pAccept,"accept");RESOLVE(pRecv,"recv");RESOLVE(pSend,"send");
    RESOLVE(pClose,"closesocket");RESOLVE(pIoctl,"ioctlsocket");RESOLVE(pWsaError,"WSAGetLastError");
    RESOLVE(pSelect,"select");RESOLVE(pShutdown,"shutdown");
    errorStage=L"WSAStartup";int startupError=pStartup(0x0202,data);if(startupError){errorCode=startupError;goto done;}
    errorStage=L"socket";listener=pSocket(2,1,6);
    if(listener==(SOCKET)-1){errorCode=pWsaError();goto cleanup;}
    DWORD listenerNonblocking=1;errorStage=L"listener ioctl";
    if(pIoctl(listener,(LONG)0x8004667e,&listenerNonblocking)){errorCode=pWsaError();goto cleanup;}
    SOCKADDR addr={2,0x901f,0,{0}};
    errorStage=L"bind";if(pBind(listener,&addr,sizeof(addr))){errorCode=pWsaError();goto cleanup;}
    errorStage=L"listen";if(pListen(listener,4)){errorCode=pWsaError();goto cleanup;}
    PostMessageW(window,WM_APP,0,0);
    while(!stopFlag){
        CE_FDSET ready={0};ready.count=1;ready.sockets[0]=listener;
        CE_TIMEVAL wait={0,250000};
        int selected=pSelect(0,&ready,NULL,NULL,&wait);
        if(stopFlag)break;
        if(selected<0){DWORD e=pWsaError();if(e==10004||e==10035)continue;errorStage=L"select";errorCode=e;break;}
        if(!selected)continue;
        client=pAccept(listener,NULL,NULL);
        if(client==(SOCKET)-1){DWORD e=pWsaError();if(e==10004||e==10035||e==10054)continue;errorStage=L"accept";errorCode=e;break;}
        DWORD nonblocking=1;
        if(pIoctl(client,(LONG)0x8004667e,&nonblocking)){
            errorStage=L"ioctl";errorCode=pWsaError();PostMessageW(window,WM_APP,0,0);closeShared(&client);continue;
        }
        receiveTimeout=2000;
        errorCode=0;
        SOCKET accepted=client;
        handleClient(accepted);
        finishClient(accepted);
        closeShared(&client);
    }
cleanup:closeShared(&listener);pCleanup();
done:FreeLibrary(lib);PostMessageW(window,WM_APP,0,0);return 0;
}
static LRESULT proc(HWND h,UINT m,WPARAM w,LPARAM l){if(m==WM_APP){InvalidateRect(h,NULL,1);return 0;}if(m==WM_KEYDOWN||m==WM_SYSKEYDOWN||m==WM_HOTKEY){UINT k=m==WM_HOTKEY?((DWORD)l>>16)&65535:w;if(k==VK_BACK||k==VK_ESCAPE||k==0x71){ShowWindow(h,0);HWND filer=FindWindowW(L"GigabeatKeyFiler",NULL);if(filer)SetForegroundWindow(filer);return 0;}if(k==VK_PLAY||k==VK_MEDIA_PLAY_PAUSE||k==0x73){DestroyWindow(h);return 0;}}if(m==WM_CLOSE){DestroyWindow(h);return 0;}if(m==WM_DESTROY){stopFlag=1;if(pClose){closeShared(&client);closeShared(&listener);}PostQuitMessage(0);return 0;}if(m==WM_PAINT){PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);RECT r;GetClientRect(h,&r);HBRUSH b=CreateSolidBrush(RGB(245,247,251));FillRect(dc,&r,b);DeleteObject(b);SelectObject(dc,GetStockObject(17));SetBkMode(dc,1);SetTextColor(dc,RGB(20,35,55));WCHAR line[96];r.left=6;r.top=6;r.bottom=30;DrawTextW(dc,L"Gigabeat WebFiles v2 :8080",-1,&r,0);r.top=38;r.bottom=64;DrawTextW(dc,L"http://<device IP>:8080/",-1,&r,0);r.top=70;r.bottom=96;DrawTextW(dc,L"Token:",-1,&r,0);for(UINT i=0;i<16;i++)line[i]=(WCHAR)token[i];line[16]=0;r.top=96;r.bottom=118;DrawTextW(dc,line,-1,&r,0);for(UINT i=0;i<16;i++)line[i]=(WCHAR)token[i+16];line[16]=0;r.top=116;r.bottom=138;DrawTextW(dc,line,-1,&r,0);r.top=144;r.bottom=170;DrawTextW(dc,L"Root: Hard Disk / Hard Disk2",-1,&r,0);r.top=176;r.bottom=202;DrawTextW(dc,L"Back: hide / Play: stop",-1,&r,0);if(errorCode){char n[12];num(n,errorCode);wcopy(line,L"Server error: ");UINT z=14;for(UINT i=0;n[i];i++)line[z++]=(WCHAR)n[i];line[z]=0;r.top=208;r.bottom=236;DrawTextW(dc,line,-1,&r,0);r.top=236;r.bottom=260;DrawTextW(dc,errorStage,-1,&r,0);}EndPaint(h,&ps);return 0;}return DefWindowProcW(h,m,w,l);}
void entry(void){HWND old=FindWindowW(L"GigabeatWebFiles",NULL);if(old){ShowWindow(old,1);SetForegroundWindow(old);return;}unsigned char random[16];BOOL randomOk=CeGenRandom(16,random);if(!randomOk){errorCode=GetLastError();if(!errorCode)errorCode=31;}for(UINT i=0;randomOk&&i<16;i++){token[i*2]="0123456789abcdef"[random[i]>>4];token[i*2+1]="0123456789abcdef"[random[i]&15];}token[32]=0;HINSTANCE inst=GetModuleHandleW(NULL);WNDCLASSW cls={0};cls.lpfnWndProc=proc;cls.hInstance=inst;cls.lpszClassName=L"GigabeatWebFiles";RegisterClassW(&cls);window=CreateWindowExW(0,cls.lpszClassName,L"Gigabeat WebFiles v2",0x90000000,0,0,GetSystemMetrics(0),GetSystemMetrics(1),NULL,NULL,inst,NULL);if(!window)return;ShowWindow(window,1);UpdateWindow(window);HANDLE worker=randomOk?CreateThread(NULL,0x20000,serve,NULL,0,NULL):NULL;if(randomOk&&!worker){errorCode=GetLastError();InvalidateRect(window,NULL,1);}MSG msg;while(GetMessageW(&msg,NULL,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}if(worker){WaitForSingleObject(worker,INFINITE);CloseHandle(worker);}}
