#pragma once
#include <windows.h>
#include <shellapi.h>
#include <filesystem>
#include <string>
#include <vector>
#include <imgui.h>

namespace xv::tray {
inline constexpr UINT callback=WM_APP+171, hideMessage=WM_APP+172, restoreMessage=WM_APP+173;
inline constexpr wchar_t runKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline constexpr wchar_t valueName[]=L"XiaomiCameraViewer";
inline std::wstring launchCommand(const std::wstring& path) {
    return path.empty()?L"":L"\""+path+L"\"";
}
struct Startup {
    std::wstring command;
    bool enabled=false;
    void read() {
        std::vector<wchar_t> path(32768);
        DWORD len=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
        command=launchCommand(len && len<path.size()?std::wstring(path.data(),len):L"");
        wchar_t current[512]{};
        DWORD bytes=sizeof(current);
        enabled=!command.empty() && RegGetValueW(HKEY_CURRENT_USER,runKey,valueName,
            RRF_RT_REG_SZ,nullptr,current,&bytes)==ERROR_SUCCESS &&
            _wcsicmp(command.c_str(),current)==0;
    }
    bool change(bool on) {
        read();
        if (enabled==on) return true;
        if(command.empty() || (on && command.size()>=260)) return false;
        LSTATUS rc=on ? RegSetKeyValueW(HKEY_CURRENT_USER,runKey,valueName,REG_SZ,
            command.c_str(),DWORD((command.size()+1)*sizeof(wchar_t))) :
            RegDeleteKeyValueW(HKEY_CURRENT_USER,runKey,valueName);
        read();
        return rc==ERROR_SUCCESS && enabled==on;
    }
};
struct Desktop {
    HWND window=nullptr;
    UINT taskbarCreated=0;
    bool hidden=false,installed=false,es=false,startingHidden=false;
    bool startHidden=false,minimize=false,closeToTray=false;
    int restoreMode=SW_SHOWNORMAL;
    std::filesystem::path ini;
    Startup startup;
    decltype(&Shell_NotifyIconW) notify=&Shell_NotifyIconW;
    void load(const std::filesystem::path& dir, bool spanish) {
        es=spanish;
        ini=dir/L"viewer-tray.ini";
        auto read=[&](const wchar_t* name) {
            return GetPrivateProfileIntW(L"Window",name,0,ini.c_str())==1;
        };
        startHidden=read(L"StartHidden");
        minimize=read(L"MinimizeToTray");
        closeToTray=read(L"CloseToTray");
        startup.read();
        taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    }
    bool store(const wchar_t* key,bool& option) {
        if(!WritePrivateProfileStringW(L"Window",key,option?L"0":L"1",ini.c_str())) return false;
        option=!option;
        return true;
    }
    NOTIFYICONDATAW icon() const {
        NOTIFYICONDATAW n{};
        n.cbSize=sizeof(n); n.hWnd=window; n.uID=17;
        n.uFlags=NIF_MESSAGE|NIF_TIP|NIF_ICON;
        n.uCallbackMessage=callback;
        n.hIcon=reinterpret_cast<HICON>(GetClassLongPtrW(window,GCLP_HICONSM));
        if(!n.hIcon) n.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
        wcscpy_s(n.szTip,L"Xiaomi Camera Viewer");
        return n;
    }
    void remove() {
        if(installed) { auto n=icon(); notify(NIM_DELETE,&n); installed=false; }
    }
    bool add() {
        if(installed) return true;
        auto n=icon();
        installed=notify(NIM_ADD,&n)!=FALSE;
        return installed;
    }
    void show() {
        if(!window) return;
        const bool wasHidden=hidden;
        hidden=false;
        startingHidden=false;
        if(IsIconic(window)) ShowWindow(window,SW_RESTORE);
        else if(wasHidden || !IsWindowVisible(window)) ShowWindow(window,restoreMode);
        if(wasHidden) ShowOwnedPopups(window,TRUE);
        SetForegroundWindow(window);
        InvalidateRect(window,nullptr,FALSE);
        remove();
    }
    bool hide(bool initial=false) {
        if(hidden) return true;
        if(!add()) return false;
        if(!initial) {
            WINDOWPLACEMENT wp{sizeof(WINDOWPLACEMENT)};
            bool max=IsZoomed(window) || (IsIconic(window) && GetWindowPlacement(window,&wp) &&
                       (wp.flags&WPF_RESTORETOMAXIMIZED));
            restoreMode=max?SW_SHOWMAXIMIZED:SW_SHOWNORMAL;
        }
        hidden=true;
        startingHidden=initial;
        ShowOwnedPopups(window,FALSE);
        ShowWindow(window,SW_HIDE);
        return true;
    }
    void shellRestart() {
        installed=false;
        if(hidden && !add()) show();
    }
    void error(const wchar_t* text) const {
        MessageBoxW(window,text,L"Xiaomi Viewer",MB_ICONWARNING|MB_OK);
    }
    void menu(bool& running) {
        HMENU popup=CreatePopupMenu();
        if(!popup){show();return;}
        AppendMenuW(popup,MF_STRING,1,L"Open viewer");
        SetMenuDefaultItem(popup,1,FALSE);
        AppendMenuW(popup,MF_SEPARATOR,0,nullptr);
        AppendMenuW(popup,MF_STRING,2,L"Exit completely");
        POINT pt{}; GetCursorPos(&pt);
        SetForegroundWindow(window);
        auto action=TrackPopupMenu(popup,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,
                                   pt.x,pt.y,0,window,nullptr);
        DestroyMenu(popup);
        PostMessageW(window,WM_NULL,0,0);
        if(action==1) show();
        if(action==2) running=false;
    }
    void options(bool spanish) {
        es=spanish;
        if(!ImGui::BeginMenu("Windows and tray")) return;
        if(ImGui::MenuItem("Start at Windows sign-in",nullptr,startup.enabled)) {
            if(!startup.change(!startup.enabled))
                error(L"Could not change startup. Check permissions and path length.");
        }
        auto item=[&](const char* title,const wchar_t* key,bool& value) {
            if(ImGui::MenuItem(title,nullptr,value) && !store(key,value))
                error(L"Could not save this setting.");
        };
        item("Start in tray",L"StartHidden",startHidden);
        item("Minimize to tray",L"MinimizeToTray",minimize);
        item("Send to tray when closing",L"CloseToTray",closeToTray);
        ImGui::Separator();
        if(ImGui::MenuItem("Send to tray now"))
            PostMessageW(window,hideMessage,0,0);
        ImGui::EndMenu();
    }
};
}
