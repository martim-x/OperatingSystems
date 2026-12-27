#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#include <cstring>
#include <limits>
#include <cwctype>
#include <iomanip>

struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h):value(h){}
    ~Handle(){if(value!=INVALID_HANDLE_VALUE) CloseHandle(value);}
    Handle(const Handle&)=delete;
    bool valid() const {return value!=INVALID_HANDLE_VALUE;}
};
bool Error(const char* operation){std::cerr<<operation<<": Win32 error "<<GetLastError()<<'\n';return false;}
std::wstring Wide(const char* s) {
    if(!s||!*s)return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,-1,nullptr,0);
    if(n<=0)return {};
    std::wstring out(static_cast<size_t>(n),L'\0');
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,-1,out.data(),n))return {};
    out.pop_back();return out;
}
std::string UTF8(const std::wstring& s) {
    if(s.empty())return {};
    if(s.size()>static_cast<size_t>(INT_MAX))return {};
    int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),nullptr,0,nullptr,nullptr);
    if(n<=0)return {};
    std::string out(static_cast<size_t>(n),'\0');
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),out.data(),n,nullptr,nullptr))return {};
    return out;
}
bool Read(HANDLE h,std::vector<unsigned char>& b) {
    unsigned char buf[64*1024]; DWORD n;
    do{
        if(!ReadFile(h,buf,sizeof buf,&n,nullptr))return Error("ReadFile");
        b.insert(b.end(),buf,buf+n);
    }while(n);
    return true;
}
bool Prefix(const std::vector<unsigned char>& b,std::initializer_list<unsigned char> sig) {
    return b.size()>=sig.size()&&std::equal(sig.begin(),sig.end(),b.begin());
}
bool Text(const std::vector<unsigned char>& b,std::string& output) {
    if(b.empty()){output.clear();return true;}
    std::wstring w;
    if(Prefix(b,{0xff,0xfe})||Prefix(b,{0xfe,0xff})){
        if(b.size()%2)return false;
        bool little=b[0]==0xff;
        for(size_t i=2;i<b.size();i+=2)w.push_back(static_cast<wchar_t>(little?(b[i]|(b[i+1]<<8)):(b[i+1]|(b[i]<<8))));
    }else{
        size_t start=Prefix(b,{0xef,0xbb,0xbf})?3:0;
        size_t len=b.size()-start;
        if(!len){output.clear();return true;}
        if(len>static_cast<size_t>(INT_MAX))return false;
        const char* p=reinterpret_cast<const char*>(b.data()+start);
        UINT page=CP_UTF8;
        int n=MultiByteToWideChar(page,MB_ERR_INVALID_CHARS,p,static_cast<int>(len),nullptr,0);
        // A BOM is authoritative. Only try legacy Russian text for unmarked input.
        if(!n&&!start&&GetLastError()==ERROR_NO_UNICODE_TRANSLATION){
            page=1251;
            n=MultiByteToWideChar(page,MB_ERR_INVALID_CHARS,p,static_cast<int>(len),nullptr,0);
        }
        if(n<=0)return false;
        w.resize(static_cast<size_t>(n));
        if(!MultiByteToWideChar(page,MB_ERR_INVALID_CHARS,p,static_cast<int>(len),w.data(),n))return false;
        if(page==1251&&std::none_of(w.begin(),w.end(),[](wchar_t c){return c>=0x0400&&c<=0x04ff;}))return false;
    }
    for(wchar_t c:w)if((c<32&&c!=L'\n'&&c!=L'\r'&&c!=L'\t'&&c!=L'\f'&&c!=L'\v')||(c>=127&&c<=159))return false;
    output=UTF8(w);
    return w.empty()||!output.empty();
}
const char* Signature(const std::vector<unsigned char>& b) {
    if(Prefix(b,{0x4d,0x5a})&&b.size()>=64){
        size_t p=static_cast<size_t>(b[60])|(static_cast<size_t>(b[61])<<8)|(static_cast<size_t>(b[62])<<16)|(static_cast<size_t>(b[63])<<24);
        if(p<=b.size()-4&&b[p]=='P'&&b[p+1]=='E'&&!b[p+2]&&!b[p+3])return "PE executable";
        return "DOS MZ executable";
    }
    if(Prefix(b,{0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a}))return "PNG image";
    if(Prefix(b,{0xff,0xd8,0xff}))return "JPEG image";
    if(Prefix(b,{0x50,0x4b,0x03,0x04})||Prefix(b,{0x50,0x4b,0x05,0x06}))return "ZIP archive";
    if(Prefix(b,{0x7f,0x45,0x4c,0x46}))return "ELF executable";
    if(Prefix(b,{0x25,0x50,0x44,0x46,0x2d}))return "PDF document";
    if(b.size()>=26&&Prefix(b,{'B','M'})){
        DWORD offset=0,header=0;
        std::memcpy(&offset,b.data()+10,sizeof offset);
        std::memcpy(&header,b.data()+14,sizeof header);
        if((header==12||header>=40)&&header<=b.size()-14&&offset>=14u+header&&offset<b.size())return "BMP image";
    }
    if(b.size()>=14&&(Prefix(b,{'G','I','F','8','7','a'})||Prefix(b,{'G','I','F','8','9','a'}))){
        const size_t table=(b[10]&0x80)?(6u<<(b[10]&7)):0;
        const size_t block=13+table;
        if((b[6]||b[7])&&(b[8]||b[9])&&block<b.size()&&(b[block]==0x21||b[block]==0x2c))return "GIF image";
    }
    return nullptr;
}
void Time(const char* label,FILETIME ft) {
    SYSTEMTIME utc{},local{};
    std::cout<<label<<": ";
    if(!FileTimeToSystemTime(&ft,&utc)||!SystemTimeToTzSpecificLocalTime(nullptr,&utc,&local)){std::cout<<"unavailable\n";return;}
    std::cout<<std::setfill('0')<<std::setw(4)<<local.wYear<<'-'<<std::setw(2)<<local.wMonth<<'-'<<std::setw(2)<<local.wDay<<' '<<std::setw(2)<<local.wHour<<':'<<std::setw(2)<<local.wMinute<<':'<<std::setw(2)<<local.wSecond<<std::setfill(' ')<<" local\n";
}
bool Content(const std::wstring& path,std::vector<unsigned char>& bytes){
    Handle h(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!h.valid())return Error("CreateFileW/read");
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(h.value,&info))return Error("GetFileInformationByHandle");
    if((info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||GetFileType(h.value)!=FILE_TYPE_DISK){std::cerr<<"Not a regular file\n";return false;}
    return Read(h.value,bytes);
}
bool PrintInfo(LPSTR fileName) {
    auto path=Wide(fileName);if(path.empty()){std::cerr<<"Invalid path\n";return false;}
    Handle h(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(!h.valid())return Error("CreateFileW/info");
    BY_HANDLE_FILE_INFORMATION i{};
    if(!GetFileInformationByHandle(h.value,&i))return Error("GetFileInformationByHandle");
    auto type=GetFileType(h.value);
    const bool dir=(i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
    const bool reparse=(i.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)!=0;
    ULONGLONG size=(static_cast<ULONGLONG>(i.nFileSizeHigh)<<32)|i.nFileSizeLow;
    double d=static_cast<double>(size);
    std::cout<<"Name: "<<fileName<<"\nSize: "<<size<<" B; "<<d/1024<<" KiB; "<<d/(1024*1024)<<" MiB; "<<d/1000<<" KB; "<<d/1000000<<" MB\n"
      <<"Type: "<<(reparse?"reparse point":dir?"directory":type==FILE_TYPE_DISK?"regular file":type==FILE_TYPE_CHAR?"character device":type==FILE_TYPE_PIPE?"pipe":"unknown")<<'\n';
    Time("Created",i.ftCreationTime);Time("Accessed",i.ftLastAccessTime);Time("Modified",i.ftLastWriteTime);
    if(dir||reparse||type!=FILE_TYPE_DISK){std::cout<<"Binary: not applicable\n";return true;}
    std::vector<unsigned char> bytes;if(!Content(path,bytes))return false;
    std::string text;const char* signature=Signature(bytes);
    if(signature)std::cout<<"Binary: yes; "<<signature<<'\n';
    else if(Text(bytes,text))std::cout<<"Binary: no; text\n";
    else std::cout<<"Binary: yes; unrecognized binary format\n";
    return true;
}
bool PrintText(LPSTR fileName) {
    auto path=Wide(fileName);if(path.empty())return false;
    DWORD attrs=GetFileAttributesW(path.c_str());
    if(attrs==INVALID_FILE_ATTRIBUTES)return Error("GetFileAttributesW");
    if(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)){std::cout<<"Not a regular file; output skipped.\n";return true;}
    std::vector<unsigned char> b;if(!Content(path,b))return false;
    std::string out;if(Signature(b)||!Text(b,out)){std::cout<<"Not a text file; output skipped.\n";return true;}
    std::cout<<"Text:\n"<<out;if(!out.empty()&&out.back()!='\n')std::cout<<'\n';return true;
}
int wmain(int argc,wchar_t** argv){
    SetConsoleOutputCP(CP_UTF8);if(argc!=2){std::cerr<<"Usage: Lab-09a FILE\n";return 2;}
    try {auto file=UTF8(argv[1]);return PrintInfo(file.data())&&PrintText(file.data())?0:1;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}