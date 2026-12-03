#pragma once
#include <windows.h>
#include <cstdint>
namespace LobbyPasswordUi {
constexpr int EditId=1001;
struct State { uint32_t expected; uint32_t (*hash)(const char*); };
inline HWND Owner(){ HWND w=GetActiveWindow(); DWORD pid=0;GetWindowThreadProcessId(w,&pid);return pid==GetCurrentProcessId()?GetAncestor(w,GA_ROOT):nullptr; }
inline INT_PTR CALLBACK Proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    auto state=reinterpret_cast<State*>(GetWindowLongPtrW(w,DWLP_USER));
    if(msg==WM_INITDIALOG){
        SetWindowLongPtrW(w,DWLP_USER,lp);
        RECT r{};GetClientRect(w,&r);const int width=r.right;
        auto control=[&](const wchar_t* cls,const wchar_t* text,DWORD style,int x,int y,int cx,int cy,int id){
            HWND c=CreateWindowExW(lstrcmpW(cls,L"EDIT")==0?WS_EX_CLIENTEDGE:0,cls,text,WS_CHILD|WS_VISIBLE|style,x,y,cx,cy,w,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);return c;
        };
        control(L"STATIC",L"Room password",0,16,12,width-32,20,1002);
        HWND edit=control(L"EDIT",L"",WS_TABSTOP|ES_PASSWORD|ES_AUTOHSCROLL,16,36,width-32,26,EditId);
        SendMessageW(edit,EM_SETLIMITTEXT,127,0);
        control(L"BUTTON",L"Join",WS_TABSTOP|BS_DEFPUSHBUTTON,width-200,78,86,28,IDOK);
        control(L"BUTTON",L"Cancel",WS_TABSTOP,width-104,78,86,28,IDCANCEL);
        HWND parent=GetParent(w);RECT outer{},anchor{};GetWindowRect(w,&outer);
        if(parent)GetWindowRect(parent,&anchor);else SystemParametersInfoW(SPI_GETWORKAREA,0,&anchor,0);
        SetWindowPos(w,HWND_TOP,anchor.left+((anchor.right-anchor.left)-(outer.right-outer.left))/2,anchor.top+((anchor.bottom-anchor.top)-(outer.bottom-outer.top))/2,0,0,SWP_NOSIZE);
        SetFocus(edit);return FALSE;
    }
    if(msg==WM_COMMAND && LOWORD(wp)==IDCANCEL){EndDialog(w,IDCANCEL);return TRUE;}
    if(msg==WM_CLOSE){EndDialog(w,IDCANCEL);return TRUE;}
    if(msg==WM_COMMAND && LOWORD(wp)==IDOK && state){
        wchar_t wide[128]={};char text[128]={};GetDlgItemTextW(w,EditId,wide,128);
        BOOL substituted=FALSE;
        const UINT cp=GetACP();
        int length=WideCharToMultiByte(cp,cp==CP_UTF8?WC_ERR_INVALID_CHARS:WC_NO_BEST_FIT_CHARS,wide,-1,text,128,nullptr,cp==CP_UTF8?nullptr:&substituted);
        bool valid=length>0&&!substituted&&state->hash(text)==state->expected;
        SecureZeroMemory(text,sizeof(text));SecureZeroMemory(wide,sizeof(wide));
        if(valid){EndDialog(w,IDOK);return TRUE;}
        MessageBoxW(w,L"Incorrect Password",L"Incorrect Password",MB_OK|MB_ICONERROR);
        SetDlgItemTextW(w,EditId,L"");SetFocus(GetDlgItem(w,EditId));return TRUE;
    }
    return FALSE;
}
inline bool Ask(uint32_t hash,uint32_t (*hasher)(const char*),HWND owner=Owner()){
    if(!hash)return true;
    struct Template {DLGTEMPLATE dialog;WORD menu;WORD cls;WCHAR title[48];};
    Template t{};t.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME;t.dialog.cx=240;t.dialog.cy=82;
    lstrcpyW(t.title,L"Victoria II - Password");State s{hash,hasher};
    const INT_PTR result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&t.dialog,owner,Proc,reinterpret_cast<LPARAM>(&s));
    if(result==-1)MessageBoxW(owner,L"Could not open password dialog. Connection cancelled.",L"Victoria II",MB_OK|MB_ICONERROR);
    return result==IDOK;
}
// Host-side fallback: the native naming_window may have no password field when
// a mod ships its own temp_frontend.gui. This prompt returns the room password
// (empty = no password); the beacon advertises its hash.
struct HostPasswordState { char* out; size_t outSize; };
inline INT_PTR CALLBACK HostPasswordProc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    auto state=reinterpret_cast<HostPasswordState*>(GetWindowLongPtrW(w,DWLP_USER));
    if(msg==WM_INITDIALOG){
        SetWindowLongPtrW(w,DWLP_USER,lp);
        RECT r{};GetClientRect(w,&r);const int width=r.right;
        auto control=[&](const wchar_t* cls,const wchar_t* text,DWORD style,int x,int y,int cx,int cy,int id){
            HWND c=CreateWindowExW(lstrcmpW(cls,L"EDIT")==0?WS_EX_CLIENTEDGE:0,cls,text,WS_CHILD|WS_VISIBLE|style,x,y,cx,cy,w,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);return c;
        };
        control(L"STATIC",L"Room password (empty = none)",0,16,12,width-32,20,1002);
        HWND edit=control(L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,16,36,width-32,26,EditId);
        SendMessageW(edit,EM_SETLIMITTEXT,127,0);
        control(L"BUTTON",L"OK",WS_TABSTOP|BS_DEFPUSHBUTTON,width-200,78,86,28,IDOK);
        control(L"BUTTON",L"Cancel",WS_TABSTOP,width-104,78,86,28,IDCANCEL);
        HWND parent=GetParent(w);RECT outer{},anchor{};GetWindowRect(w,&outer);
        if(parent)GetWindowRect(parent,&anchor);else SystemParametersInfoW(SPI_GETWORKAREA,0,&anchor,0);
        SetWindowPos(w,HWND_TOP,anchor.left+((anchor.right-anchor.left)-(outer.right-outer.left))/2,anchor.top+((anchor.bottom-anchor.top)-(outer.bottom-outer.top))/2,0,0,SWP_NOSIZE);
        SetFocus(edit);return FALSE;
    }
    if(msg==WM_COMMAND && LOWORD(wp)==IDCANCEL){EndDialog(w,IDCANCEL);return TRUE;}
    if(msg==WM_CLOSE){EndDialog(w,IDCANCEL);return TRUE;}
    if(msg==WM_COMMAND && LOWORD(wp)==IDOK && state){
        wchar_t wide[128]={};
        GetDlgItemTextW(w,EditId,wide,128);
        if(state->out && state->outSize){
            const UINT cp=GetACP();
            WideCharToMultiByte(cp,0,wide,-1,state->out,static_cast<int>(state->outSize),nullptr,nullptr);
        }
        SecureZeroMemory(wide,sizeof(wide));
        EndDialog(w,IDOK);
        return TRUE;
    }
    return FALSE;
}
inline bool AskHostPassword(char* out,size_t outSize,HWND owner=Owner()){
    if(!out || outSize==0)return false;
    out[0]='\0';
    struct Template {DLGTEMPLATE dialog;WORD menu;WORD cls;WCHAR title[48];};
    Template t{};t.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME;
    t.dialog.cx=240;t.dialog.cy=82;lstrcpyW(t.title,L"Victoria II - Room password");
    HostPasswordState state{out,outSize};
    const INT_PTR result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&t.dialog,owner,HostPasswordProc,reinterpret_cast<LPARAM>(&state));
    return result==IDOK;
}
inline void Error(const wchar_t* message){MessageBoxW(Owner(),message,L"Victoria II - Connection",MB_OK|MB_ICONERROR);}
}
