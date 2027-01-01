#include <windows.h>
#include <shellapi.h>
#include <filesystem>
#include <string>
#include <vector>
#include <imgui.h>
#include <cassert>
#include <cstdio>
static std::wstring entry;
static bool deny=false,shellOk=true;
static int added=0,deleted=0,showCommand=-1;
static LSTATUS fakeGet(HKEY,LPCWSTR,LPCWSTR,DWORD,LPDWORD,void* out,LPDWORD size) {
    if(entry.empty())return ERROR_FILE_NOT_FOUND;
    assert(*size >= (entry.size()+1)*sizeof(wchar_t));
    memcpy(out,entry.c_str(),(entry.size()+1)*sizeof(wchar_t));return ERROR_SUCCESS;
}
static LSTATUS fakeSet(HKEY root,LPCWSTR,LPCWSTR,DWORD kind,const void* data,DWORD bytes) {
    assert(root==HKEY_CURRENT_USER && kind==REG_SZ);
    if(deny)return ERROR_ACCESS_DENIED;
    entry=static_cast<const wchar_t*>(data);
    assert(bytes==(entry.size()+1)*sizeof(wchar_t));return ERROR_SUCCESS;
}
static LSTATUS fakeDelete(HKEY,LPCWSTR,LPCWSTR){entry.clear();return ERROR_SUCCESS;}
static BOOL WINAPI fakeShell(DWORD key,PNOTIFYICONDATAW n) {
    assert(n->uID==17 && n->uCallbackMessage!=0);
    if(key==NIM_ADD) ++added;
    if(key==NIM_DELETE) ++deleted;
    return shellOk;
}
static BOOL fakeShow(HWND,int cmd){showCommand=cmd;return TRUE;}
#define RegGetValueW fakeGet
#define RegSetKeyValueW fakeSet
#define RegDeleteKeyValueW fakeDelete
#define ShowWindow fakeShow
#include "app/Tray.h"
int main(){
    using namespace xv::tray;
    assert(launchCommand(L"C:\\test folder\\app.exe")==L"\"C:\\test folder\\app.exe\"");
    auto dir=std::filesystem::current_path()/std::to_wstring(GetCurrentProcessId());
    assert(std::filesystem::create_directory(dir));
    Desktop d;d.load(dir,true);
    assert(!d.startHidden && !d.minimize && !d.closeToTray && !d.startup.enabled);
    assert(d.startup.change(true) && d.startup.enabled);
    assert(entry==d.startup.command && entry.front()==L'"' && entry.back()==L'"');
    assert(d.startup.change(false) && entry.empty());
    deny=true;assert(!d.startup.change(true) && !d.startup.enabled);
    assert(d.store(L"StartHidden",d.startHidden));
    assert(d.store(L"MinimizeToTray",d.minimize));
    assert(d.store(L"CloseToTray",d.closeToTray));
    Desktop other;other.load(dir,false);
    assert(other.startHidden && other.minimize && other.closeToTray);
    d.notify=fakeShell;
    d.window=CreateWindowW(L"STATIC",L"tray-test",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
    assert(d.window);
    shellOk=false;assert(!d.hide() && !d.hidden && showCommand==-1);
    shellOk=true; d.restoreMode=SW_SHOWMAXIMIZED;
    assert(d.hide(true) && d.hidden && d.startingHidden && d.installed && showCommand==SW_HIDE);
    assert(d.hide() && added==2);
    d.shellRestart();assert(added==3 && d.hidden);
    d.show();assert(!d.hidden && !d.installed && deleted==1 && showCommand==SW_SHOWMAXIMIZED);
    assert(d.hide());shellOk=false;d.shellRestart();assert(!d.hidden && !d.installed);
    DestroyWindow(d.window);
    std::filesystem::remove(d.ini);std::filesystem::remove(dir);
    puts("PASS: run toggle + permission failure (mock), separate INI, hidden startup, icon failure, restore and shell restart (mock)");
}
