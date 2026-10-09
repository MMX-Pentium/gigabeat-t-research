/* MET802 stock-profile reconnect helper. Uses native WLAN authentication and TCPIP.
   Never writes CEScript or flushes WiFiSettingDB. Native APIs have documented side effects. */
#include "connect_abi.h"
#include "generated/connect_target.h"
#define WLAN_ERROR_NO_IP 22UL /* MET802 GetIPStatus: empty adapter IP string. */
typedef int (*STATUS_FN)(int *);
typedef int (*LINK_FN)(int *,WCHAR *);
typedef int (*VOID_FN)(void);
typedef DWORD (*ERROR_FN)(void);
typedef int (*CONNECT_FN)(const WCHAR *,int,int,int,DWORD,const WCHAR *,DWORD,DWORD,const WCHAR *,const WCHAR *);
typedef int (*SETIP_FN)(int,const WCHAR *,const WCHAR *,const WCHAR *,const WCHAR *,const WCHAR *);
typedef int (*GETIP_FN)(WCHAR *,WCHAR *,WCHAR *,WCHAR *,WCHAR *);
typedef int (*DBGET_FN)(void **);
typedef const void *(*DBLIST_FN)(void *);
typedef struct {DWORD index,metadata[3];WCHAR ssid[33];unsigned short pad1;DWORD auth,encryption,keyLength;WCHAR key[65];unsigned short pad2;DWORD keyIndex,dhcp;WCHAR ip[16],mask[16],gateway[16];DWORD dnsAuto;WCHAR dns[16];unsigned char rest[0x8e0-0x170];} PROFILE;
typedef char profile_size[(sizeof(PROFILE)==0x8e0)?1:-1];
#define PROFILE_OFFSET(field,offset) typedef char profile_##field##_offset[(__builtin_offsetof(PROFILE,field)==offset)?1:-1]
PROFILE_OFFSET(ssid,0x10);PROFILE_OFFSET(auth,0x54);PROFILE_OFFSET(encryption,0x58);PROFILE_OFFSET(keyLength,0x5c);PROFILE_OFFSET(key,0x60);PROFILE_OFFSET(keyIndex,0xe4);PROFILE_OFFSET(dhcp,0xe8);PROFILE_OFFSET(ip,0xec);PROFILE_OFFSET(mask,0x10c);PROFILE_OFFSET(gateway,0x12c);PROFILE_OFFSET(dnsAuto,0x14c);PROFILE_OFFSET(dns,0x150);
static PROFILE profiles[5];static DWORD profileCount,selected,apiReady,nameLookupError,nameLookupTried;
static STATUS_FN getPower;static LINK_FN getLink;static VOID_FN powerOn,disconnectAP,cancelConnect,dbShutdown;static ERROR_FN apiError;static CONNECT_FN connectAP;static SETIP_FN setIP;static GETIP_FN getIP;static DBGET_FN dbGet;static DBLIST_FN dbList;
static HANDLE library,dbLibrary,aliveEvent,stopEvent,workerThread,cancelThread;static HWND window;static HBRUSH background;
static volatile DWORD stopping,busy,stage,lastError,attempts,link,ipValid,finished;
static WCHAR currentIP[64];static const WCHAR *failedAPI,*activeAPI;static const WCHAR windowClass[]=L"WiFiConnectClass";
/* Preserve the first missing dependency, rather than reporting an ambiguous 127. */
static HANDLE loadDLL(const WCHAR *path){HANDLE h=LoadLibraryW(path);if(!h&&!failedAPI){failedAPI=path;lastError=GetLastError();if(!lastError)lastError=126;}return h;}
static void *resolve(HANDLE h,const WCHAR *name,const WCHAR *label){void *p=GetProcAddressW(h,name);if(!p&&!failedAPI){failedAPI=label;lastError=127;}return p;}
/* Only the known MET802 layout may bypass a possible long-name failure.
   A short named anchor, its ordinal, exact RVA distance and relocation-free
   instructions must all agree before the candidate can be called. */
static __attribute__((noinline)) void *resolveConnect(HANDLE h){void *p;void *anchor;unsigned i;const unsigned char *code;const WCHAR *failure;
    SetLastError(0);p=GetProcAddressW(h,CONNECT_TARGET_NAME);
    if(p)return p;
    nameLookupTried=1;
    nameLookupError=GetLastError();
    anchor=GetProcAddressW(h,(const WCHAR*)CONNECT_ANCHOR_ORDINAL);
    failure=L"WLAN_Connect / PowerOn anchor";if(!powerOn||anchor!=(void*)powerOn)goto unsupported;
    failure=L"WLAN_Connect / Cancel anchor";if(!cancelConnect||GetProcAddressW(h,(const WCHAR*)CONNECT_CANCEL_ORDINAL)!=(void*)cancelConnect)goto unsupported;
    p=GetProcAddressW(h,(const WCHAR*)CONNECT_TARGET_ORDINAL);
    failure=L"WLAN_Connect / ordinal 7";if(!p)goto unsupported;
    failure=L"WLAN_Connect / layout";if((DWORD)anchor<CONNECT_ANCHOR_DELTA||(DWORD)p!=(DWORD)anchor-CONNECT_ANCHOR_DELTA)goto unsupported;
    failure=L"WLAN_Connect / prologue";code=(const unsigned char*)p;for(i=0;i<sizeof(connectTargetPrologue);++i)if(code[i]!=connectTargetPrologue[i])goto unsupported;
    return p;
unsupported:
    if(!failedAPI){failedAPI=failure;lastError=127;}return NULL;
}
static unsigned len(const WCHAR*s){unsigned n=0;while(s[n])++n;return n;}
static void copy(WCHAR*d,const WCHAR*s,unsigned cap){unsigned i=0;if(!cap)return;while(s[i]&&i+1<cap){d[i]=s[i];++i;}d[i]=0;}
static void append(WCHAR*d,const WCHAR*s,unsigned cap){unsigned n=len(d);if(n<cap)copy(d+n,s,cap-n);}
static void number(WCHAR*d,DWORD v){WCHAR t[12];unsigned n=0,i=0;do{t[n++]=(WCHAR)('0'+v%10);v/=10;}while(v);while(n)d[i++]=t[--n];d[i]=0;}
static int terminated(const WCHAR*s,unsigned n){unsigned i;for(i=0;i<n;++i)if(!s[i])return 1;return 0;}
static int sameSSID(const WCHAR*a,const WCHAR*b){unsigned i;for(i=0;i<33;++i){if(a[i]!=b[i])return 0;if(!a[i])return 1;}return 0;}
static int validIP(const WCHAR*s){unsigned i;int dots=0,value=0,digits=0,nonzero=0;for(i=0;i<16&&s[i];++i){if(s[i]=='.'){if(!digits||value>255)return 0;++dots;value=0;digits=0;}else if(s[i]>='0'&&s[i]<='9'){value=value*10+s[i]-'0';++digits;if(s[i]!='0')nonzero=1;if(digits>3)return 0;}else return 0;}return i<16&&dots==3&&digits&&value<=255&&nonzero;}
static int validProfile(const PROFILE*p,DWORD i){return p->index==i&&p->ssid[0]&&terminated(p->ssid,33)&&terminated(p->key,65)&&p->keyLength<=64&&len(p->key)>=p->keyLength&&p->dhcp<=1&&p->dnsAuto<=1&&terminated(p->ip,16)&&terminated(p->mask,16)&&terminated(p->gateway,16)&&terminated(p->dns,16)&&p->auth<=7&&p->encryption<=7&&p->keyIndex>=1&&p->keyIndex<=4;}
static void notify(DWORD s,DWORD e){stage=s;lastError=e;PostMessageW(window,WM_APP,0,0);}
/* Only opens an existing EDB. GetInstance can still create a missing logical DB.
   Shutdown closes native handles without Flush. Credentials stay in process memory. */
static int loadProfiles(void){void *db=NULL;const unsigned char *list;DWORD count,i,result,attributes;unsigned char*d;const unsigned char*s;unsigned j;
    profileCount=0;selected=0;
    activeAPI=L"SettingDB.edb / attributes";attributes=GetFileAttributesW(L"\\Hard Disk\\SettingDB.edb");if(attributes==0xffffffffUL||(attributes&0x10)){lastError=2;return 0;}
    result=(DWORD)(activeAPI=L"WiFiSettingDB::GetInstance",dbGet(&db));if(result!=1||!db){lastError=0x10000UL+result;dbShutdown();return 0;}
    list=(const unsigned char*)(activeAPI=L"WiFiSettingDB::GetNetCfgList",dbList(db));if(!list){lastError=0x10010;dbShutdown();return 0;}
    count=*(const DWORD*)list;if(count<1||count>5){lastError=0x10011;dbShutdown();return 0;}
    for(i=0;i<count;++i){d=(unsigned char*)&profiles[i];s=list+4+i*0x8e0;for(j=0;j<0x8e0;++j)d[j]=s[j];if(!validProfile(&profiles[i],i)){lastError=0x10012;dbShutdown();return 0;}}
    profileCount=count;lastError=0;dbShutdown();return 1;
}
static int stopRequested(void){DWORD r=WaitForSingleObject(stopEvent,0);if(r==WAIT_OBJECT_0)return 1;if(r!=WAIT_TIMEOUT){lastError=GetLastError();return 1;}return 0;}
/* Cancel repeats because Connect resets its cancellation event at entry. */
static DWORD cancelMonitor(void*unused){DWORD r;(void)unused;for(;;){r=WaitForSingleObject(stopEvent,250);if(r==WAIT_OBJECT_0){if(!busy)break;cancelConnect();/* Stop event remains signalled, throttle repeated cancellation. */WaitForSingleObject(workerThread,250);}else if(r!=WAIT_TIMEOUT)break;}return 0;}
static DWORD monitor(void*unused){PROFILE*p=&profiles[selected];int power,connected;WCHAR ssid[260],ip[64],mask[64],gateway[64],dns1[64],dns2[64];DWORD err,r;int ok;
    (void)unused;
    while(!stopRequested()){
        power=0;connected=0;ssid[0]=0;ip[0]=0;err=0;
        if(!(activeAPI=L"WLAN_GetPowerStatus",getPower(&power))){notify(10,apiError());goto wait;}
        if(!power){notify(2,0);if(!(activeAPI=L"WLAN_PowerOn",powerOn())){notify(10,apiError());goto wait;}if(stopRequested())break;if(!(activeAPI=L"WLAN_GetPowerStatus",getPower(&power))||!power){notify(10,apiError());goto wait;}}
        if(!(activeAPI=L"WLAN_GetConnectStatus",getLink(&connected,ssid))){notify(10,apiError());goto wait;}link=connected!=0;
        ok=(activeAPI=L"WLAN_GetIPStatus",getIP(ip,mask,gateway,dns1,dns2));err=ok?0:apiError();ipValid=ok&&validIP(ip);if(ipValid)copy(currentIP,ip,64);else currentIP[0]=0;
        /* A live link with a valid IP is left alone, including stock-app use. */
        if(!ok&&err!=WLAN_ERROR_NO_IP){notify(10,err);goto wait;}
        if(connected&&ipValid&&sameSSID(ssid,p->ssid)){notify(7,0);goto wait;}
        ++attempts;ipValid=0;currentIP[0]=0;notify(3,0);
        if(stopRequested())break;
        /* Release stale DHCP leases before Connect waits for a fresh address.
           Native Disconnect enumerates adapters; this is a documented side effect. */
        if(!(activeAPI=L"WLAN_Disconnect",disconnectAP())){notify(10,apiError());goto retry;}
        if(stopRequested())break;
        notify(4,0);activeAPI=L"WLAN_SetIPConfig";if(!setIP((int)p->dhcp,p->ip,p->mask,p->gateway,(p->dhcp&&p->dnsAuto)?NULL:p->dns,NULL)){notify(10,apiError());goto retry;}
        if(stopRequested())break;
        notify(5,0);busy=1;
        if(stopRequested()){busy=0;break;}
        activeAPI=L"WLAN_Connect";ok=connectAP(p->ssid,1,(int)p->auth,(int)p->encryption,p->keyIndex,p->key,p->keyLength,0,NULL,NULL);err=ok?0:apiError();busy=0;
        if(stopRequested())break;
        if(!ok){notify(10,err);goto retry;}
        notify(6,0);connected=0;ssid[0]=0;ip[0]=0;
        if(!(activeAPI=L"WLAN_GetConnectStatus",getLink(&connected,ssid))){notify(10,apiError());goto retry;}
        link=connected!=0;ok=(activeAPI=L"WLAN_GetIPStatus",getIP(ip,mask,gateway,dns1,dns2));ipValid=ok&&validIP(ip);
        if(!connected||!ipValid||!sameSSID(ssid,p->ssid)){notify(10,ok?WLAN_ERROR_NO_IP:apiError());goto retry;}
        copy(currentIP,ip,64);notify(7,0);
wait:   r=WaitForSingleObject(stopEvent,2000);if(r==WAIT_OBJECT_0)break;if(r!=WAIT_TIMEOUT){notify(10,GetLastError());break;}continue;
retry:  r=WaitForSingleObject(stopEvent,15000);if(r==WAIT_OBJECT_0)break;if(r!=WAIT_TIMEOUT){notify(10,GetLastError());break;}
    }
    busy=0;finished=1;EventModify(stopEvent,3);PostMessageW(window,WM_APP+1,0,0);return 0;
}
static void text(HDC dc,int y,const WCHAR*s,int width){RECT r={4,y,width-4,y+20};DrawTextW(dc,s,-1,&r,DT_LEFT|DT_SINGLELINE|DT_END_ELLIPSIS);}
static void line(HDC dc,int y,const WCHAR*label,DWORD v,int width){WCHAR b[80],n[12];copy(b,label,80);number(n,v);append(b,n,80);text(dc,y,b,width);}
static void paint(HWND hwnd){PAINTSTRUCT ps;RECT r;HDC dc=BeginPaint(hwnd,&ps);HANDLE oldFont;int width;DWORD i;WCHAR b[80],n[12];
    GetClientRect(hwnd,&r);width=r.right;FillRect(dc,&r,background);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(235,240,255));oldFont=SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));
    text(dc,2,L"WiFiConnect - MET802 dump v4",width);
    if(!workerThread){text(dc,24,profileCount?L"Choose saved AP; OK connects":apiReady?L"Profiles unavailable; OK retries":L"Dependency unavailable; see below",width);for(i=0;i<profileCount;++i){copy(b,i==selected?L"> AP ":L"  AP ",80);number(n,i+1);append(b,n,80);append(b,L": ",80);append(b,profiles[i].ssid,80);text(dc,46+(int)i*22,b,width);}line(dc,166,L"Error: ",lastError,width);}
    else{const WCHAR*s=stopping?L"Stopping; cancelling connection":stage==2?L"Powering WLAN ON":stage==3?L"Releasing old connection / lease":stage==4?L"Applying saved IP settings":stage==5?L"AP authentication / DHCP wait":stage==6?L"Checking link and IP":stage==7?L"Connected; monitoring":stage==10?L"Failed; waiting to retry":L"Reading WLAN state";text(dc,24,s,width);text(dc,46,link?L"Link: connected":L"Link: disconnected",width);copy(b,L"IP: ",80);append(b,ipValid?currentIP:L"none",80);text(dc,68,b,width);line(dc,90,L"Attempts: ",attempts,width);line(dc,112,L"Error: ",lastError,width);text(dc,134,L"Native WLAN + DHCP; saved profile",width);}
    if(failedAPI||activeAPI){copy(b,failedAPI?L"Resolve: ":L"Call: ",80);append(b,failedAPI?failedAPI:activeAPI,80);text(dc,188,b,width);}
    text(dc,212,L"Back: hide / keep connecting",width);text(dc,234,L"Play: stop / exit",width);if(nameLookupTried)line(dc,256,L"Name lookup GLE: ",nameLookupError,width);if(oldFont)SelectObject(dc,oldFont);EndPaint(hwnd,&ps);
}
static void stop(void){if(stopping)return;stopping=1;if(workerThread){EventModify(stopEvent,3);InvalidateRect(window,NULL,0);}else DestroyWindow(window);}
static void show(void){ShowWindow(window,5);SetForegroundWindow(window);SetFocus(window);InvalidateRect(window,NULL,0);}
static void startMonitor(void){DWORD auth;if(workerThread||stopping||!profileCount||!apiReady)return;auth=profiles[selected].auth;if(auth!=0&&auth!=1&&auth!=4&&auth!=7){lastError=0x10013;activeAPI=L"Unsupported AP authentication";return;}stopEvent=CreateEventW(NULL,1,0,NULL);if(!stopEvent){lastError=GetLastError();return;}
    /* Create cancellation support before any native connection can start.
       UI cannot process Stop until this function returns. */
    cancelThread=CreateThread(NULL,0,cancelMonitor,NULL,0,NULL);if(!cancelThread){lastError=GetLastError();CloseHandle(stopEvent);stopEvent=NULL;return;}
    workerThread=CreateThread(NULL,0,monitor,NULL,0,NULL);if(!workerThread){lastError=GetLastError();EventModify(stopEvent,3);WaitForSingleObject(cancelThread,INFINITE);CloseHandle(cancelThread);cancelThread=NULL;CloseHandle(stopEvent);stopEvent=NULL;return;}InvalidateRect(window,NULL,0);
}
static void key(DWORD vk){HWND filer;if(vk==VK_PLAY||vk==VK_MEDIA_PLAY_PAUSE||vk==0x73){stop();return;}if(vk==VK_BACK||vk==VK_ESCAPE||vk==0x71){ShowWindow(window,0);filer=FindWindowW(L"GigabeatKeyFiler",NULL);if(filer){SetForegroundWindow(filer);SetFocus(filer);}return;}
    if(!workerThread&&profileCount&&(vk==0x26||vk==0x28)){if(vk==0x26)selected=selected?selected-1:profileCount-1;else selected=selected+1==profileCount?0:selected+1;InvalidateRect(window,NULL,0);return;}
    if(vk==VK_RETURN&&!workerThread){if(!profileCount&&apiReady)loadProfiles();else startMonitor();InvalidateRect(window,NULL,0);return;}
    if(vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN||vk==0x70)InvalidateRect(window,NULL,0);
}
static LRESULT procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){switch(msg){case WM_PAINT:paint(hwnd);return 0;case WM_KEYDOWN:case WM_SYSKEYDOWN:key(wp);return 0;case WM_HOTKEY:key(((DWORD)lp>>16)&0xffff);return 0;case WM_ACTIVATE:if((wp&0xffff)!=0)SetFocus(hwnd);return 0;case WM_APP:InvalidateRect(hwnd,NULL,0);return 0;case WM_APP+1:DestroyWindow(hwnd);return 0;case WM_APP+2:show();return 0;case WM_CLOSE:stop();return 0;case WM_DESTROY:PostQuitMessage(0);return 0;}return DefWindowProcW(hwnd,msg,wp,lp);}
void entry(void){WNDCLASSW wc={0};MSG msg;int result=0;DWORD last;HWND existing;
    aliveEvent=CreateEventW(NULL,0,0,L"Gigabeat/WiFiConnect/Alive");last=GetLastError();if(!aliveEvent)ExitThread(last);if(last==183){existing=FindWindowW(windowClass,NULL);if(existing)PostMessageW(existing,WM_APP+2,0,0);CloseHandle(aliveEvent);ExitThread(0);}
    background=CreateSolidBrush(RGB(18,24,32));wc.lpfnWndProc=procedure;wc.hInstance=GetModuleHandleW(NULL);wc.lpszClassName=windowClass;if(!RegisterClassW(&wc)){last=GetLastError();CloseHandle(aliveEvent);ExitThread(last);}
    window=CreateWindowExW(0,windowClass,L"WiFiConnect",0x80000000UL|0x10000000UL,0,0,GetSystemMetrics(0),GetSystemMetrics(1),NULL,NULL,wc.hInstance,NULL);if(!window){last=GetLastError();CloseHandle(aliveEvent);ExitThread(last);}
    library=loadDLL(L"\\Windows\\WLANLib.dll");dbLibrary=loadDLL(L"\\Windows\\WiFiCommon.dll");
    if(library){getPower=(STATUS_FN)resolve(library,L"?WLAN_GetPowerStatus@@YAHPAH@Z",L"WLAN_GetPowerStatus");getLink=(LINK_FN)resolve(library,L"?WLAN_GetConnectStatus@@YAHPAHPAG@Z",L"WLAN_GetConnectStatus");apiError=(ERROR_FN)resolve(library,L"?WLAN_GetLastError@@YAIXZ",L"WLAN_GetLastError");powerOn=(VOID_FN)resolve(library,L"?WLAN_PowerOn@@YAHXZ",L"WLAN_PowerOn");disconnectAP=(VOID_FN)resolve(library,L"?WLAN_Disconnect@@YAHXZ",L"WLAN_Disconnect");cancelConnect=(VOID_FN)resolve(library,L"?WLAN_ConnectCancel@@YAHXZ",L"WLAN_ConnectCancel");connectAP=(CONNECT_FN)resolveConnect(library);setIP=(SETIP_FN)resolve(library,L"?WLAN_SetIPConfig@@YAHHPBG0000@Z",L"WLAN_SetIPConfig");getIP=(GETIP_FN)resolve(library,L"?WLAN_GetIPStatus@@YAHPAG0000@Z",L"WLAN_GetIPStatus");}
    if(dbLibrary){dbGet=(DBGET_FN)resolve(dbLibrary,L"?GetInstance@CWiFiSettingDB@@SA?AW4SD_RESULT@@PAPAV1@@Z",L"GetInstance / WiFiSettingDB");dbList=(DBLIST_FN)resolve(dbLibrary,L"?GetNetCfgList@CWiFiSettingDB@@QBAABUtagNetCfgList@@XZ",L"GetNetCfgList / WiFiSettingDB");dbShutdown=(VOID_FN)resolve(dbLibrary,L"?Shutdown@CWiFiSettingDB@@SA?AW4SD_RESULT@@XZ",L"Shutdown / WiFiSettingDB");}
    if(!library||!dbLibrary||!getPower||!getLink||!apiError||!powerOn||!disconnectAP||!cancelConnect||!connectAP||!setIP||!getIP||!dbGet||!dbList||!dbShutdown){if(!lastError)lastError=127;}else{apiReady=1;loadProfiles();}
    show();UpdateWindow(window);while((result=GetMessageW(&msg,NULL,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    if(workerThread){EventModify(stopEvent,3);WaitForSingleObject(workerThread,INFINITE);}if(cancelThread){WaitForSingleObject(cancelThread,INFINITE);CloseHandle(cancelThread);}if(workerThread)CloseHandle(workerThread);if(stopEvent)CloseHandle(stopEvent);
    if(dbLibrary)FreeLibrary(dbLibrary);if(library)FreeLibrary(library);if(background)DeleteObject(background);CloseHandle(aliveEvent);/* Clear cached credentials before exit. */{volatile unsigned char*p=(volatile unsigned char*)profiles;unsigned i;for(i=0;i<sizeof(profiles);++i)p[i]=0;}ExitThread(result<0?GetLastError():0);
}
