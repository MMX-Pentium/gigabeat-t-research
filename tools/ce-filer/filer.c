/* Key-only file browser for gigabeat T / Windows CE 5 ARM.
   ASCII UI avoids assuming that a Japanese font exists in the firmware.
   Mutation commands are explicit menu actions; overwrite is refused. */
#include "ce_abi.h"
#define MAX_ITEMS 512
#define PATH_CAP 260
typedef struct { WCHAR name[PATH_CAP]; DWORD attr,sizeLo,sizeHi; } ITEM;
static ITEM items[MAX_ITEMS];
static CE_FIND_DATA findData;
static int count,selected,first,rows=8,truncated,menu,menuItem,details;
static WCHAR path[PATH_CAP]=L"\\Hard Disk2\\firmware";
static WCHAR status[128]=L"OK: open/run | Back: up";
static WCHAR keyStatus[64]=L"Key: --";
static HWND window;
static int bootState;
static HBRUSH background,highlight;
static const WCHAR *menuNames[]={L"Refresh",L"Parent directory",L"Properties",L"Run selected EXE",L"Copy file",L"Paste file (no overwrite)",L"Rename",L"Delete (confirm)",L"Exit filer"};
#define MENU_COUNT 9
static WCHAR clipboard[PATH_CAP],clipboardName[PATH_CAP],operationPath[PATH_CAP],editName[PATH_CAP];
static int editing,editKey,deleteConfirm,deleteYes;
static const WCHAR keyboard[]=L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-. ()";
#define KEY_CHARS ((int)(sizeof(keyboard)/sizeof(keyboard[0]))-1)
#define KEY_TOTAL (KEY_CHARS+3)
#define KEY_COLS 10
static unsigned len(const WCHAR *s) { unsigned n=0; while(s[n]) ++n; return n; }
static void copy(WCHAR *d,const WCHAR *s,unsigned cap) { unsigned i=0; if(!cap)return; while(s[i]&&i+1<cap){d[i]=s[i];++i;}d[i]=0; }
static void append(WCHAR *d,const WCHAR *s,unsigned cap) { unsigned n=len(d); if(n<cap)copy(d+n,s,cap-n); }
static WCHAR lower(WCHAR c) { return c>='A'&&c<='Z'?c+32:c; }
static int compare(const WCHAR *a,const WCHAR *b) { while(*a&&lower(*a)==lower(*b)){++a;++b;}return (int)lower(*a)-(int)lower(*b); }
static void number(WCHAR *d,DWORD v) { WCHAR tmp[12]; unsigned n=0,i=0; do{tmp[n++]=(WCHAR)('0'+v%10);v/=10;}while(v);while(n)d[i++]=tmp[--n];d[i]=0; }
static void fileSize(WCHAR *d,DWORD hi,DWORD lo) { WCHAR tmp[21];unsigned n=0,i=0;int bit;DWORD qHi,qLo,rem;
    do{qHi=0;qLo=0;rem=0;for(bit=31;bit>=0;--bit){rem=(rem<<1)|((hi>>bit)&1);if(rem>=10){rem-=10;qHi|=1UL<<bit;}}
        for(bit=31;bit>=0;--bit){rem=(rem<<1)|((lo>>bit)&1);if(rem>=10){rem-=10;qLo|=1UL<<bit;}}
        tmp[n++]=(WCHAR)('0'+rem);hi=qHi;lo=qLo;}while(hi||lo);while(n)d[i++]=tmp[--n];d[i]=0;
}
static void hex(WCHAR *d,DWORD v) { static const WCHAR digits[]=L"0123456789ABCDEF"; int i;d[0]='0';d[1]='x';for(i=0;i<8;++i)d[i+2]=digits[(v>>(28-i*4))&15];d[10]=0; }
static void setError(const WCHAR *operation,DWORD error) { WCHAR n[12];copy(status,operation,128);append(status,L": error ",128);number(n,error);append(status,n,128); }
/* tsbFRUP deletes the loaded CEScript before launching us. Publish the next one
   only after a complete write; leave any other already-installed script intact. */
static void restoreBootScript(void) {
    static const WCHAR target[]=L"\\Hard Disk2\\firmware\\CEScript";
    static const WCHAR temporary[]=L"\\Hard Disk2\\firmware\\KeyFiler.CEScript.tmp";
    static const char script[]="AC_OFFLINE_FRUP_START\r\napp:\\Hard Disk2\\firmware\\KeyFiler.exe\r\n";
    HANDLE file;DWORD done=0,written,error=0,total=sizeof(script)-1;
    bootState=0;
    if(GetFileAttributesW(target)!=0xffffffffUL){bootState=2;copy(status,L"Existing CEScript kept; not replaced",128);return;}
    error=GetLastError();if(error!=2&&error!=3){setError(L"Next boot check",error);return;}
    error=0;
    file=CreateFileW(temporary,0x40000000UL,0,NULL,2,0x80,NULL);
    if(file==INVALID_HANDLE_VALUE||!file){setError(L"Next boot create",GetLastError());return;}
    while(done<total){written=0;if(!WriteFile(file,script+done,total-done,&written,NULL)){error=GetLastError();if(!error)error=29;break;}
        if(!written||written>total-done){error=29;break;}done+=written;}
    if(!error&&!FlushFileBuffers(file)){error=GetLastError();if(!error)error=29;}
    if(!CloseHandle(file)&&!error){error=GetLastError();if(!error)error=29;}
    if(error){DeleteFileW(temporary);setError(L"Next boot write",error);return;}
    if(!MoveFileW(temporary,target)){error=GetLastError();DeleteFileW(temporary);setError(L"Next boot publish",error);return;}
    bootState=1;copy(status,L"Next boot: CEScript restored",128);
}
static BOOL join(WCHAR *d,const WCHAR *name) { unsigned p=len(path),n=len(name);unsigned slash=(p>1);if(p+slash+n>=PATH_CAP){copy(status,L"Path too long (limit: 259 chars)",128);return 0;}copy(d,path,PATH_CAP);if(slash)append(d,L"\\",PATH_CAP);append(d,name,PATH_CAP);return 1; }
static void keepVisible(void) { if(selected<first)first=selected;if(selected>=first+rows)first=selected-rows+1;if(first<0)first=0; }
static void refresh(void) {
    WCHAR pattern[PATH_CAP];HANDLE search;DWORD terminal=0;int i,j;
    count=0;selected=0;first=0;truncated=0;details=0;
    if(!join(pattern,L"*"))return;
    search=FindFirstFileW(pattern,&findData);
    if(search==INVALID_HANDLE_VALUE){DWORD e=GetLastError();if(e==2||e==18)copy(status,L"Empty directory",128);else setError(L"List",e);return;}
    do {
        if(!compare(findData.cFileName,L".")||!compare(findData.cFileName,L".."))continue;
        if(count==MAX_ITEMS){truncated=1;break;}
        copy(items[count].name,findData.cFileName,PATH_CAP);
        items[count].attr=findData.dwFileAttributes;items[count].sizeLo=findData.nFileSizeLow;items[count].sizeHi=findData.nFileSizeHigh;++count;
    }while(FindNextFileW(search,&findData));
    if(!truncated)terminal=GetLastError();FindClose(search);
    /* Sort indices in-place with a single temporary row; directories first. */
    for(i=1;i<count;++i){ITEM temp=items[i];j=i;while(j>0){int ad=(items[j-1].attr&16)!=0,bd=(temp.attr&16)!=0;
        if(ad>bd||(ad==bd&&compare(items[j-1].name,temp.name)<=0))break;items[j]=items[j-1];--j;}items[j]=temp;}
    if(terminal!=18&&terminal!=0)setError(L"List incomplete",terminal);
    else copy(status,truncated?L"First 512 entries only":L"OK: open/run | Win: menu | Play: refresh",128);
}
static void parent(void) { unsigned n=len(path);if(n<=1){copy(status,L"Already at root",128);return;}while(n>1&&path[n-1]!='\\')--n;if(n>1)--n;path[n]=0;refresh(); }
static BOOL executable(const WCHAR *s) { unsigned n=len(s);return n>=4&&!compare(s+n-4,L".exe"); }
static void runSelected(void) {
    WCHAR full[PATH_CAP];PROCESS_INFORMATION pi={0};
    if(!count){copy(status,L"No selection",128);return;}
    if(items[selected].attr&16){copy(status,L"Select an EXE file",128);return;}
    if(!executable(items[selected].name)){copy(status,L"Only .exe can be launched",128);return;}
    if(!join(full,items[selected].name))return;
    if(!CreateProcessW(full,NULL,NULL,NULL,0,0,NULL,NULL,NULL,&pi)){setError(L"Run",GetLastError());return;}
    if(pi.hThread)CloseHandle(pi.hThread);if(pi.hProcess)CloseHandle(pi.hProcess);
    copy(status,L"Started. Return from app to resume filer.",128);
}
static void openSelected(void) { WCHAR full[PATH_CAP];if(!count)return;if(!(items[selected].attr&16)){runSelected();return;}if(join(full,items[selected].name)){copy(path,full,PATH_CAP);refresh();} }
static BOOL writableObject(const WCHAR *full) {
    DWORD attrs=GetFileAttributesW(full);if(attrs==0xffffffffUL){setError(L"Attributes",GetLastError());return 0;}
    if(attrs&(1|0x40)){copy(status,L"Read-only / ROM object: operation refused",128);return 0;}return 1;
}
static BOOL selectedPath(WCHAR *full) { if(!count){copy(status,L"No selection",128);return 0;}return join(full,items[selected].name); }
static void copySelected(void) {
    if(!count){copy(status,L"No selection",128);return;}
    if(items[selected].attr&16){copy(status,L"Directory copy is not supported",128);return;}
    if(!join(clipboard,items[selected].name))return;copy(clipboardName,items[selected].name,PATH_CAP);
    copy(status,L"Copied path. Choose destination, then Paste.",128);
}
static void paste(void) {
    WCHAR target[PATH_CAP];if(!clipboard[0]){copy(status,L"Clipboard empty: use Copy file first",128);return;}
    if(!join(target,clipboardName)||!writableObject(path))return;
    copy(status,L"Copying file...",128);InvalidateRect(window,NULL,0);UpdateWindow(window);
    if(!CopyFileW(clipboard,target,1)){setError(L"Copy (no overwrite)",GetLastError());return;}
    refresh();copy(status,L"File copied successfully",128);
}
static void startRename(void) {
    if(!selectedPath(operationPath)||!writableObject(operationPath))return;
    copy(editName,items[selected].name,PATH_CAP);editing=1;editKey=0;
    copy(status,L"OK: type | Back: erase | Play: save | Win: cancel",128);
}
static void finishRename(void) {
    WCHAR target[PATH_CAP];if(!editName[0]||!compare(editName,L".")||!compare(editName,L"..")){copy(status,L"Choose a valid nonempty name",128);return;}
    if(!writableObject(operationPath)||!writableObject(path))return;
    if(!join(target,editName))return;
    if(!compare(target,operationPath)){editing=0;copy(status,L"Name unchanged",128);return;}
    if(GetFileAttributesW(target)!=0xffffffffUL){copy(status,L"Target already exists: overwrite refused",128);return;}
    if(!MoveFileW(operationPath,target)){setError(L"Rename",GetLastError());return;}
    editing=0;refresh();copy(status,L"Renamed successfully",128);
}
static void startDelete(void) {
    if(!selectedPath(operationPath)||!writableObject(operationPath))return;
    deleteConfirm=1;deleteYes=0;copy(status,L"Delete permanently? Default: No",128);
}
static void finishDelete(void) {
    DWORD attrs;deleteConfirm=0;if(!deleteYes){copy(status,L"Delete cancelled",128);return;}
    if(!writableObject(operationPath))return;attrs=GetFileAttributesW(operationPath);
    if(!((attrs&16)?RemoveDirectoryW(operationPath):DeleteFileW(operationPath))){setError(L"Delete (directory must be empty)",GetLastError());return;}
    refresh();copy(status,L"Deleted successfully",128);
}
static void text(HDC dc,int y,const WCHAR *s,int right,COLORREF color) { RECT r={4,y,right-4,y+20};SetTextColor(dc,color);DrawTextW(dc,s,-1,&r,DT_LEFT|DT_SINGLELINE|DT_END_ELLIPSIS); }
static void paint(HWND hwnd) {
    PAINTSTRUCT ps;RECT r;HDC dc=BeginPaint(hwnd,&ps);HANDLE oldFont;int width,height,i,y;WCHAR line[300],n[12];
    GetClientRect(hwnd,&r);width=r.right;height=r.bottom;FillRect(dc,&r,background);SetBkMode(dc,TRANSPARENT);oldFont=SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));
    rows=(height-112)/20;if(rows<1)rows=1;keepVisible();
    text(dc,2,bootState==1?L"Key Filer | next boot: ready":bootState==2?L"Key Filer | CEScript exists":L"Key Filer | boot script ERROR",width,RGB(220,240,255));text(dc,22,path,width,RGB(180,220,255));
    if(editing){int cell=width/KEY_COLS;int keyRows=(height-160)/20;int firstKeyRow;RECT k;WCHAR label[3];
        if(keyRows<1)keyRows=1;firstKeyRow=editKey/KEY_COLS>=keyRows?editKey/KEY_COLS-keyRows+1:0;
        text(dc,44,L"Rename (Play: save / Win: cancel)",width,RGB(255,220,120));text(dc,64,editName,width,RGB(255,255,255));
        for(i=firstKeyRow*KEY_COLS;i<KEY_TOTAL&&i<(firstKeyRow+keyRows)*KEY_COLS;++i){k.left=(i%KEY_COLS)*cell;k.right=k.left+cell;k.top=88+(i/KEY_COLS-firstKeyRow)*20;k.bottom=k.top+20;
            if(i==editKey)FillRect(dc,&k,highlight);SetTextColor(dc,RGB(255,255,255));
            if(i<KEY_CHARS){label[0]=keyboard[i]==' '?0xb7:keyboard[i];label[1]=0;DrawTextW(dc,label,-1,&k,DT_LEFT|DT_SINGLELINE);}
            else DrawTextW(dc,i==KEY_CHARS?L"OK":i==KEY_CHARS+1?L"X":L"BS",-1,&k,DT_LEFT|DT_SINGLELINE);}}
    else if(deleteConfirm){text(dc,44,L"PERMANENT DELETE",width,RGB(255,140,120));text(dc,64,operationPath,width,RGB(255,255,255));
        text(dc,104,deleteYes?L"   No       [YES]":L"  [No]       Yes",width,RGB(255,220,120));text(dc,124,L"Left/Right: choose | OK: confirm",width,RGB(255,255,255));text(dc,144,L"Back/Win: cancel",width,RGB(255,255,255));}
    else if(menu){int menuRows=rows>1?rows-1:1;int start=menuItem>=menuRows?menuItem-menuRows+1:0;text(dc,44,L"Menu (OK choose, Back cancel)",width,RGB(255,220,120));for(i=start;i<MENU_COUNT&&i<start+menuRows;++i){y=64+(i-start)*20;if(i==menuItem){RECT h={0,y,width,y+20};FillRect(dc,&h,highlight);}text(dc,y,menuNames[i],width,RGB(255,255,255));}}
    else if(details&&count){WCHAR bytes[21];ITEM *it=&items[selected];text(dc,44,it->name,width,RGB(255,255,255));copy(line,L"Attributes: ",300);hex(n,it->attr);append(line,n,300);text(dc,64,line,width,RGB(255,255,255));copy(line,L"Size: ",300);fileSize(bytes,it->sizeHi,it->sizeLo);append(line,bytes,300);append(line,L" bytes",300);text(dc,84,line,width,RGB(255,255,255));text(dc,124,L"Back / OK: close properties",width,RGB(255,220,120));}
    else {for(i=first;i<count&&i<first+rows;++i){y=44+(i-first)*20;if(i==selected){RECT h={0,y,width,y+20};FillRect(dc,&h,highlight);}copy(line,(items[i].attr&16)?L"[D] ":L"    ",300);append(line,items[i].name,300);text(dc,y,line,width,RGB(255,255,255));}}
    copy(line,L"Item ",300);number(n,count?selected+1:0);append(line,n,300);append(line,L" / ",300);number(n,count);append(line,n,300);if(truncated)append(line,L" (limited)",300);
    text(dc,height-64,line,width,RGB(180,220,255));text(dc,height-44,keyStatus,width,RGB(180,220,255));text(dc,height-24,status,width,RGB(255,220,120));
    if(oldFont)SelectObject(dc,oldFont);EndPaint(hwnd,&ps);
}
static void key(DWORD vk,UINT message) {
    WCHAR n[12];copy(keyStatus,message==WM_HOTKEY?L"Hotkey: ":L"Key: ",64);hex(n,vk);append(keyStatus,n,64);
    if(editing){unsigned length=len(editName);
        if(vk==VK_LEFT&&editKey>0)--editKey;else if(vk==VK_RIGHT&&editKey+1<KEY_TOTAL)++editKey;
        else if(vk==VK_UP&&editKey>=KEY_COLS)editKey-=KEY_COLS;else if(vk==VK_DOWN&&editKey+KEY_COLS<KEY_TOTAL)editKey+=KEY_COLS;
        else if(vk==VK_BACK){if(length)editName[length-1]=0;}
        else if(vk==VK_ESCAPE||vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN){editing=0;copy(status,L"Rename cancelled",128);}
        else if(vk==VK_PLAY||vk==VK_MEDIA_PLAY_PAUSE)finishRename();
        else if(vk==VK_RETURN){if(editKey==KEY_CHARS)finishRename();else if(editKey==KEY_CHARS+1){editing=0;copy(status,L"Rename cancelled",128);}else if(editKey==KEY_CHARS+2){if(length)editName[length-1]=0;}else if(length+1<PATH_CAP){editName[length]=keyboard[editKey];editName[length+1]=0;}}
    }
    else if(deleteConfirm){if(vk==VK_LEFT||vk==VK_UP)deleteYes=0;else if(vk==VK_RIGHT||vk==VK_DOWN)deleteYes=1;
        else if(vk==VK_RETURN)finishDelete();else if(vk==VK_BACK||vk==VK_ESCAPE||vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN){deleteConfirm=0;copy(status,L"Delete cancelled",128);}}
    else if(details){if(vk==VK_BACK||vk==VK_ESCAPE||vk==VK_RETURN||vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN)details=0;}
    else if(menu){if(vk==VK_UP&&menuItem>0)--menuItem;else if(vk==VK_DOWN&&menuItem<MENU_COUNT-1)++menuItem;else if(vk==VK_BACK||vk==VK_ESCAPE||vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN)menu=0;
        else if(vk==VK_RETURN){menu=0;switch(menuItem){case 0:refresh();break;case 1:parent();break;case 2:details=count!=0;break;case 3:runSelected();break;case 4:copySelected();break;case 5:paste();break;case 6:startRename();break;case 7:startDelete();break;case 8:DestroyWindow(window);return;}}}
    else switch(vk){case VK_UP:if(selected>0)--selected;else {menu=1;menuItem=0;}break;case VK_DOWN:if(selected+1<count)++selected;break;
        case VK_LEFT:selected-=rows;if(selected<0)selected=0;break;case VK_RIGHT:selected+=rows;if(selected>=count)selected=count?count-1:0;break;
        case VK_RETURN:openSelected();break;case VK_BACK:case VK_ESCAPE:parent();break;
        case VK_HOME:case VK_LWIN:case VK_RWIN:menu=1;menuItem=0;break;case VK_PLAY:case VK_MEDIA_PLAY_PAUSE:refresh();break;
        /* F1-F4 and standard F5 offer fallback when hardware reports application keys. */
        case 0x70:menu=1;menuItem=0;break;case 0x71:parent();break;case 0x72:openSelected();break;case 0x73:case 0x74:refresh();break;
    }
    keepVisible();InvalidateRect(window,NULL,0);
}
static LRESULT procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg){case WM_PAINT:paint(hwnd);return 0;case WM_KEYDOWN:case WM_SYSKEYDOWN:key(wp,msg);return 0;
        case WM_HOTKEY:key(((DWORD)lp>>16)&0xffff,msg);return 0;
        case WM_ACTIVATE:if((wp&0xffff)!=0)SetFocus(hwnd);return 0;
        case WM_CLOSE:DestroyWindow(hwnd);return 0;
        case WM_DESTROY:PostQuitMessage(0);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void entry(void) {
    static const WCHAR cls[]=L"GigabeatKeyFiler";WNDCLASSW wc={0};MSG msg;int result;
    background=CreateSolidBrush(RGB(18,24,32));highlight=CreateSolidBrush(RGB(35,85,145));
    wc.lpfnWndProc=procedure;wc.hInstance=GetModuleHandleW(NULL);wc.lpszClassName=cls;
    if(!RegisterClassW(&wc))ExitThread(GetLastError());
    window=CreateWindowExW(0,cls,L"Gigabeat Key Filer",0x80000000UL|0x10000000UL,0,0,GetSystemMetrics(0),GetSystemMetrics(1),NULL,NULL,wc.hInstance,NULL);
    if(!window)ExitThread(GetLastError());refresh();restoreBootScript();ShowWindow(window,5);SetForegroundWindow(window);SetFocus(window);UpdateWindow(window);
    while((result=GetMessageW(&msg,NULL,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    if(background)DeleteObject(background);if(highlight)DeleteObject(highlight);ExitThread(result<0?GetLastError():0);
}
