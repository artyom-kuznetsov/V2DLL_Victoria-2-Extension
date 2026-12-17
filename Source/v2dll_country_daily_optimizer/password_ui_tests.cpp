#include <windows.h>
#include <cstdint>
#include <thread>
#include <cstdio>
#include "lobby_password_ui.h"
uint32_t Hash(const char*s){uint32_t h=2166136261u;if(!*s)return 0;for(;*s;++s){h^=(unsigned char)*s;h*=16777619u;}return h?h:1;}
HWND Wait(const wchar_t*t){for(int n=0;n<200;++n){HWND w=nullptr;while((w=FindWindowExW(nullptr,w,L"#32770",t))!=nullptr){DWORD pid=0;GetWindowThreadProcessId(w,&pid);if(pid==GetCurrentProcessId())return w;}Sleep(25);}return nullptr;}
int main(){setvbuf(stdout,nullptr,_IONBF,0);bool ui=false,error=false,stayed=false;
 std::thread input([&]{auto w=Wait(L"Victoria II - Password");printf("found dialog %p\n",w);if(!w)return;
 ui=GetDlgItem(w,1001)&&GetDlgItem(w,IDOK)&&GetDlgItem(w,IDCANCEL)&&((GetWindowLongW(GetDlgItem(w,1001),GWL_STYLE)&ES_PASSWORD)!=0);
 SetDlgItemTextW(w,1001,L"wrong");PostMessageW(w,WM_COMMAND,IDOK,0);
 auto e=Wait(L"Incorrect Password");printf("found error %p\n",e);error=e!=nullptr;if(e)PostMessageW(e,WM_CLOSE,0,0);puts("dismiss posted");
 Sleep(500);stayed=IsWindow(w)!=FALSE;puts("setting correct password");SetDlgItemTextW(w,1001,L"secret");puts("set correct password");PostMessageW(w,WM_COMMAND,IDOK,0);
 Sleep(1000);if(IsWindow(w))PostMessageW(w,WM_CLOSE,0,0);});
 bool accepted=LobbyPasswordUi::Ask(Hash("secret"),Hash,nullptr);printf("accepted %d\n",accepted);input.join();
 if(!ui||!error||!stayed||!accepted){printf("FAIL ui=%d error=%d stayed=%d accepted=%d\n",ui,error,stayed,accepted);return 1;}
 std::thread cancel([]{auto w=Wait(L"Victoria II - Password");if(w)PostMessageW(w,WM_COMMAND,IDCANCEL,0);});
 puts("starting cancel");bool cancelled=!LobbyPasswordUi::Ask(Hash("secret"),Hash,nullptr);cancel.join();
 if(!cancelled||!LobbyPasswordUi::Ask(0,Hash,nullptr))return 2;
 puts("PASS: field/buttons, wrong-password error, correct password, cancellation, public room.");}
