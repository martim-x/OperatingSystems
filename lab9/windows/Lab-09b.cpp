#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <charconv>
#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <limits>

HANDLE g_file=INVALID_HANDLE_VALUE;
std::vector<std::string> g_rows;
std::string g_buffer;
std::vector<char> g_io;

bool Error(const char* text){std::cerr<<"ERROR: "<<text<<'\n';return false;}
bool WinError(const char* text){std::cerr<<"ERROR: "<<text<<": "<<GetLastError()<<'\n';return false;}
bool Valid(HANDLE h){return g_file!=INVALID_HANDLE_VALUE&&h==g_file;}
std::wstring Wide(const char* p){
    if(!p||!*p)return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,p,-1,nullptr,0);if(n<=0)return {};
    std::wstring w(static_cast<size_t>(n),L'\0');if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,p,-1,w.data(),n))return {};
    w.pop_back();return w;
}
void Release(){std::vector<std::string>().swap(g_rows);std::string().swap(g_buffer);std::vector<char>().swap(g_io);}
std::vector<std::string> Split(const std::string& data){
    std::vector<std::string> rows;size_t p=0;
    while(p<data.size()){size_t e=data.find('\n',p);if(e==std::string::npos)e=data.size();auto s=data.substr(p,e-p);if(!s.empty()&&s.back()=='\r')s.pop_back();rows.push_back(std::move(s));p=e+1;}return rows;
}
bool ReadAll(HANDLE h){
    g_buffer.clear();DWORD n;
    do {if(!ReadFile(h,g_io.data(),static_cast<DWORD>(g_io.size()),&n,nullptr))return WinError("ReadFile");g_buffer.append(g_io.data(),n);}while(n);
    return true;
}
bool WriteAll(HANDLE h,const std::string& data){
    LARGE_INTEGER zero{};if(!SetFilePointerEx(h,zero,nullptr,FILE_BEGIN))return WinError("SetFilePointerEx");
    size_t off=0;while(off<data.size()){
        DWORD chunk=static_cast<DWORD>((std::min)(data.size()-off,static_cast<size_t>(64*1024))),n=0;
        if(!WriteFile(h,data.data()+off,chunk,&n,nullptr))return WinError("WriteFile");
        if(!n)return Error("No progress writing");off+=n;
    }
    if(!SetEndOfFile(h))return WinError("SetEndOfFile");
    if(!FlushFileBuffers(h))return WinError("FlushFileBuffers");return true;
}
bool Persist(HANDLE h,std::vector<std::string> rows){
    std::string data;for(const auto& row:rows){data+=row;data+="\r\n";}
    if(!WriteAll(h,data)){
        if(!WriteAll(h,g_buffer)){Error("Restoration failed; file may be incomplete");CloseHandle(g_file);g_file=INVALID_HANDLE_VALUE;Release();}
        return false;
    }
    g_rows.swap(rows);g_buffer.swap(data);return true;
}
bool OpenFile(LPSTR filePath){
    if(g_file!=INVALID_HANDLE_VALUE)return Error("Close current file first");
    auto path=Wide(filePath);if(path.empty())return Error("Invalid path");
    HANDLE h=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(h==INVALID_HANDLE_VALUE)return WinError("CreateFileW");
    BY_HANDLE_FILE_INFORMATION i{};
    if(GetFileType(h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(h,&i)||(i.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){CloseHandle(h);return Error("Not a regular file");}
    try{
        g_io.resize(4096);g_buffer.reserve(4096);
        if(!ReadAll(h)||g_buffer.find('\0')!=std::string::npos){CloseHandle(h);Release();return Error("Cannot read text file");}
        g_rows=Split(g_buffer);g_file=h;
    }catch(...){CloseHandle(h);Release();return Error("Cannot allocate buffers");}
    std::cout<<"Opened: HANDLE=0x"<<std::hex<<reinterpret_cast<UINT_PTR>(g_file)<<std::dec<<", rows="<<g_rows.size()<<'\n';return true;
}
bool Index(INT pos,bool insert,size_t& idx){
    size_t n=g_rows.size();if(!insert&&!n)return Error("File contains no rows");
    if(pos==0)idx=0;else if(pos==-1)idx=insert?n:n-1;else if(pos>0)idx=static_cast<size_t>(pos-1);else return Error("Invalid position");
    if(insert?idx>n:idx>=n)return Error("Position out of range");return true;
}
bool AddRow(HANDLE hFile,LPSTR row,INT pos){
    if(!Valid(hFile))return Error("No valid open file");
    if(!row||strchr(row,'\n')||strchr(row,'\r'))return Error("Invalid row");
    size_t idx;if(!Index(pos,true,idx))return false;
    auto rows=g_rows;rows.insert(rows.begin()+static_cast<std::ptrdiff_t>(idx),row);
    if(!Persist(hFile,std::move(rows)))return false;std::cout<<"Added row "<<idx+1<<'\n';return true;
}
bool RemRow(HANDLE hFile,INT pos){
    if(!Valid(hFile))return Error("No valid open file");
    size_t idx;if(!Index(pos,false,idx))return false;
    auto rows=g_rows;rows.erase(rows.begin()+static_cast<std::ptrdiff_t>(idx));
    if(!Persist(hFile,std::move(rows)))return false;std::cout<<"Removed row "<<idx+1<<'\n';return true;
}
bool PrintRow(HANDLE hFile,INT pos){
    if(!Valid(hFile))return Error("No valid open file");size_t idx;if(!Index(pos,false,idx))return false;
    std::cout<<idx+1<<": "<<g_rows[idx]<<'\n';return true;
}
bool PrintRows(HANDLE hFile){
    if(!Valid(hFile))return Error("No valid open file");if(g_rows.empty())std::cout<<"(empty)\n";
    for(size_t i=0;i<g_rows.size();++i)std::cout<<i+1<<": "<<g_rows[i]<<'\n';return true;
}
bool CloseFile(HANDLE hFile){
    if(!Valid(hFile))return Error("No valid open file");
    if(!CloseHandle(g_file))return WinError("CloseHandle");
    g_file=INVALID_HANDLE_VALUE;Release();std::cout<<"Closed: HANDLE=INVALID_HANDLE_VALUE, buffers released\n";return true;
}
bool ReadInt(const char* prompt,int& n){
    std::cout<<prompt<<std::flush;std::string s;if(!std::getline(std::cin,s))return false;
    auto r=std::from_chars(s.data(),s.data()+s.size(),n);
    if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size())return Error("Enter an integer");return true;
}
#ifndef LAB09B_TEST
int main(){
    SetConsoleCP(CP_UTF8);SetConsoleOutputCP(CP_UTF8);std::cout<<"PID="<<GetCurrentProcessId()<<'\n';
    for(;;){
        std::cout<<"\n1 Open  2 Add  3 Remove  4 Print row  5 Print all  6 Close  0 Exit\n";
        int choice,pos;if(!ReadInt("Choice: ",choice)){if(!std::cin)break;continue;}if(!choice)break;
        try{
            switch(choice){
            case 1:{std::cout<<"File path: "<<std::flush;std::string p;if(std::getline(std::cin,p))OpenFile(p.data());break;}
            case 2:{if(!ReadInt("Position: ",pos))break;std::cout<<"Student: "<<std::flush;std::string s;if(std::getline(std::cin,s))AddRow(g_file,s.data(),pos);break;}
            case 3:if(ReadInt("Position: ",pos))RemRow(g_file,pos);break;
            case 4:if(ReadInt("Position: ",pos))PrintRow(g_file,pos);break;
            case 5:PrintRows(g_file);break;
            case 6:CloseFile(g_file);break;
            default:Error("Unknown choice");break;
            }
        }catch(const std::exception& e){Error(e.what());}
    }
    if(g_file!=INVALID_HANDLE_VALUE&&!CloseFile(g_file))return 1;return 0;
}
#endif
