#include "ce_abi.h"
#define MAX_LINES 40
static WCHAR lines[MAX_LINES][160];
static int count,top,width,height;
static HWND window;
static HBRUSH brush;
static void zero(void *p,UINT n){unsigned char *b=p;while(n--)*b++=0;}
static void append(WCHAR *s,const WCHAR *v){int n=0;while(s[n])n++;while(*v&&n<158)s[n++]=*v++;s[n]=0;}
static void number(WCHAR *s,DWORD v){WCHAR b[12];int n=0;do{b[n++]=(WCHAR)('0'+v%10);v/=10;}while(v);while(n){WCHAR a[2]={b[--n],0};append(s,a);}}
static WCHAR *line(const WCHAR *s){WCHAR *r=lines[count++];r[0]=0;append(r,s);return r;}
struct Version {DWORD size,major,minor,build,platform;WCHAR csd[128];};
struct Api {const WCHAR *label,*name;};
static const struct Api wlan[]={
{L"GetPowerStatus",L"?WLAN_GetPowerStatus@@YAHPAH@Z"},
{L"GetConnectStatus",L"?WLAN_GetConnectStatus@@YAHPAHPAG@Z"},
{L"GetLastError",L"?WLAN_GetLastError@@YAIXZ"},
{L"PowerOn",L"?WLAN_PowerOn@@YAHXZ"},
{L"Disconnect",L"?WLAN_Disconnect@@YAHXZ"},
{L"ConnectCancel",L"?WLAN_ConnectCancel@@YAHXZ"},
{L"Connect",L"?WLAN_Connect@@YAHPBGW4_NDIS_802_11_NETWORK_INFRASTRUCTURE@@W4_NDIS_802_11_AUTHENTICATION_MODE@@W4_NDIS_802_11_WEP_STATUS@@K0K@Z"},
{L"SetIPConfig",L"?WLAN_SetIPConfig@@YAHHPBG0000@Z"},
{L"GetIPStatus",L"?WLAN_GetIPStatus@@YAHPAG0000@Z"}};
static const struct Api db[]={
{L"DB GetInstance",L"?GetInstance@CWiFiSettingDB@@SA?AW4SD_RESULT@@PAPAV1@@Z"},
{L"DB GetNetCfgList",L"?GetNetCfgList@CWiFiSettingDB@@QBAABUtagNetCfgList@@XZ"},
{L"DB Shutdown",L"?Shutdown@CWiFiSettingDB@@SA?AW4SD_RESULT@@XZ"}};
static const struct Api helper[]={
{L"PmcCreateMediaLibrary",L"PmcCreateMediaLibrary"},{L"mlHelper_Init",L"mlHelper_Init"},
{L"FindOrCreateItem",L"FindOrCreateItem"},{L"GenerateUniqueURL",L"GenerateUniqueURL"},
{L"SetMtpItemAttribute",L"SetMtpItemAttribute"},{L"AdjustItemForMtp",L"AdjustItemForMtp"}};
static const struct Api usb[]={{L"Init",L"Init"},{L"Deinit",L"Deinit"}};
static void inspect(const WCHAR *path,const struct Api *apis,int n){
HANDLE dll=LoadLibraryW(path);DWORD err=dll?0:GetLastError();const WCHAR *name=path;for(const WCHAR *q=path;*q;q++)if(*q==92)name=q+1;WCHAR *r=line(name);
if(dll)append(r,L" loaded");else{append(r,L" load error ");number(r,err);}
for(int i=0;i<n;i++){void *p=dll?GetProcAddressW(dll,apis[i].name):NULL;DWORD e=p?0:(dll?GetLastError():err);r=line(L"  ");append(r,apis[i].label);if(p)append(r,L": present");else{append(r,L": missing ");number(r,e);}}
if(dll)FreeLibrary(dll);
}
void refresh(void){
count=0;top=0;WCHAR *r;struct Version v;zero(&v,sizeof(v));v.size=sizeof(v);
HANDLE core=GetModuleHandleW(L"coredll.dll");
BOOL (*getVersion)(struct Version *)=(BOOL(*)(struct Version *))GetProcAddressW(core,L"GetVersionExW");
if(getVersion&&getVersion(&v)){r=line(L"CE ");number(r,v.major);append(r,L".");number(r,v.minor);append(r,L" build ");number(r,v.build);}else{DWORD e=GetLastError();r=line(L"GetVersionExW error ");number(r,e);}
inspect(L"\\Windows\\WLANLib.dll",wlan,9);
inspect(L"\\Windows\\WiFiCommon.dll",db,3);
inspect(L"\\Windows\\mlHelper.dll",helper,6);
inspect(L"\\Windows\\mtpusbfn.dll",usb,2);
line(L"Exports checked; no API invoked.");
}
static void draw(HDC dc){RECT r={4,3,width-4,22};SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(0,0,0));SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));DrawTextW(dc,L"CompatInfo - Up/Down scroll",-1,&r,DT_SINGLELINE);int visible=(height-53)/18;for(int i=0;i<visible&&top+i<count;i++){r.left=4;r.right=width-4;r.top=25+i*18;r.bottom=r.top+18;DrawTextW(dc,lines[top+i],-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS);}r.top=height-25;r.bottom=height-3;DrawTextW(dc,L"OK refresh; Back/Play exit",-1,&r,DT_SINGLELINE);}
LRESULT proc(HWND h,UINT msg,WPARAM key,LPARAM arg){
if(msg==WM_PAINT){PAINTSTRUCT p;HDC d=BeginPaint(h,&p);RECT r;GetClientRect(h,&r);FillRect(d,&r,brush);draw(d);EndPaint(h,&p);return 0;}
if(msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN){if(key==0x26){if(top>0)top--;}else if(key==0x28){int visible=(height-53)/18;if(visible<1)visible=1;if(top<count-visible)top++;}else if(key==VK_RETURN||key==VK_HOME||key==VK_LWIN||key==VK_RWIN||key==0x70){refresh();}else if(key==VK_BACK||key==VK_ESCAPE||key==VK_PLAY||key==VK_MEDIA_PLAY_PAUSE||key==0x73){DestroyWindow(h);return 0;}InvalidateRect(h,NULL,1);return 0;}
if(msg==WM_CLOSE){DestroyWindow(h);return 0;}if(msg==WM_DESTROY){PostQuitMessage(0);return 0;}return DefWindowProcW(h,msg,key,arg);
}
void entry(void){HINSTANCE instance=GetModuleHandleW(NULL);width=GetSystemMetrics(0);height=GetSystemMetrics(1);if(width<120)width=240;if(height<100)height=320;brush=CreateSolidBrush(RGB(255,255,255));WNDCLASSW c;zero(&c,sizeof(c));c.lpfnWndProc=proc;c.hInstance=instance;c.hbrBackground=brush;c.lpszClassName=L"CompatInfoClass";RegisterClassW(&c);refresh();window=CreateWindowExW(0,c.lpszClassName,L"CompatInfo",0x80000000,0,0,width,height,NULL,NULL,instance,NULL);if(!window){DeleteObject(brush);ExitThread(1);return;}ShowWindow(window,5);SetForegroundWindow(window);SetFocus(window);UpdateWindow(window);MSG m;while(GetMessageW(&m,NULL,0,0)>0){TranslateMessage(&m);DispatchMessageW(&m);}DeleteObject(brush);ExitThread(0);}
