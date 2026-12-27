#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#include <cstddef>
#include <iomanip>

HANDLE stopEvent=nullptr;
BOOL WINAPI Stop(DWORD type){if(type!=CTRL_C_EVENT&&type!=CTRL_BREAK_EVENT)return FALSE;if(stopEvent)SetEvent(stopEvent);return TRUE;}
bool Error(const char* op){std::cerr<<op<<": Win32 error "<<GetLastError()<<'\n';return false;}
struct Handle{HANDLE h;explicit Handle(HANDLE p):h(p){}~Handle(){if(h!=INVALID_HANDLE_VALUE&&h)CloseHandle(h);}Handle(const Handle&)=delete;};
std::string UTF8(const std::wstring& s){
    if(s.empty())return {};int n=WideCharToMultiByte(CP_UTF8,0,s.data(),static_cast<int>(s.size()),nullptr,0,nullptr,nullptr);if(n<=0)return {};
    std::string out(static_cast<size_t>(n),'\0');if(!WideCharToMultiByte(CP_UTF8,0,s.data(),static_cast<int>(s.size()),out.data(),n,nullptr,nullptr))return {};return out;
}
bool List(const std::wstring& path){
    std::wstring pattern=path;if(!pattern.empty()&&pattern.back()!=L'\\'&&pattern.back()!=L'/')pattern+=L'\\';pattern+=L'*';
    WIN32_FIND_DATAW data{};HANDLE search=FindFirstFileW(pattern.c_str(),&data);
    if(search==INVALID_HANDLE_VALUE){if(GetLastError()==ERROR_FILE_NOT_FOUND){std::cout<<"Directory: "<<UTF8(path)<<"\n(empty)\n";return true;}return Error("FindFirstFileW");}
    std::vector<std::string> names;
    do{
        std::wstring s=data.cFileName;if(s!=L"."&&s!=L"..")names.push_back(UTF8(s)+((data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)?" [directory]":""));
    }while(FindNextFileW(search,&data));
    DWORD err=GetLastError();FindClose(search);if(err!=ERROR_NO_MORE_FILES){SetLastError(err);return Error("FindNextFileW");}
    std::sort(names.begin(),names.end());std::cout<<"Directory: "<<UTF8(path)<<'\n';for(const auto& name:names)std::cout<<"  "<<name<<'\n';return true;
}
const char* Action(DWORD a){
    switch(a){case FILE_ACTION_ADDED:return "FILE_ACTION_ADDED";case FILE_ACTION_REMOVED:return "FILE_ACTION_REMOVED";case FILE_ACTION_MODIFIED:return "FILE_ACTION_MODIFIED";case FILE_ACTION_RENAMED_OLD_NAME:return "FILE_ACTION_RENAMED_OLD_NAME";case FILE_ACTION_RENAMED_NEW_NAME:return "FILE_ACTION_RENAMED_NEW_NAME";default:return "UNKNOWN_ACTION";}
}
bool Events(const unsigned char* buf,DWORD bytes){
    if(!bytes){std::cout<<"WARNING: notification buffer overflow; rescan needed.\n";return true;}
    constexpr size_t header=offsetof(FILE_NOTIFY_INFORMATION,FileName);size_t off=0;
    while(off<bytes){
        if(bytes-off<header){std::cerr<<"Truncated record\n";return false;}
        auto* e=reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(buf+off);
        if(e->FileNameLength%sizeof(WCHAR)||e->FileNameLength>bytes-off-header){std::cerr<<"Invalid filename length\n";return false;}
        std::wstring name(e->FileName,e->FileNameLength/sizeof(WCHAR));
        std::cout<<"Event: "<<Action(e->Action)<<" name="<<std::quoted(UTF8(name))<<std::endl;
        if(!e->NextEntryOffset)return true;
        if(e->NextEntryOffset<header+e->FileNameLength||e->NextEntryOffset>bytes-off||e->NextEntryOffset%sizeof(DWORD)){std::cerr<<"Invalid event offset\n";return false;}
        off+=e->NextEntryOffset;
    }
    return true;
}
int wmain(int argc,wchar_t** argv){
    SetConsoleOutputCP(CP_UTF8);if(argc!=2||!*argv[1]){std::cerr<<"Usage: Lab-09c DIRECTORY\n";return 2;}
    DWORD attrs=GetFileAttributesW(argv[1]);if(attrs==INVALID_FILE_ATTRIBUTES||!(attrs&FILE_ATTRIBUTE_DIRECTORY)){std::cerr<<"Not a directory\n";return 1;}
    Handle dir(CreateFileW(argv[1],FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OVERLAPPED,nullptr));
    if(dir.h==INVALID_HANDLE_VALUE){Error("CreateFileW");return 1;}
    Handle completed(CreateEventW(nullptr,TRUE,FALSE,nullptr)),stop(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    if(!completed.h||!stop.h){Error("CreateEventW");return 1;}
    stopEvent=stop.h;if(!SetConsoleCtrlHandler(Stop,TRUE)){Error("SetConsoleCtrlHandler");return 1;}
    if(!SetConsoleCtrlHandler(nullptr,FALSE)){
        Error("Enable Ctrl+C");SetConsoleCtrlHandler(Stop,FALSE);stopEvent=nullptr;return 1;
    }
    constexpr DWORD mask=FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_DIR_NAME|FILE_NOTIFY_CHANGE_ATTRIBUTES|FILE_NOTIFY_CHANGE_SIZE|FILE_NOTIFY_CHANGE_LAST_WRITE|FILE_NOTIFY_CHANGE_LAST_ACCESS|FILE_NOTIFY_CHANGE_CREATION|FILE_NOTIFY_CHANGE_SECURITY;
    alignas(DWORD) unsigned char buffer[64*1024];OVERLAPPED ov{};ov.hEvent=completed.h;
    DWORD bytes=0;bool pending=false,ok=true;
    auto arm=[&](){ResetEvent(completed.h);ov={};ov.hEvent=completed.h;if(!ReadDirectoryChangesW(dir.h,buffer,sizeof buffer,FALSE,mask,nullptr,&ov,nullptr)&&GetLastError()!=ERROR_IO_PENDING)return Error("ReadDirectoryChangesW");pending=true;return true;};
    if(!arm())ok=false;else if(!List(argv[1]))ok=false;
    if(ok)std::cout<<"Watching first level; Ctrl+C to stop; all 8 WinAPI filter flags.\n"<<std::flush;
    HANDLE waits[]={stop.h,completed.h};
    while(ok){
        DWORD w=WaitForMultipleObjects(2,waits,FALSE,INFINITE);
        if(w==WAIT_OBJECT_0)break;
        if(w!=WAIT_OBJECT_0+1){ok=Error("WaitForMultipleObjects");break;}
        BOOL done=GetOverlappedResult(dir.h,&ov,&bytes,FALSE);DWORD err=done?ERROR_SUCCESS:GetLastError();pending=false;
        if(!done&&err!=ERROR_NOTIFY_ENUM_DIR){SetLastError(err);ok=Error("GetOverlappedResult");break;}
        if(err==ERROR_NOTIFY_ENUM_DIR)bytes=0;
        if(!Events(buffer,bytes)){ok=false;break;}
        if(!arm()){ok=false;break;}
    }
    if(pending){CancelIoEx(dir.h,&ov);GetOverlappedResult(dir.h,&ov,&bytes,TRUE);}
    SetConsoleCtrlHandler(Stop,FALSE);stopEvent=nullptr;
    std::cout<<"Watcher closed.\n";return ok?0:1;
}