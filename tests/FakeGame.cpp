// Stands in for Gw2-64.exe in the setup tests. Sleeps for the given milliseconds,
// with any DLLs named after that loaded.
#include <cstdlib>
#include <windows.h>
int wmain(int argc,wchar_t** argv) {
    for(int i=2;i<argc;++i) if(!LoadLibraryW(argv[i])) return 2;
    Sleep(argc>1?DWORD(_wtoi(argv[1])):0);
}
