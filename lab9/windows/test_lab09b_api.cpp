#define LAB09B_TEST
#include "Lab-09b.cpp"
#include <cassert>
int main(int argc,char** argv){
    if(argc!=2)return 2;
    assert(!AddRow(INVALID_HANDLE_VALUE,nullptr,0));
    assert(OpenFile(argv[1]));
    HANDLE h=g_file;
    assert(!AddRow(h,nullptr,0));
    assert(!AddRow(INVALID_HANDLE_VALUE,argv[1],0));
    assert(!RemRow(INVALID_HANDLE_VALUE,0));
    assert(!PrintRow(INVALID_HANDLE_VALUE,0));
    assert(!PrintRows(INVALID_HANDLE_VALUE));
    assert(!CloseFile(INVALID_HANDLE_VALUE));
    assert(CloseFile(h));
    assert(g_file==INVALID_HANDLE_VALUE && g_rows.capacity()==0 && g_io.capacity()==0);
    assert(!CloseFile(h));
    std::cout<<"LAB09B_API_PASS\n";
}