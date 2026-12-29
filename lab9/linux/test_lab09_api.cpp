#define main lab09b_menu
#include "Lab-09b.cpp"
#undef main
#include <cassert>
#include <fstream>
void result(const char* label,bool actual,bool expected) {
    std::cout << label << ": " << (actual==expected?"PASS":"FAIL") << '\n';
    assert(actual==expected);
}
int main(int argc,char** argv) {
    assert(argc==2);
    std::string group=argv[1];
    if(group=="invalid") {
        result("OpenFile(missing)",OpenFile("missing.txt"),false);
        result("AddRow(closed)",AddRow(g_file,"row",0),false);
        result("RemRow(closed)",RemRow(g_file,0),false);
        result("PrintRow(closed)",PrintRow(g_file,0),false);
        result("PrintRows(closed)",PrintRows(g_file),false);
        result("CloseFile(closed)",CloseFile(g_file),false);
        std::ofstream("api-students.txt")<<"Ivanov\nPetrov\n";
        result("OpenFile(existing)",OpenFile("api-students.txt"),true);
        result("AddRow(NULL)",AddRow(g_file,nullptr,0),false);
        result("AddRow(pos=-2)",AddRow(g_file,"row",-2),false);
        result("AddRow(pos=4, n=2)",AddRow(g_file,"row",4),false);
        result("RemRow(pos=-2)",RemRow(g_file,-2),false);
        result("RemRow(pos=3,n=2)",RemRow(g_file,3),false);
        result("PrintRow(pos=-2)",PrintRow(g_file,-2),false);
        result("PrintRow(pos=3,n=2)",PrintRow(g_file,3),false);
        assert(g_rows.size()==2);
        result("CloseFile(valid)",CloseFile(g_file),true);
        assert(g_file==-1 && g_rows.capacity()==0 && g_io.capacity()==0);
        std::cout<<"Global descriptor and dynamic vector buffers released.\n";
    } else if(group=="empty") {
        std::ofstream("empty.txt").close();
        result("OpenFile(empty)",OpenFile("empty.txt"),true);
        result("PrintRows(empty)",PrintRows(g_file),true);
        result("RemRow(0, empty)",RemRow(g_file,0),false);
        result("RemRow(-1, empty)",RemRow(g_file,-1),false);
        result("PrintRow(0, empty)",PrintRow(g_file,0),false);
        result("PrintRow(-1, empty)",PrintRow(g_file,-1),false);
        result("AddRow(1, empty)",AddRow(g_file,"Only",1),true);
        result("PrintRow(0)",PrintRow(g_file,0),true);
        result("PrintRow(-1)",PrintRow(g_file,-1),true);
        result("RemRow(1)",RemRow(g_file,1),true);
        result("PrintRows(empty)",PrintRows(g_file),true);
        result("CloseFile(valid)",CloseFile(g_file),true);
        std::ifstream in("empty.txt",std::ios::binary);
        assert(in.peek()==EOF);
        std::cout<<"File is empty on disk after removal.\n";
    } else return 2;
}
