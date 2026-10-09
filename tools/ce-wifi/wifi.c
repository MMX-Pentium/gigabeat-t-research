/* MET802 WLAN power monitor. It restores power, not uninterrupted connectivity.
   No direct boot script, registry, file, credential or firmware changes.
   The stock WLAN PowerOn API itself can update CountryCode. */
#include "ce_abi.h"
typedef int (*STATUS_FN)(int *);
typedef int (*CONNECT_FN)(int *,WCHAR *);
typedef int (*ON_FN)(void);
typedef unsigned int (*ERROR_FN)(void);
static STATUS_FN getPower;
static CONNECT_FN getConnect;
static ON_FN powerOn;
static ERROR_FN apiError;
static HWND window;
static HANDLE library,aliveEvent,stopEvent,workerThread;
static HBRUSH background;
static int stopping;
/* Aligned 32-bit fields are exchanged between threads; no shared text buffers. */
typedef struct { volatile DWORD powerValid,power,linkValid,link,requests,lastError,route,ready; } STATE;
static STATE state;
static const WCHAR windowClass[]=L"WiFiHoldClass";
static unsigned len(const WCHAR *s){unsigned n=0;while(s[n])++n;return n;}
static void copy(WCHAR *d,const WCHAR *s,unsigned cap){unsigned i=0;if(!cap)return;while(s[i]&&i+1<cap){d[i]=s[i];++i;}d[i]=0;}
static void append(WCHAR *d,const WCHAR *s,unsigned cap){unsigned n=len(d);if(n<cap)copy(d+n,s,cap-n);}
static void number(WCHAR *d,DWORD v){WCHAR t[12];unsigned n=0,i=0;do{t[n++]=(WCHAR)('0'+v%10);v/=10;}while(v);while(n)d[i++]=t[--n];d[i]=0;}
static void publish(DWORD pv,DWORD p,DWORD lv,DWORD l,DWORD req,DWORD error,DWORD route){
    int changed=state.powerValid!=pv||state.power!=p||state.linkValid!=lv||state.link!=l||state.requests!=req||state.lastError!=error||state.route!=route||state.ready!=1;
    state.powerValid=pv;state.power=p;state.linkValid=lv;state.link=l;state.requests=req;state.lastError=error;state.route=route;state.ready=1;
    if(changed)PostMessageW(window,WM_APP,0,0);
}
static DWORD monitor(void *unused){
    DWORD requests=0,route=0,error=0;WCHAR ssid[260];int power,linked;BOOL pv,lv;DWORD waitResult;HWND broker;
    (void)unused;
    for(;;){
        waitResult=WaitForSingleObject(stopEvent,0);
        if(waitResult==WAIT_OBJECT_0)break;
        if(waitResult!=WAIT_TIMEOUT){state.lastError=GetLastError();break;}
        power=0;linked=0;ssid[0]=0;error=0;
        pv=getPower(&power)!=0;if(!pv)error=apiError();
        lv=getConnect(&linked,ssid)!=0;if(!lv&&!error)error=apiError();
        /* Invalid power status never triggers a request. No forced reconnect. */
        if(pv&&power==0){
            ++requests;broker=FindWindowW(NULL,L"tsbStartWnd");
            if(broker){LRESULT brokerError;route=1;brokerError=SendMessageW(broker,0x401,0,0);if(brokerError!=0)error=(DWORD)brokerError;}
            else{route=2;if(!powerOn())error=apiError();}
            /* A status sample is pre-request. The next poll shows the result. */
        }
        publish(pv,power!=0,lv,linked!=0,requests,error,route);
        waitResult=WaitForSingleObject(stopEvent,2000);
        if(waitResult==WAIT_OBJECT_0)break;
        if(waitResult!=WAIT_TIMEOUT){state.lastError=GetLastError();break;}
    }
    PostMessageW(window,WM_APP+1,0,0);return 0;
}
static void text(HDC dc,int y,const WCHAR *s,int width){RECT r={4,y,width-4,y+20};DrawTextW(dc,s,-1,&r,DT_LEFT|DT_SINGLELINE|DT_END_ELLIPSIS);}
static void line(HDC dc,int y,const WCHAR *label,DWORD v,int width){WCHAR b[80],n[12];copy(b,label,80);number(n,v);append(b,n,80);text(dc,y,b,width);}
static void paint(HWND hwnd){
    PAINTSTRUCT ps;RECT r;HDC dc=BeginPaint(hwnd,&ps);HANDLE oldFont;int width;
    GetClientRect(hwnd,&r);width=r.right;FillRect(dc,&r,background);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(235,240,255));oldFont=SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));
    text(dc,2,L"WiFiHold - MET802",width);
    text(dc,24,stopping?L"Stopping; waiting for WLAN call":!workerThread?L"WLAN API / worker unavailable":state.ready?L"Power monitor running":L"Reading WLAN state...",width);
    text(dc,46,!state.powerValid?L"Power: unknown":state.power?L"Power: ON":L"Power: OFF (restore requested)",width);
    text(dc,68,!state.linkValid?L"Link: unknown":state.link?L"Link: connected":L"Link: disconnected",width);
    line(dc,90,L"ON requests: ",state.requests,width);line(dc,112,L"API error: ",state.lastError,width);
    text(dc,134,state.route==1?L"Last ON: tsbStart message":state.route==2?L"Last ON: WLANLib direct":L"Last ON: none",width);
    text(dc,164,L"Back: hide / keep monitoring",width);text(dc,186,L"Play: stop / exit",width);text(dc,208,L"OK / Windows: refresh display",width);
    if(r.bottom>=260)text(dc,238,L"No forced reconnect. No boot change.",width);
    if(oldFont)SelectObject(dc,oldFont);EndPaint(hwnd,&ps);
}
static void stop(void){if(stopping)return;stopping=1;if(workerThread){EventModify(stopEvent,3);InvalidateRect(window,NULL,0);}else DestroyWindow(window);}
static void show(void){ShowWindow(window,5);SetForegroundWindow(window);SetFocus(window);InvalidateRect(window,NULL,0);}
static void key(DWORD vk){HWND filer;if(vk==VK_PLAY||vk==VK_MEDIA_PLAY_PAUSE||vk==0x73){stop();return;}
    if(vk==VK_BACK||vk==VK_ESCAPE||vk==0x71){ShowWindow(window,0);filer=FindWindowW(L"GigabeatKeyFiler",NULL);if(filer){SetForegroundWindow(filer);SetFocus(filer);}return;}
    if(vk==VK_RETURN||vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN||vk==0x70)InvalidateRect(window,NULL,0);
}
static LRESULT procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){case WM_PAINT:paint(hwnd);return 0;case WM_KEYDOWN:case WM_SYSKEYDOWN:key(wp);return 0;
        case WM_HOTKEY:key(((DWORD)lp>>16)&0xffff);return 0;
        case WM_ACTIVATE:if((wp&0xffff)!=0)SetFocus(hwnd);return 0;
        case WM_APP:InvalidateRect(hwnd,NULL,0);return 0;
        case WM_APP+1:DestroyWindow(hwnd);return 0;
        case WM_APP+2:show();return 0;
        case WM_CLOSE:stop();return 0;
        case WM_DESTROY:PostQuitMessage(0);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void entry(void){
    WNDCLASSW wc={0};MSG msg;int result=0;DWORD last;HWND existing;
    aliveEvent=CreateEventW(NULL,0,0,L"Gigabeat/WiFiHold/Alive");last=GetLastError();
    if(!aliveEvent)ExitThread(last);
    if(last==183){existing=FindWindowW(windowClass,NULL);if(existing)PostMessageW(existing,WM_APP+2,0,0);CloseHandle(aliveEvent);ExitThread(0);}
    background=CreateSolidBrush(RGB(18,24,32));wc.lpfnWndProc=procedure;wc.hInstance=GetModuleHandleW(NULL);wc.lpszClassName=windowClass;
    if(!RegisterClassW(&wc)){last=GetLastError();CloseHandle(aliveEvent);ExitThread(last);}
    window=CreateWindowExW(0,windowClass,L"WiFiHold",0x80000000UL|0x10000000UL,0,0,GetSystemMetrics(0),GetSystemMetrics(1),NULL,NULL,wc.hInstance,NULL);
    if(!window){last=GetLastError();CloseHandle(aliveEvent);ExitThread(last);}
    library=LoadLibraryW(L"\\Windows\\WLANLib.dll");
    if(library){
        getPower=(STATUS_FN)GetProcAddressW(library,L"?WLAN_GetPowerStatus@@YAHPAH@Z");
        getConnect=(CONNECT_FN)GetProcAddressW(library,L"?WLAN_GetConnectStatus@@YAHPAHPAG@Z");
        apiError=(ERROR_FN)GetProcAddressW(library,L"?WLAN_GetLastError@@YAIXZ");
        powerOn=(ON_FN)GetProcAddressW(library,L"?WLAN_PowerOn@@YAHXZ");
        if(!getPower||!getConnect||!apiError||!powerOn)state.lastError=127;
    }else state.lastError=GetLastError();
    if(getPower&&getConnect&&apiError&&powerOn){stopEvent=CreateEventW(NULL,1,0,NULL);if(stopEvent)workerThread=CreateThread(NULL,0,monitor,NULL,0,NULL);if(!workerThread)state.lastError=GetLastError();}
    show();UpdateWindow(window);
    while((result=GetMessageW(&msg,NULL,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    if(workerThread){EventModify(stopEvent,3);WaitForSingleObject(workerThread,INFINITE);CloseHandle(workerThread);}
    if(stopEvent)CloseHandle(stopEvent);if(library)FreeLibrary(library);if(background)DeleteObject(background);CloseHandle(aliveEvent);ExitThread(result<0?GetLastError():0);
}
