/* Key-only registry editor for gigabeat T / Windows CE 5.0 ARM.
   Same interaction model as KeyFiler.exe: arrows, OK, Back, Windows, Play.
   .reg import and export run on-device through coredll registry calls.
   ASCII UI avoids assuming that a Japanese font exists in the firmware. */
#include "ce_abi.h"

#define MAX_ITEMS 512
#define PATH_CAP 260
#define NAME_CAP 260
#define PREVIEW 40
#define DATA_CAP 65536
#define LINE_CAP 16384
#define RAW_CAP 8192
#define TEXT_CAP 1024
#define BIN_CAP 128
#define KEY_DEPTH 16
#define MENU_COUNT 12
#define KEY_COLS 10

#define K_SUBKEY 0
#define K_VALUE 1

#define M_VIEW 0
#define M_MENU 1
#define M_EDIT 2
#define M_CONFIRM 3
#define M_CHOOSE 4
#define M_PICK 5
#define M_INFO 6

#define A_DATA 0
#define A_NEW_KEY 1
#define A_NEW_VALUE_NAME 2
#define A_NEW_VALUE_DATA 3

#define F_DELETE_KEY 1
#define F_DELETE_VALUE 2
#define F_IMPORT 3

#define C_TYPE 1

#define P_IMPORT 1
#define P_EXPORT_KEY 2
#define P_EXPORT_ALL 3

typedef struct { WCHAR name[NAME_CAP]; DWORD kind,type,size; BYTE preview[PREVIEW]; } ITEM;

static ITEM items[MAX_ITEMS];
static CE_FIND_DATA findData;
static int count,selected,first,rows=8,truncated;
static int curRoot=-1;
static WCHAR curPath[PATH_CAP]={0};
static WCHAR statusText[192]=L"OK: open | Back: up | Win: menu";
static WCHAR keyStatus[64]=L"Key: --";
static HWND window;
static int bootState;
static HBRUSH background,highlight;

static const HKEY rootKeys[4]={HKEY_CLASSES_ROOT,HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE,HKEY_USERS};
static const WCHAR *rootNames[4]={L"HKEY_CLASSES_ROOT",L"HKEY_CURRENT_USER",L"HKEY_LOCAL_MACHINE",L"HKEY_USERS"};

static int mode=M_VIEW;
static const WCHAR *menuNames[MENU_COUNT]={L"Refresh",L"Parent key",L"New subkey",L"New value",L"Edit value",
    L"Delete key/value",L"Import .reg file",L"Export this key (.reg)",L"Export all keys (.reg)",
    L"Make next boot: RegEdit",L"Launch Key Filer",L"Exit reg editor"};
static int menuItem;

static int editMode,editAction,editKey,editKeyChars;
static const WCHAR *editKeys;
static WCHAR editBuf[TEXT_CAP];
static DWORD editType;
static WCHAR editTarget[NAME_CAP];
static DWORD newType;
static WCHAR newName[NAME_CAP];

static WCHAR confirmTitle[64],confirmBody[PATH_CAP],confirmHint[96];
static int confirmYes,confirmAction;

static const WCHAR *chooseLabels[8];
static int chooseCount,chooseIndex,chooseAction;
static const WCHAR *typeLabels[4]={L"REG_SZ  text",L"REG_EXPAND_SZ  text",L"REG_DWORD  hex 32-bit",L"REG_BINARY  hex bytes"};
static const DWORD typeValues[4]={REG_SZ,REG_EXPAND_SZ,REG_DWORD,REG_BINARY};

static WCHAR pickDir[PATH_CAP];
static WCHAR pickFile[NAME_CAP];
static int pickRole,pickUseRow=-1;

static WCHAR infoLine[4][96];
static int infoCount;

static WCHAR valueBuf[DATA_CAP/2];
static WCHAR lineBuf[LINE_CAP];
static unsigned lineLen;

typedef struct { HANDLE file; int utf16,eof,error; BYTE raw[RAW_CAP]; DWORD rawLen,rawPos; } READER;
static READER reader;

typedef struct { HANDLE file; BYTE buf[1024]; DWORD used; int error; } WRITER;
static WRITER writer;

static int importKeys,importValues,importErrors;
static WCHAR importFirstError[96];
static HANDLE importHandle;
static int importOpen;

/* forward declarations */
static void refresh(void);
static void startEditor(int hexKeys,int action);
static void startEditValue(void);
static void startDelete(void);
static void beginChoose(int action);
static void pickerStart(int role);
static void launchFiler(void);
static void runImport(void);
static DWORD currentEditType(void);

static unsigned len(const WCHAR *s) { unsigned n=0; while(s[n])++n; return n; }
static void copy(WCHAR *d,const WCHAR *s,unsigned cap) { unsigned i=0; if(!cap)return; while(s[i]&&i+1<cap){d[i]=s[i];++i;} d[i]=0; }
static void append(WCHAR *d,const WCHAR *s,unsigned cap) { unsigned n=len(d); if(n<cap)copy(d+n,s,cap-n); }
static void appendChar(WCHAR *d,WCHAR c,unsigned cap) { unsigned n=len(d); if(n+1<cap){d[n]=c;d[n+1]=0;} }
static int compare(const WCHAR *a,const WCHAR *b) { while(*a&&*a==*b){++a;++b;} return (int)*a-(int)*b; }
static void number(WCHAR *d,DWORD v) { WCHAR tmp[12]; unsigned n=0,i=0; do{tmp[n++]=(WCHAR)('0'+v%10);v/=10;}while(v); while(n)d[i++]=tmp[--n]; d[i]=0; }
static void hexValue(WCHAR *d,DWORD v) { static const WCHAR x[]=L"0123456789ABCDEF"; int i; d[0]='0'; d[1]='x';
    for(i=0;i<8;++i)d[i+2]=x[(v>>(28-i*4))&15]; d[10]=0; }
static void hexByte(WCHAR *d,BYTE b) { static const WCHAR x[]=L"0123456789ABCDEF"; d[0]=x[b>>4]; d[1]=x[b&15]; d[2]=0; }
static WCHAR lower(WCHAR c) { return c>='A'&&c<='Z'?(WCHAR)(c+32):c; }
static int prefixEq(const WCHAR *s,const WCHAR *p) { while(*p){ if(lower(*s)!=lower(*p))return 0; ++s; ++p; } return 1; }
static int hasChar(const WCHAR *s,WCHAR c) { while(*s){ if(*s==c)return 1; ++s; } return 0; }
static void setError(const WCHAR *operation,LONG code) { WCHAR n[12]; copy(statusText,operation,192); append(statusText,L": error ",192); number(n,(DWORD)code); append(statusText,n,192); }

/* tsbFRUP deletes the loaded CEScript before launching this app. Publish the
   next one only after a complete write; leave any other installed script intact. */
static const char bootScriptText[]="AC_OFFLINE_FRUP_START\r\napp:\\Hard Disk2\\firmware\\RegEdit.exe\r\n";
static void writeBootScript(int force) {
    static const WCHAR target[]=L"\\Hard Disk2\\firmware\\CEScript";
    static const WCHAR temporary[]=L"\\Hard Disk2\\firmware\\RegEdit.CEScript.tmp";
    HANDLE file; DWORD done=0,written,error=0,total=(DWORD)(sizeof(bootScriptText)-1);
    bootState=0;
    if(!force&&GetFileAttributesW(target)!=0xffffffffUL){bootState=2;copy(statusText,L"Existing CEScript kept",192);return;}
    error=GetLastError();
    if(!force&&error!=2&&error!=3){setError(L"Next boot check",(LONG)error);return;}
    error=0;
    file=CreateFileW(temporary,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE||!file){setError(L"Next boot create",(LONG)GetLastError());return;}
    while(done<total){
        written=0;
        if(!WriteFile(file,bootScriptText+done,total-done,&written,NULL)){error=GetLastError();if(!error)error=29;break;}
        if(!written||written>total-done){error=29;break;}
        done+=written;
    }
    if(!error&&!FlushFileBuffers(file)){error=GetLastError();if(!error)error=29;}
    if(!error&&!CloseHandle(file)){error=GetLastError();if(!error)error=29;}
    if(error){DeleteFileW(temporary);setError(L"Next boot write",(LONG)error);return;}
    if(force)DeleteFileW(target);
    if(!MoveFileW(temporary,target)){error=GetLastError();DeleteFileW(temporary);setError(L"Next boot publish",(LONG)error);return;}
    bootState=1;copy(statusText,L"Next boot set to RegEdit",192);
}

static void currentFullPath(WCHAR *out,unsigned cap) {
    copy(out,L"",cap);
    if(curRoot<0){copy(out,L"Registry roots",cap);return;}
    copy(out,rootNames[curRoot],cap);
    if(curPath[0]){append(out,L"\\",cap);append(out,curPath,cap);}
}
static BOOL openCurrent(HKEY *out) {
    *out=NULL;
    if(curRoot<0)return 0;
    if(RegOpenKeyExW(rootKeys[curRoot],curPath[0]?curPath:NULL,0,0,out)!=0)return 0;
    return *out!=NULL;
}
static void keepVisible(void) {
    if(selected<first)first=selected;
    if(selected>=first+rows)first=selected-rows+1;
    if(first<0)first=0;
}
static void parent(void) {
    unsigned n;
    if(curRoot<0){copy(statusText,L"Already at roots",192);return;}
    n=len(curPath);
    if(!n){curRoot=-1;refresh();return;}
    while(n>0&&curPath[n-1]!='\\')--n;
    if(n>0)--n;
    curPath[n]=0;
    refresh();
}

static void refresh(void) {
    HKEY hk; DWORD index,nameLen,type,size; LONG r; int i;
    WCHAR name[NAME_CAP]; BYTE tiny[8];
    count=0;selected=0;first=0;truncated=0;
    if(curRoot<0){
        for(i=0;i<4;++i){
            copy(items[i].name,rootNames[i],NAME_CAP);
            items[i].kind=K_SUBKEY;items[i].type=0;items[i].size=0;
        }
        count=4;
        copy(statusText,L"Select a root key, then OK",192);
        return;
    }
    r=RegOpenKeyExW(rootKeys[curRoot],curPath[0]?curPath:NULL,0,0,&hk);
    if(r!=ERROR_SUCCESS){setError(L"Open key",r);return;}
    for(index=0;;++index){
        nameLen=NAME_CAP;
        r=RegEnumKeyExW(hk,index,name,&nameLen,NULL,NULL,NULL,NULL);
        if(r!=ERROR_SUCCESS){
            if(r!=ERROR_NO_MORE_ITEMS)truncated=1;
            break;
        }
        if(count>=MAX_ITEMS){truncated=1;break;}
        copy(items[count].name,name,NAME_CAP);
        items[count].kind=K_SUBKEY;items[count].type=0;items[count].size=0;
        ++count;
    }
    for(index=0;;++index){
        DWORD qsize,qtype; LONG qr;
        nameLen=NAME_CAP;size=sizeof(tiny);type=0;
        r=RegEnumValueW(hk,index,name,&nameLen,NULL,&type,tiny,&size);
        if(r!=ERROR_SUCCESS&&r!=ERROR_MORE_DATA){
            if(r!=ERROR_NO_MORE_ITEMS)truncated=1;
            break;
        }
        if(count>=MAX_ITEMS){truncated=1;break;}
        copy(items[count].name,name,NAME_CAP);
        items[count].kind=K_VALUE;items[count].type=type;items[count].size=size;
        for(i=0;i<PREVIEW;++i)items[count].preview[i]=0;
        qsize=PREVIEW;qtype=type;
        qr=RegQueryValueExW(hk,name[0]?name:NULL,NULL,&qtype,items[count].preview,&qsize);
        if(qr==ERROR_SUCCESS||qr==ERROR_MORE_DATA){items[count].type=qtype;items[count].size=qsize;}
        ++count;
    }
    RegCloseKey(hk);
    if(truncated)copy(statusText,L"List limited or incomplete",192);
    else copy(statusText,L"OK: open/edit | Back: up | Win: menu",192);
}

static void locationText(WCHAR *out,unsigned cap) { currentFullPath(out,cap); }

static const WCHAR *typeTag(DWORD type) {
    switch(type){
    case REG_SZ:return L"SZ ";
    case REG_EXPAND_SZ:return L"EXP";
    case REG_MULTI_SZ:return L"MSZ";
    case REG_BINARY:return L"BIN";
    case REG_DWORD:return L"DW ";
    default:return L"T??";
    }
}
static void typeTagLong(WCHAR *out,unsigned cap,DWORD type) {
    WCHAR t[8];
    if(type>0xff){copy(out,L"T???",cap);return;}
    hexByte(t,(BYTE)type);
    copy(out,L"T",cap);append(out,t,cap);
}
static void valuePreview(WCHAR *out,unsigned cap,const ITEM *it) {
    WCHAR t[12]; unsigned i,n;
    if(it->type==REG_DWORD){
        DWORD v=0;
        if(it->size>=4)v=(DWORD)it->preview[0]|((DWORD)it->preview[1]<<8)|((DWORD)it->preview[2]<<16)|((DWORD)it->preview[3]<<24);
        hexValue(t,v);append(out,t+2,cap);
        return;
    }
    if(it->type==REG_BINARY){
        n=it->size<PREVIEW?it->size:PREVIEW;
        for(i=0;i<n;++i){ if(i)append(out,L" ",cap); hexByte(t,it->preview[i]); append(out,t,cap); }
        if(it->size>PREVIEW)append(out,L"...",cap);
        return;
    }
    n=it->size/2;
    if(n>PREVIEW/2)n=PREVIEW/2;
    for(i=0;i<n;++i){
        WCHAR c=(WCHAR)(it->preview[i*2]|((WCHAR)it->preview[i*2+1]<<8));
        if(!c)break;
        if(c<0x20)c=L' ';
        if(c>=0x7f)c=L'.';
        appendChar(out,c,cap);
    }
    if(it->size>PREVIEW)append(out,L"...",cap);
}
static void itemText(WCHAR *out,unsigned cap,const ITEM *it) {
    WCHAR t[8];
    copy(out,L"",cap);
    if(it->kind==K_SUBKEY){append(out,L"[K] ",cap);append(out,it->name,cap);return;}
    if(it->type==REG_SZ||it->type==REG_EXPAND_SZ||it->type==REG_MULTI_SZ||it->type==REG_BINARY||it->type==REG_DWORD)append(out,typeTag(it->type),cap);
    else {typeTagLong(t,8,it->type);copy(out,t,cap);}
    append(out,L" ",cap);
    append(out,it->name[0]?it->name:L"(Default)",cap);
    append(out,L" = ",cap);
    valuePreview(out,cap,it);
}
static void pickerText(WCHAR *out,unsigned cap,const ITEM *it) {
    copy(out,L"",cap);
    if(it->kind==K_SUBKEY)append(out,L"[D] ",cap);
    else append(out,L"    ",cap);
    append(out,it->name,cap);
    if(it->kind==K_VALUE){
        WCHAR n[12];
        append(out,L"  (",cap);number(n,it->size);append(out,n,cap);append(out,L")",cap);
    }
}

static void startMenu(void) { menuItem=0; mode=M_MENU; }
static void beginChoose(int action) {
    chooseAction=action;chooseIndex=0;
    if(action==C_TYPE){unsigned i;for(i=0;i<4;++i)chooseLabels[i]=typeLabels[i];chooseCount=4;}
    else chooseCount=0;
    mode=M_CHOOSE;
}

static void startEditor(int hexKeys,int action) {
    editMode=hexKeys;editAction=action;editKey=0;
    editKeys=hexKeys?L"0123456789ABCDEF":L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-. ()";
    editKeyChars=(int)len(editKeys);
    mode=M_EDIT;
}
static unsigned editLimit(void) {
    if(editMode==0||editAction==A_NEW_KEY||editAction==A_NEW_VALUE_NAME)return TEXT_CAP-1;
    if(currentEditType()==REG_DWORD)return 8;
    return BIN_CAP*2;
}

static void startEditValue(void) {
    HKEY hk; DWORD type=0,size=DATA_CAP; LONG r; ITEM *it; unsigned i,n;
    if(!count){copy(statusText,L"No selection",192);return;}
    it=&items[selected];
    if(it->kind!=K_VALUE){copy(statusText,L"Select a value, not a key",192);return;}
    if(!openCurrent(&hk)){copy(statusText,L"Cannot open current key",192);return;}
    r=RegQueryValueExW(hk,it->name[0]?it->name:NULL,NULL,&type,(BYTE *)valueBuf,&size);
    RegCloseKey(hk);
    if(r==ERROR_MORE_DATA){copy(statusText,L"Value too large to edit here",192);return;}
    if(r!=ERROR_SUCCESS){setError(L"Read value",r);return;}
    editBuf[0]=0;
    if(type==REG_SZ||type==REG_EXPAND_SZ){
        n=size/2;
        if(n&&valueBuf[n-1]==0)--n;
        if(n>TEXT_CAP-1)n=TEXT_CAP-1;
        for(i=0;i<n;++i)editBuf[i]=valueBuf[i];
        editBuf[n]=0;
        editType=type;copy(editTarget,it->name,NAME_CAP);
        startEditor(0,A_DATA);
        copy(statusText,L"Text editor. Play: save | Win: cancel",192);
    } else if(type==REG_DWORD){
        DWORD v=0;
        if(size>=4)v=(DWORD)valueBuf[0]|((DWORD)valueBuf[1]<<8)|((DWORD)valueBuf[2]<<16)|((DWORD)valueBuf[3]<<24);
        for(i=0;i<8;++i)editBuf[i]=L"0123456789ABCDEF"[(v>>(28-i*4))&15];
        editBuf[8]=0;
        editType=type;copy(editTarget,it->name,NAME_CAP);
        startEditor(1,A_DATA);
        copy(statusText,L"Hex editor. Play: save | Win: cancel",192);
    } else if(type==REG_BINARY){
        if(size>BIN_CAP){copy(statusText,L"Binary value too large to edit here",192);return;}
        for(i=0;i<size;++i){
            editBuf[i*2]=L"0123456789ABCDEF"[valueBuf[i]>>4];
            editBuf[i*2+1]=L"0123456789ABCDEF"[valueBuf[i]&15];
        }
        editBuf[size*2]=0;
        editType=type;copy(editTarget,it->name,NAME_CAP);
        startEditor(1,A_DATA);
        copy(statusText,L"Hex editor. Play: save | Win: cancel",192);
    } else {
        WCHAR t[8]; copy(statusText,L"Type ",192); typeTagLong(t,8,type); append(statusText,t,192);
        append(statusText,L" is not editable here",192);
    }
}
static DWORD currentEditType(void) { return editAction==A_NEW_VALUE_DATA?newType:editType; }
static void editDisplay(WCHAR *out,unsigned cap) {
    WCHAR t[12]; unsigned i,n,start;
    copy(out,L"",cap);
    if(editMode==0||editAction==A_NEW_KEY||editAction==A_NEW_VALUE_NAME){copy(out,editBuf,cap);return;}
    if(currentEditType()==REG_DWORD){
        append(out,L"0x",cap);
        n=len(editBuf);
        if(n>8)n=8;
        for(i=0;i<8-n;++i)append(out,L"0",cap);
        append(out,editBuf,cap);
        return;
    }
    n=len(editBuf);start=0;
    if(n>24){start=n-24;append(out,L"...",cap);}
    for(i=start;i<n;++i){
        if((i&1)==0&&i>start)append(out,L" ",cap);
        appendChar(out,editBuf[i],cap);
    }
    append(out,L"  (",cap);number(t,(DWORD)(n/2));append(out,t,cap);append(out,L" bytes)",cap);
}

static void writeValueData(const WCHAR *name,DWORD type,const BYTE *data,DWORD size) {
    HKEY hk; LONG r;
    if(!openCurrent(&hk)){copy(statusText,L"Cannot open current key",192);return;}
    r=RegSetValueExW(hk,name[0]?name:NULL,0,type,data,size);
    if(r!=ERROR_SUCCESS){RegCloseKey(hk);setError(L"Set value",r);return;}
    r=RegFlushKey(hk);
    RegCloseKey(hk);
    mode=M_VIEW;refresh();
    if(r!=ERROR_SUCCESS){WCHAR n[12];copy(statusText,L"Saved, but flush failed: ",192);number(n,(DWORD)r);append(statusText,n,192);}
    else copy(statusText,L"Value saved",192);
}
static int parseHexBytes(const WCHAR *s,BYTE *out,DWORD cap,DWORD *outLen) {
    unsigned i=0; DWORD n=0; int hi=-1;
    while(s[i]){
        int d;
        WCHAR c=s[i++];
        if(c>='0'&&c<='9')d=c-'0';
        else if(c>='a'&&c<='f')d=c-'a'+10;
        else if(c>='A'&&c<='F')d=c-'A'+10;
        else return 0;
        if(hi<0)hi=d;
        else { if(n>=cap)return 0; out[n++]=(BYTE)((hi<<4)|d); hi=-1; }
    }
    if(hi>=0)return 0;
    *outLen=n;
    return 1;
}
static int parseHexValue(const WCHAR *s,DWORD *out) {
    DWORD v=0; unsigned i=0,n=0;
    while(s[i]&&n<8){
        WCHAR c=s[i++]; int d;
        if(c>='0'&&c<='9')d=c-'0';
        else if(c>='a'&&c<='f')d=c-'a'+10;
        else if(c>='A'&&c<='F')d=c-'A'+10;
        else return 0;
        v=(v<<4)|(DWORD)d;
        ++n;
    }
    if(s[i])return 0;
    *out=v;
    return 1;
}
static void finishEdit(void) {
    if(editAction==A_NEW_KEY){
        HKEY hk,sub; LONG r;
        if(!editBuf[0]){copy(statusText,L"Name must not be empty",192);return;}
        if(hasChar(editBuf,L'\\')){copy(statusText,L"Name must not contain backslash",192);return;}
        if(!openCurrent(&hk)){copy(statusText,L"Cannot open current key",192);return;}
        r=RegCreateKeyExW(hk,editBuf,0,NULL,0,0,NULL,&sub,NULL);
        RegCloseKey(hk);
        if(r!=ERROR_SUCCESS){setError(L"Create subkey",r);return;}
        RegCloseKey(sub);
        mode=M_VIEW;refresh();copy(statusText,L"Subkey created",192);
    } else if(editAction==A_NEW_VALUE_NAME){
        if(hasChar(editBuf,L'\\')){copy(statusText,L"Name must not contain backslash",192);return;}
        copy(newName,editBuf,NAME_CAP);
        editBuf[0]=0;
        if(newType==REG_DWORD){
            startEditor(1,A_NEW_VALUE_DATA);
            copy(statusText,L"Type hex digits, Play: save",192);
        } else if(newType==REG_BINARY){
            startEditor(1,A_NEW_VALUE_DATA);
            copy(statusText,L"Type hex bytes, Play: save",192);
        } else {
            startEditor(0,A_NEW_VALUE_DATA);
            copy(statusText,L"Type text, Play: save",192);
        }
    } else {
        const WCHAR *target=(editAction==A_NEW_VALUE_DATA)?newName:editTarget;
        DWORD type=(editAction==A_NEW_VALUE_DATA)?newType:editType;
        DWORD size=0;
        if(type==REG_SZ||type==REG_EXPAND_SZ){
            size=(len(editBuf)+1)*2;
            writeValueData(target,type,(const BYTE *)editBuf,size);
        } else if(type==REG_DWORD){
            DWORD v;
            if(!parseHexValue(editBuf,&v)){copy(statusText,L"Use up to 8 hex digits",192);return;}
            valueBuf[0]=(WCHAR)(v&0xffff);
            valueBuf[1]=(WCHAR)((v>>16)&0xffff);
            writeValueData(target,type,(const BYTE *)valueBuf,4);
        } else {
            if(!parseHexBytes(editBuf,(BYTE *)valueBuf,DATA_CAP,&size)){copy(statusText,L"Hex needs 2 digits per byte",192);return;}
            writeValueData(target,type,(const BYTE *)valueBuf,size);
        }
    }
}

static void startDelete(void) {
    if(curRoot<0){copy(statusText,L"Select a key first",192);return;}
    if(!count){copy(statusText,L"No selection",192);return;}
    if(items[selected].kind==K_SUBKEY){
        copy(confirmTitle,L"DELETE KEY",64);
        copy(confirmBody,items[selected].name,PATH_CAP);
        copy(confirmHint,L"Removes this key and every subkey",96);
        confirmAction=F_DELETE_KEY;
    } else {
        copy(confirmTitle,L"DELETE VALUE",64);
        copy(confirmBody,items[selected].name[0]?items[selected].name:L"(Default)",PATH_CAP);
        copy(confirmHint,L"Removes this value",96);
        confirmAction=F_DELETE_VALUE;
    }
    confirmYes=0;
    mode=M_CONFIRM;
    copy(statusText,L"Default is No. Left/Right, then OK",192);
}
static void finishDelete(void) {
    HKEY hk; LONG r; int wasKey=confirmAction==F_DELETE_KEY;
    WCHAR name[NAME_CAP];
    copy(name,items[selected].name,NAME_CAP);
    mode=M_VIEW;
    if(!confirmYes){copy(statusText,L"Delete cancelled",192);return;}
    if(!openCurrent(&hk)){copy(statusText,L"Cannot open current key",192);return;}
    if(wasKey)r=RegDeleteKeyW(hk,name);
    else r=RegDeleteValueW(hk,name[0]?name:NULL);
    RegCloseKey(hk);
    if(r!=ERROR_SUCCESS){setError(wasKey?L"Delete key":L"Delete value",r);return;}
    refresh();
    copy(statusText,L"Deleted",192);
}

static void runImport(void);
static void pickerLoad(void) {
    WCHAR pattern[PATH_CAP]; HANDLE search; DWORD terminal=0; int i,j;
    count=0;selected=0;first=0;truncated=0;
    copy(pattern,pickDir,PATH_CAP);append(pattern,L"\\*",PATH_CAP);
    search=FindFirstFileW(pattern,&findData);
    if(search==INVALID_HANDLE_VALUE){
        DWORD e=GetLastError();
        if(e!=2&&e!=18){copy(statusText,L"Cannot list folder",192);return;}
    } else {
        do {
            if(!compare(findData.cFileName,L".")||!compare(findData.cFileName,L".."))continue;
            if(count>=MAX_ITEMS){truncated=1;break;}
            copy(items[count].name,findData.cFileName,NAME_CAP);
            items[count].kind=(findData.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)?K_SUBKEY:K_VALUE;
            items[count].type=0;
            items[count].size=findData.nFileSizeLow;
            ++count;
        } while(FindNextFileW(search,&findData));
        if(!truncated)terminal=GetLastError();
        FindClose(search);
    }
    for(i=1;i<count;++i){
        ITEM temp=items[i];
        j=i;
        while(j>0){
            int ad=(items[j-1].kind==K_SUBKEY),bd=(temp.kind==K_SUBKEY);
            if(ad>bd||(ad==bd&&compare(items[j-1].name,temp.name)<=0))break;
            items[j]=items[j-1];
            --j;
        }
        items[j]=temp;
    }
    pickUseRow=-1;
    if(pickRole!=P_IMPORT){
        for(j=count;j>0;--j)items[j]=items[j-1];
        if(count<MAX_ITEMS)++count;
        copy(items[0].name,L"* use this folder *",NAME_CAP);
        items[0].kind=K_SUBKEY;items[0].type=0;items[0].size=0;
        pickUseRow=0;
    }
    if(terminal!=0&&terminal!=18)copy(statusText,L"Listing may be incomplete",192);
    else if(pickRole==P_IMPORT)copy(statusText,L"Choose a .reg file | Back: up",192);
    else copy(statusText,L"Choose a folder | Back: up",192);
}
static void pickerStart(int role) {
    pickRole=role;
    if(!pickDir[0])copy(pickDir,L"\\Hard Disk2\\firmware",PATH_CAP);
    mode=M_PICK;
    pickerLoad();
}
static int uniqueName(const WCHAR *dir,const WCHAR *base,WCHAR *out,unsigned cap) {
    unsigned i;
    for(i=0;i<100;++i){
        WCHAR full[PATH_CAP],suffix[16],candidate[NAME_CAP];
        copy(candidate,base,NAME_CAP);
        if(i){suffix[0]=L'-';number(suffix+1,i);append(candidate,suffix,NAME_CAP);}
        append(candidate,L".reg",NAME_CAP);
        copy(full,dir,PATH_CAP);append(full,L"\\",PATH_CAP);append(full,candidate,PATH_CAP);
        if(GetFileAttributesW(full)==0xffffffffUL){copy(out,candidate,cap);return 1;}
    }
    return 0;
}
static void baseNameFor(WCHAR *out,unsigned cap,int all) {
    unsigned n; const WCHAR *p;
    if(all||curRoot<0){copy(out,L"registry",cap);return;}
    n=len(curPath);
    if(n){
        p=curPath+n;
        while(p>curPath&&p[-1]!=L'\\')--p;
    } else p=rootNames[curRoot]+5;
    copy(out,L"",cap);
    while(*p&&len(out)+1<cap){
        WCHAR c=*p++;
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c==L'_'||c==L'-')appendChar(out,c,cap);
        else appendChar(out,L'_',cap);
    }
    if(len(out)>24)out[24]=0;
    if(!out[0])copy(out,L"registry",cap);
}

/* export */
static void wFlush(void) {
    DWORD done=0,written;
    while(done<writer.used){
        written=0;
        if(!WriteFile(writer.file,writer.buf+done,writer.used-done,&written,NULL)||!written){writer.error=1;return;}
        done+=written;
    }
    writer.used=0;
}
static void wBytes(const BYTE *p,DWORD n) {
    DWORD i;
    if(writer.error)return;
    for(i=0;i<n;++i){
        if(writer.used>=sizeof(writer.buf)){wFlush();if(writer.error)return;}
        writer.buf[writer.used++]=p[i];
    }
}
static void wChar(WCHAR c) { BYTE b[2]; b[0]=(BYTE)(c&0xff); b[1]=(BYTE)((c>>8)&0xff); wBytes(b,2); }
static void wStr(const WCHAR *s) { while(*s)wChar(*s++); }
static void wHexDigit(unsigned d) { static const WCHAR x[]=L"0123456789ABCDEF"; wChar(x[d&15]); }
static void wHexByte(BYTE v) { wHexDigit((unsigned)(v>>4)); wHexDigit((unsigned)(v&15)); }
static void wLowerHexDigit(unsigned d) { static const WCHAR x[]=L"0123456789abcdef"; wChar(x[d&15]); }
static void wDwordText(DWORD v) { int i; for(i=7;i>=0;--i)wHexDigit((unsigned)((v>>(i*4))&15)); }
static void wName(const WCHAR *name) {
    if(!name[0]){wChar(L'@');return;}
    wChar(L'"');
    while(*name){ if(*name==L'\\')wChar(L'\\'); if(*name==L'"')wChar(L'\\'); wChar(*name); ++name; }
    wChar(L'"');
}
static void wHexBody(const BYTE *p,DWORD n) {
    DWORD i;
    for(i=0;i<n;++i){ if(i)wChar(L','); wHexByte(p[i]); }
}
static int plainString(DWORD type,const BYTE *p,DWORD size,unsigned *chars) {
    unsigned i;
    /* REGEDIT4 has no readable form that keeps the expand type, so only REG_SZ
       prints as text. REG_EXPAND_SZ is exported as hex(2) to round-trip. */
    if(type!=REG_SZ)return 0;
    if(size<2||(size%2))return 0;
    for(i=0;i<size;i+=2){
        WCHAR c=(WCHAR)(p[i]|((WCHAR)p[i+1]<<8));
        if(c==0){
            if(i+2!=size)return 0;
            *chars=i/2;
            return 1;
        }
        if(c<0x20||c==0x7f)return 0;
    }
    return 0;
}
static void wText(const BYTE *p,unsigned chars) {
    unsigned i;
    wChar(L'"');
    for(i=0;i<chars;++i){
        WCHAR c=(WCHAR)(p[i*2]|((WCHAR)p[i*2+1]<<8));
        if(c==L'\\'||c==L'"')wChar(L'\\');
        wChar(c);
    }
    wChar(L'"');
}
static void exportValue(HKEY hk,const WCHAR *name) {
    DWORD type=0,size=DATA_CAP; LONG r; unsigned chars=0;
    r=RegQueryValueExW(hk,name[0]?name:NULL,NULL,&type,(BYTE *)valueBuf,&size);
    if(r!=ERROR_SUCCESS){
        wStr(L"; skipped value (read error ");wDwordText((DWORD)r);wStr(L")\r\n");
        return;
    }
    wName(name);
    wChar(L'=');
    if(plainString(type,(const BYTE *)valueBuf,size,&chars)){
        wText((const BYTE *)valueBuf,chars);
    } else if(type==REG_DWORD&&size>=4){
        DWORD v=(DWORD)((const BYTE *)valueBuf)[0]|((DWORD)((const BYTE *)valueBuf)[1]<<8)|
                ((DWORD)((const BYTE *)valueBuf)[2]<<16)|((DWORD)((const BYTE *)valueBuf)[3]<<24);
        wStr(L"dword:");wDwordText(v);
    } else if(type==REG_BINARY){
        wStr(L"hex:");wHexBody((const BYTE *)valueBuf,size);
    } else {
        DWORD t=type; int shift,started=0;
        wStr(L"hex(");
        for(shift=28;shift>=0;shift-=4){
            unsigned d=(unsigned)((t>>shift)&15);
            if(!started&&d==0&&shift!=0)continue;
            started=1;
            wLowerHexDigit(d);
        }
        wStr(L"):");wHexBody((const BYTE *)valueBuf,size);
    }
    wStr(L"\r\n");
}
static void exportKey(HKEY hk,const WCHAR *fullPath,int depth) {
    DWORD index,nameLen,size,type; LONG r; WCHAR name[NAME_CAP]; BYTE tiny[8];
    wStr(L"[");wStr(fullPath);wStr(L"]\r\n");
    for(index=0;;++index){
        nameLen=NAME_CAP;size=sizeof(tiny);type=0;
        r=RegEnumValueW(hk,index,name,&nameLen,NULL,&type,tiny,&size);
        if(r!=ERROR_SUCCESS&&r!=ERROR_MORE_DATA)break;
        exportValue(hk,name);
    }
    wStr(L"\r\n");
    if(depth>=KEY_DEPTH)return;
    for(index=0;;++index){
        HKEY sub; WCHAR child[PATH_CAP];
        nameLen=NAME_CAP;
        r=RegEnumKeyExW(hk,index,name,&nameLen,NULL,NULL,NULL,NULL);
        if(r!=ERROR_SUCCESS)break;
        if(len(fullPath)+1+len(name)>=PATH_CAP){
            wStr(L"; skipped subkey (path too long): ");wStr(name);wStr(L"\r\n");
            continue;
        }
        copy(child,fullPath,PATH_CAP);
        append(child,L"\\",PATH_CAP);
        append(child,name,PATH_CAP);
        if(RegOpenKeyExW(hk,name,0,0,&sub)==ERROR_SUCCESS){
            exportKey(sub,child,depth+1);
            RegCloseKey(sub);
        }
    }
}
static int exportBegin(const WCHAR *path) {
    HANDLE file=CreateFileW(path,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE||!file){setError(L"Create .reg",(LONG)GetLastError());return 0;}
    writer.file=file;writer.used=0;writer.error=0;
    wChar(0xFEFF);
    wStr(L"REGEDIT4\r\n\r\n");
    return 1;
}
static int exportFinish(void) {
    if(!writer.error)wFlush();
    if(!writer.error&&!CloseHandle(writer.file))writer.error=1;
    writer.file=NULL;
    return !writer.error;
}
static void doExport(int all) {
    HKEY hk; int i;
    if(all){
        for(i=0;i<4;++i){
            if(RegOpenKeyExW(rootKeys[i],NULL,0,0,&hk)==ERROR_SUCCESS){
                exportKey(hk,rootNames[i],0);
                RegCloseKey(hk);
            }
        }
    } else {
        WCHAR full[PATH_CAP];
        if(!openCurrent(&hk)){copy(statusText,L"Cannot open current key",192);return;}
        currentFullPath(full,PATH_CAP);
        exportKey(hk,full,0);
        RegCloseKey(hk);
    }
}

/* import */
static int refill(void) {
    DWORD got=0,keep=reader.rawLen-reader.rawPos,i;
    if(reader.eof)return 0;
    for(i=0;i<keep;++i)reader.raw[i]=reader.raw[reader.rawPos+i];
    reader.rawPos=0;
    reader.rawLen=keep;
    if(!ReadFile(reader.file,reader.raw+keep,RAW_CAP-keep,&got,NULL)){reader.eof=1;reader.error=1;return 0;}
    if(!got){reader.eof=1;return 0;}
    reader.rawLen=keep+got;
    return 1;
}
static int readChar16(WCHAR *out) {
    BYTE lo,hi;
    if(reader.rawPos+2>reader.rawLen)if(!refill())return 0;
    if(reader.rawPos+2>reader.rawLen)return 0;
    lo=reader.raw[reader.rawPos++];
    hi=reader.raw[reader.rawPos++];
    *out=(WCHAR)(lo|((WCHAR)hi<<8));
    return 1;
}
static int readChar8(WCHAR *out) {
    BYTE b; int need,i; unsigned cp;
    if(reader.rawPos>=reader.rawLen)if(!refill())return 0;
    if(reader.rawPos>=reader.rawLen)return 0;
    b=reader.raw[reader.rawPos++];
    if(b<0x80){*out=(WCHAR)b;return 1;}
    if((b&0xe0)==0xc0){cp=b&0x1f;need=1;}
    else if((b&0xf0)==0xe0){cp=b&0x0f;need=2;}
    else if((b&0xf8)==0xf0){cp=b&0x07;need=3;}
    else {*out=L'?';return 1;}
    for(i=0;i<need;++i){
        if(reader.rawPos>=reader.rawLen)if(!refill()){*out=L'?';return 1;}
        if(reader.rawPos>=reader.rawLen){*out=L'?';return 1;}
        b=reader.raw[reader.rawPos++];
        if((b&0xc0)!=0x80){*out=L'?';return 1;}
        cp=(cp<<6)|(b&0x3f);
    }
    *out=cp>0xffff?L'?':(WCHAR)cp;
    return 1;
}
static int getChar(WCHAR *out) { return reader.utf16?readChar16(out):readChar8(out); }
static int nextLine(void) {
    unsigned n=0; WCHAR c; int got=0;
    for(;;){
        if(!getChar(&c))break;
        got=1;
        if(c==L'\n')break;
        if(c==L'\r'||c==0)continue;
        if(n+1<LINE_CAP)lineBuf[n++]=c;
    }
    lineBuf[n]=0;
    lineLen=n;
    return got;
}
static void importCloseKey(void) {
    if(importOpen){RegCloseKey(importHandle);importOpen=0;importHandle=NULL;}
}
static void importOpenPath(const WCHAR *full) {
    int i; HKEY root=NULL; const WCHAR *sub=NULL; LONG r; DWORD disp=0;
    importCloseKey();
    for(i=0;i<4;++i){
        unsigned n=len(rootNames[i]);
        if(prefixEq(full,rootNames[i])&&(full[n]==0||full[n]==L'\\')){root=rootKeys[i];sub=full+n;if(*sub==L'\\')++sub;break;}
    }
    if(!root){copy(importFirstError,L"unknown root key",96);++importErrors;return;}
    if(!sub[0])r=RegOpenKeyExW(root,NULL,0,0,&importHandle);
    else r=RegCreateKeyExW(root,sub,0,NULL,0,0,NULL,&importHandle,&disp);
    if(r!=ERROR_SUCCESS){
        WCHAR t[12];
        if(!importFirstError[0]){copy(importFirstError,L"create failed, error ",96);number(t,(DWORD)r);append(importFirstError,t,96);}
        ++importErrors;
        importHandle=NULL;
        return;
    }
    importOpen=1;
    ++importKeys;
}
static void importApply(const WCHAR *name,DWORD type,const BYTE *data,DWORD size) {
    LONG r;
    if(!importOpen)return;
    r=RegSetValueExW(importHandle,name[0]?name:NULL,0,type,data,size);
    if(r!=ERROR_SUCCESS){
        WCHAR t[12];
        if(!importFirstError[0]){copy(importFirstError,L"set failed, error ",96);number(t,(DWORD)r);append(importFirstError,t,96);}
        ++importErrors;
        return;
    }
    ++importValues;
}
static int readQuoted(WCHAR *out,unsigned cap,unsigned *idx) {
    unsigned i=*idx,j=0;
    if(lineBuf[i]!=L'"')return 0;
    ++i;
    while(lineBuf[i]&&lineBuf[i]!=L'"'){
        WCHAR c=lineBuf[i++];
        if(c==L'\\'&&lineBuf[i]){
            c=lineBuf[i++];
            if(c==L'n')c=L'\n';
            else if(c==L'r')c=L'\r';
            else if(c==L't')c=L'\t';
        }
        if(j+1<cap)out[j++]=c;
    }
    if(lineBuf[i]!=L'"')return 0;
    ++i;
    out[j]=0;
    *idx=i;
    return 1;
}
static void importValue(void) {
    unsigned i=0; WCHAR name[NAME_CAP]; DWORD type=0,size=0;
    name[0]=0;
    if(lineBuf[i]==L'@')++i;
    else if(lineBuf[i]==L'"'){ if(!readQuoted(name,NAME_CAP,&i)){++importErrors;return;} }
    else {++importErrors;return;}
    while(lineBuf[i]==L' '||lineBuf[i]==L'\t')++i;
    if(lineBuf[i]!=L'='){++importErrors;return;}
    ++i;
    while(lineBuf[i]==L' '||lineBuf[i]==L'\t')++i;
    if(lineBuf[i]==L'"'){
        if(!readQuoted(valueBuf,DATA_CAP/2,&i)){++importErrors;return;}
        size=(len(valueBuf)+1)*2;
        importApply(name,REG_SZ,(const BYTE *)valueBuf,size);
    } else if(prefixEq(lineBuf+i,L"dword:")){
        DWORD v=0; unsigned j=i+6,n=0;
        while(lineBuf[j]&&n<8){
            WCHAR c=lineBuf[j++]; int d;
            if(c>='0'&&c<='9')d=c-'0';
            else if(c>='a'&&c<='f')d=c-'a'+10;
            else if(c>='A'&&c<='F')d=c-'A'+10;
            else break;
            v=(v<<4)|(DWORD)d; ++n;
        }
        valueBuf[0]=(WCHAR)(v&0xffff);
        valueBuf[1]=(WCHAR)((v>>16)&0xffff);
        importApply(name,REG_DWORD,(const BYTE *)valueBuf,4);
    } else if(prefixEq(lineBuf+i,L"hex")){
        int hi=-1; unsigned total=0;
        i+=3;
        if(lineBuf[i]==L'('){
            DWORD t=0; ++i;
            while(lineBuf[i]&&lineBuf[i]!=L')'){
                WCHAR c=lineBuf[i++]; int d;
                if(c>='0'&&c<='9')d=c-'0';
                else if(c>='a'&&c<='f')d=c-'a'+10;
                else if(c>='A'&&c<='F')d=c-'A'+10;
                else break;
                t=(t<<4)|(DWORD)d;
            }
            if(lineBuf[i]==L')')++i;
            type=t;
        } else type=REG_BINARY;
        if(lineBuf[i]!=L':'){++importErrors;return;}
        ++i;
        for(;;){
            WCHAR c=lineBuf[i];
            int d;
            if(!c)break;
            if(c==L' '||c==L','||c==L'\t'){++i;continue;}
            if(c==L'\\'){ ++i; if(nextLine()){i=0;continue;} break; }
            ++i;
            if(c>='0'&&c<='9')d=c-'0';
            else if(c>='a'&&c<='f')d=c-'a'+10;
            else if(c>='A'&&c<='F')d=c-'A'+10;
            else {++importErrors;return;}
            if(hi<0)hi=d;
            else{ if(total<DATA_CAP)((BYTE *)valueBuf)[total++]=(BYTE)((hi<<4)|d); hi=-1; }
        }
        importApply(name,type,(const BYTE *)valueBuf,total);
    } else {
        ++importErrors;
    }
}
static void runImport(void) {
    WCHAR path[PATH_CAP],n[12]; HANDLE file;
    importKeys=0;importValues=0;importErrors=0;importFirstError[0]=0;
    importCloseKey();
    copy(path,pickDir,PATH_CAP);append(path,L"\\",PATH_CAP);append(path,pickFile,PATH_CAP);
    file=CreateFileW(path,GENERIC_READ,0,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE||!file){setError(L"Open .reg",(LONG)GetLastError());mode=M_VIEW;return;}
    reader.file=file;reader.utf16=0;reader.eof=0;reader.error=0;reader.rawLen=0;reader.rawPos=0;
    if(refill()){
        if(reader.rawLen>=2&&reader.raw[0]==0xff&&reader.raw[1]==0xfe){reader.utf16=1;reader.rawPos=2;}
        else if(reader.rawLen>=3&&reader.raw[0]==0xef&&reader.raw[1]==0xbb&&reader.raw[2]==0xbf)reader.rawPos=3;
    }
    while(nextLine()){
        if(!lineBuf[0])continue;
        if(lineBuf[0]==L';')continue;
        if(lineBuf[0]==L'['){
            unsigned j=lineLen;
            while(j>0&&lineBuf[j-1]!=L']')--j;
            if(j>1){lineBuf[j-1]=0;importOpenPath(lineBuf+1);}
            else {importCloseKey();}
            continue;
        }
        if(prefixEq(lineBuf,L"REGEDIT4"))continue;
        if(prefixEq(lineBuf,L"Windows Registry Editor"))continue;
        if(!importOpen)continue;
        if(lineBuf[0]==L'@'||lineBuf[0]==L'"')importValue();
    }
    importCloseKey();
    CloseHandle(file);
    mode=M_VIEW;refresh();
    copy(statusText,L"Import: ",192);number(n,(DWORD)importKeys);append(statusText,n,192);
    append(statusText,L" keys, ",192);number(n,(DWORD)importValues);append(statusText,n,192);
    append(statusText,L" values, ",192);number(n,(DWORD)importErrors);append(statusText,n,192);
    append(statusText,L" errors",192);
    if(importErrors){
        copy(infoLine[0],L"Import finished with errors",96);
        copy(infoLine[1],importFirstError,96);
        copy(infoLine[2],statusText,96);
        copy(infoLine[3],L"Back or OK to close",96);
        infoCount=4;
        mode=M_INFO;
    }
}
static void pickerChooseFolder(void) {
    WCHAR base[64],path[PATH_CAP],name[NAME_CAP];
    if(pickRole==P_EXPORT_KEY&&curRoot<0){copy(statusText,L"Select a key first",192);mode=M_VIEW;return;}
    baseNameFor(base,64,pickRole==P_EXPORT_ALL);
    if(!uniqueName(pickDir,base,name,NAME_CAP)){copy(statusText,L"No free file name in folder",192);mode=M_VIEW;return;}
    copy(path,pickDir,PATH_CAP);append(path,L"\\",PATH_CAP);append(path,name,PATH_CAP);
    if(!exportBegin(path)){mode=M_VIEW;return;}
    doExport(pickRole==P_EXPORT_ALL);
    if(!exportFinish()){copy(statusText,L"Export write failed",192);mode=M_VIEW;refresh();return;}
    mode=M_VIEW;refresh();
    copy(statusText,L"Exported ",192);append(statusText,name,192);
}
static void pickerOk(void) {
    if(pickUseRow==0&&selected==0){pickerChooseFolder();return;}
    if(items[selected].kind==K_SUBKEY){
        append(pickDir,L"\\",PATH_CAP);
        append(pickDir,items[selected].name,PATH_CAP);
        pickerLoad();
        return;
    }
    if(pickRole!=P_IMPORT){copy(statusText,L"Choose a folder, not a file",192);return;}
    copy(pickFile,items[selected].name,NAME_CAP);
    copy(confirmTitle,L"IMPORT .REG FILE",64);
    copy(confirmBody,pickFile,PATH_CAP);
    copy(confirmHint,L"Merges these keys and values. Backup first.",96);
    confirmAction=F_IMPORT;
    confirmYes=0;
    mode=M_CONFIRM;
    copy(statusText,L"Default is No. Left/Right, then OK",192);
}
static void launchFiler(void) {
    static const WCHAR path[]=L"\\Hard Disk2\\firmware\\KeyFiler.exe";
    PROCESS_INFORMATION pi={0};
    if(GetFileAttributesW(path)==0xffffffffUL){copy(statusText,L"KeyFiler.exe not found on device",192);return;}
    if(!CreateProcessW(path,NULL,NULL,NULL,0,0,NULL,NULL,NULL,&pi)){setError(L"Run Key Filer",(LONG)GetLastError());return;}
    if(pi.hThread)CloseHandle(pi.hThread);
    if(pi.hProcess)CloseHandle(pi.hProcess);
    copy(statusText,L"Key Filer started. Exit it to return.",192);
}

static void runMenuAction(void) {
    int item=menuItem;
    mode=M_VIEW;
    switch(item){
    case 0: refresh();copy(statusText,L"Reloaded",192);break;
    case 1: parent();break;
    case 2:
        if(curRoot<0){copy(statusText,L"Select a key first",192);break;}
        editBuf[0]=0;startEditor(0,A_NEW_KEY);
        copy(statusText,L"Subkey name. Play: create | Win: cancel",192);
        break;
    case 3:
        if(curRoot<0){copy(statusText,L"Select a key first",192);break;}
        beginChoose(C_TYPE);
        break;
    case 4: startEditValue();break;
    case 5: startDelete();break;
    case 6: pickerStart(P_IMPORT);break;
    case 7:
        if(curRoot<0){copy(statusText,L"Select a key first",192);break;}
        pickerStart(P_EXPORT_KEY);
        break;
    case 8: pickerStart(P_EXPORT_ALL);break;
    case 9: writeBootScript(1);break;
    case 10: launchFiler();break;
    default: DestroyWindow(window);break;
    }
}

static void openSelected(void) {
    if(!count){copy(statusText,L"No selection",192);return;}
    if(curRoot<0){curRoot=selected;curPath[0]=0;refresh();return;}
    if(items[selected].kind==K_SUBKEY){
        WCHAR full[PATH_CAP];
        copy(full,curPath,PATH_CAP);
        if(full[0])append(full,L"\\",PATH_CAP);
        append(full,items[selected].name,PATH_CAP);
        if(len(full)>=PATH_CAP-1){copy(statusText,L"Path too long",192);return;}
        copy(curPath,full,PATH_CAP);
        refresh();
    } else startEditValue();
}

static void keyEdit(DWORD vk) {
    unsigned length=len(editBuf);
    if(vk==VK_LEFT&&editKey>0)--editKey;
    else if(vk==VK_RIGHT&&editKey+1<editKeyChars+3)++editKey;
    else if(vk==VK_UP&&editKey>=KEY_COLS)editKey-=KEY_COLS;
    else if(vk==VK_DOWN&&editKey+KEY_COLS<editKeyChars+3)editKey+=KEY_COLS;
    else if(vk==VK_BACK){ if(length)editBuf[length-1]=0; }
    else if(vk==VK_ESCAPE||vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN){mode=M_VIEW;copy(statusText,L"Edit cancelled",192);}
    else if(vk==VK_PLAY||vk==VK_MEDIA_PLAY_PAUSE)finishEdit();
    else if(vk==VK_RETURN){
        if(editKey==editKeyChars)finishEdit();
        else if(editKey==editKeyChars+1){mode=M_VIEW;copy(statusText,L"Edit cancelled",192);}
        else if(editKey==editKeyChars+2){ if(length)editBuf[length-1]=0; }
        else if(length<editLimit()&&length+1<TEXT_CAP){ editBuf[length]=editKeys[editKey]; editBuf[length+1]=0; }
    }
}
static void keyView(DWORD vk) {
    switch(vk){
    case VK_UP: if(selected>0)--selected; else startMenu(); break;
    case VK_DOWN: if(selected+1<count)++selected; break;
    case VK_LEFT: selected-=rows; if(selected<0)selected=0; break;
    case VK_RIGHT: selected+=rows; if(selected>=count)selected=count?count-1:0; break;
    case VK_RETURN: openSelected(); break;
    case VK_BACK: case VK_ESCAPE: parent(); break;
    case VK_HOME: case VK_LWIN: case VK_RWIN: startMenu(); break;
    case VK_PLAY: case VK_MEDIA_PLAY_PAUSE: refresh(); copy(statusText,L"Reloaded",192); break;
    case 0x70: startMenu(); break;
    case 0x71: parent(); break;
    case 0x72: openSelected(); break;
    case 0x73: case 0x74: refresh(); break;
    default: break;
    }
}
static void keyMenu(DWORD vk) {
    if(vk==VK_UP&&menuItem>0)--menuItem;
    else if(vk==VK_DOWN&&menuItem<MENU_COUNT-1)++menuItem;
    else if(vk==VK_BACK||vk==VK_ESCAPE||vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN){mode=M_VIEW;copy(statusText,L"Menu closed",192);}
    else if(vk==VK_RETURN)runMenuAction();
}
static void keyConfirm(DWORD vk) {
    if(vk==VK_LEFT||vk==VK_UP)confirmYes=0;
    else if(vk==VK_RIGHT||vk==VK_DOWN)confirmYes=1;
    else if(vk==VK_RETURN){
        int action=confirmAction;
        mode=M_VIEW;
        if(!confirmYes){copy(statusText,L"Cancelled",192);return;}
        if(action==F_IMPORT)runImport();
        else finishDelete();
    } else if(vk==VK_BACK||vk==VK_ESCAPE||vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN){
        if(confirmAction==F_IMPORT)mode=M_PICK;else mode=M_VIEW;
        copy(statusText,L"Cancelled",192);
    }
}
static void keyChoose(DWORD vk) {
    if(vk==VK_UP&&chooseIndex>0)--chooseIndex;
    else if(vk==VK_DOWN&&chooseIndex+1<chooseCount)++chooseIndex;
    else if(vk==VK_BACK||vk==VK_ESCAPE||vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN){mode=M_VIEW;copy(statusText,L"Cancelled",192);}
    else if(vk==VK_RETURN){
        int action=chooseAction;
        mode=M_VIEW;
        if(action==C_TYPE){
            newType=typeValues[chooseIndex];
            editBuf[0]=0;
            startEditor(0,A_NEW_VALUE_NAME);
            copy(statusText,L"Value name. Play: next | Win: cancel",192);
        }
    }
}
static void keyPick(DWORD vk) {
    switch(vk){
    case VK_UP: if(selected>0)--selected; break;
    case VK_DOWN: if(selected+1<count)++selected; break;
    case VK_LEFT: selected-=rows; if(selected<0)selected=0; break;
    case VK_RIGHT: selected+=rows; if(selected>=count)selected=count?count-1:0; break;
    case VK_RETURN: pickerOk(); break;
    case VK_BACK:
        if(len(pickDir)<=1){copy(statusText,L"Already at root",192);break;}
        {
            unsigned n=len(pickDir);
            while(n>0&&pickDir[n-1]!=L'\\')--n;
            if(n>0)--n;
            if(n==0){pickDir[0]=L'\\';pickDir[1]=0;} else pickDir[n]=0;
        }
        pickerLoad();
        break;
    case VK_ESCAPE: case VK_LWIN: case VK_RWIN: case VK_HOME:
        mode=M_VIEW;
        copy(statusText,L"Cancelled",192);
        break;
    case VK_PLAY: case VK_MEDIA_PLAY_PAUSE: refresh(); pickerStart(pickRole); break;
    default: break;
    }
}
static void keyHandler(DWORD vk,UINT message) {
    WCHAR n[12];
    copy(keyStatus,message==WM_HOTKEY?L"Hotkey: ":L"Key: ",64);
    hexValue(n,vk);
    append(keyStatus,n,64);
    switch(mode){
    case M_EDIT: keyEdit(vk); break;
    case M_MENU: keyMenu(vk); break;
    case M_CONFIRM: keyConfirm(vk); break;
    case M_CHOOSE: keyChoose(vk); break;
    case M_PICK: keyPick(vk); break;
    case M_INFO:
        if(vk==VK_BACK||vk==VK_ESCAPE||vk==VK_RETURN||vk==VK_HOME||vk==VK_LWIN||vk==VK_RWIN)mode=M_VIEW;
        break;
    default: keyView(vk); break;
    }
    keepVisible();
    InvalidateRect(window,NULL,0);
}

static void text(HDC dc,int y,const WCHAR *s,int right,COLORREF color) {
    RECT r={4,y,right-4,y+20};
    SetTextColor(dc,color);
    DrawTextW(dc,s,-1,&r,DT_LEFT|DT_SINGLELINE|DT_END_ELLIPSIS);
}
static void paint(HWND hwnd) {
    PAINTSTRUCT ps; RECT r; HDC dc=BeginPaint(hwnd,&ps); HANDLE oldFont;
    int width,height,i,y; WCHAR line[400],n[12];
    GetClientRect(hwnd,&r); width=r.right; height=r.bottom;
    FillRect(dc,&r,background); SetBkMode(dc,TRANSPARENT);
    oldFont=SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));
    rows=(height-112)/20; if(rows<1)rows=1;
    keepVisible();
    text(dc,2,bootState==1?L"Reg Editor | next boot: ready":bootState==2?L"Reg Editor | CEScript exists":L"Reg Editor | boot script ERROR",width,RGB(220,240,255));
    if(mode==M_PICK)copy(line,pickDir,400); else locationText(line,400);
    text(dc,22,line,width,RGB(180,220,255));
    if(mode==M_EDIT){
        int cell=width/KEY_COLS; int keyRows=(height-160)/20; int firstKeyRow; RECT k; WCHAR label[3];
        if(keyRows<1)keyRows=1;
        firstKeyRow=editKey/KEY_COLS>=keyRows?editKey/KEY_COLS-keyRows+1:0;
        text(dc,44,editAction==A_NEW_KEY?L"New subkey name":editAction==A_NEW_VALUE_NAME?L"New value name":L"Edit value data",width,RGB(255,220,120));
        editDisplay(line,400);
        text(dc,64,line,width,RGB(255,255,255));
        for(i=firstKeyRow*KEY_COLS;i<editKeyChars+3&&i<(firstKeyRow+keyRows)*KEY_COLS;++i){
            k.left=(i%KEY_COLS)*cell; k.right=k.left+cell;
            k.top=88+(i/KEY_COLS-firstKeyRow)*20; k.bottom=k.top+20;
            if(i==editKey)FillRect(dc,&k,highlight);
            SetTextColor(dc,RGB(255,255,255));
            if(i<editKeyChars){label[0]=editKeys[i]==L' '?0xb7:editKeys[i];label[1]=0;DrawTextW(dc,label,-1,&k,DT_LEFT|DT_SINGLELINE);}
            else DrawTextW(dc,i==editKeyChars?L"OK":i==editKeyChars+1?L"X":L"BS",-1,&k,DT_LEFT|DT_SINGLELINE);
        }
    } else if(mode==M_MENU){
        int menuRows=rows>1?rows-1:1; int start=menuItem>=menuRows?menuItem-menuRows+1:0;
        text(dc,44,L"Menu (OK choose, Back cancel)",width,RGB(255,220,120));
        for(i=start;i<MENU_COUNT&&i<start+menuRows;++i){
            y=64+(i-start)*20;
            if(i==menuItem){RECT h={0,y,width,y+20};FillRect(dc,&h,highlight);}
            text(dc,y,menuNames[i],width,RGB(255,255,255));
        }
    } else if(mode==M_CONFIRM){
        text(dc,44,confirmTitle,width,RGB(255,140,120));
        text(dc,64,confirmBody,width,RGB(255,255,255));
        text(dc,104,confirmYes?L"   No       [YES]":L"  [No]       Yes",width,RGB(255,220,120));
        text(dc,124,confirmHint,width,RGB(255,255,255));
        text(dc,144,L"Left/Right: choose | OK: confirm",width,RGB(255,255,255));
    } else if(mode==M_CHOOSE){
        text(dc,44,L"Choose a type (OK, Back cancels)",width,RGB(255,220,120));
        for(i=0;i<chooseCount&&i<rows;++i){
            y=64+i*20;
            if(i==chooseIndex){RECT h={0,y,width,y+20};FillRect(dc,&h,highlight);}
            text(dc,y,chooseLabels[i],width,RGB(255,255,255));
        }
    } else if(mode==M_INFO){
        for(i=0;i<infoCount;++i)text(dc,44+i*20,infoLine[i],width,i?RGB(255,255,255):RGB(255,220,120));
        text(dc,44+infoCount*20+20,L"Back or OK to close",width,RGB(255,220,120));
    } else {
        int listTop=(mode==M_PICK)?64:44;
        int listRows=(mode==M_PICK)?(rows>1?rows-1:1):rows;
        for(i=first;i<count&&i<first+listRows;++i){
            y=listTop+(i-first)*20;
            if(i==selected){RECT h={0,y,width,y+20};FillRect(dc,&h,highlight);}
            if(mode==M_PICK)pickerText(line,400,&items[i]); else itemText(line,400,&items[i]);
            text(dc,y,line,width,RGB(255,255,255));
        }
        if(mode==M_PICK)text(dc,44,L"Folder picker",width,RGB(255,220,120));
    }
    copy(line,L"Item ",400);
    number(n,count?selected+1:0);append(line,n,400);append(line,L" / ",400);number(n,count);append(line,n,400);
    if(truncated)append(line,L" (limited)",400);
    text(dc,height-64,line,width,RGB(180,220,255));
    text(dc,height-44,keyStatus,width,RGB(180,220,255));
    text(dc,height-24,statusText,width,RGB(255,220,120));
    if(oldFont)SelectObject(dc,oldFont);
    EndPaint(hwnd,&ps);
}
static LRESULT procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg){
    case WM_PAINT: paint(hwnd); return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: keyHandler(wp,msg); return 0;
    case WM_HOTKEY: keyHandler(((DWORD)lp>>16)&0xffff,msg); return 0;
    case WM_ACTIVATE: if((wp&0xffff)!=0)SetFocus(hwnd); return 0;
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
void entry(void) {
    static const WCHAR cls[]=L"GigabeatRegEdit";
    WNDCLASSW wc={0}; MSG msg; int result;
    background=CreateSolidBrush(RGB(18,24,32));
    highlight=CreateSolidBrush(RGB(35,85,145));
    wc.lpfnWndProc=procedure;
    wc.hInstance=GetModuleHandleW(NULL);
    wc.lpszClassName=cls;
    if(!RegisterClassW(&wc))ExitThread(GetLastError());
    window=CreateWindowExW(0,cls,L"Gigabeat Reg Editor",0x80000000UL|0x10000000UL,0,0,GetSystemMetrics(0),GetSystemMetrics(1),NULL,NULL,wc.hInstance,NULL);
    if(!window)ExitThread(GetLastError());
    refresh();
    writeBootScript(0);
    ShowWindow(window,5); SetForegroundWindow(window); SetFocus(window); UpdateWindow(window);
    while((result=GetMessageW(&msg,NULL,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    if(background)DeleteObject(background);
    if(highlight)DeleteObject(highlight);
    ExitThread(result<0?GetLastError():0);
}
