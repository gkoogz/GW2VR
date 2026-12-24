#include "panes/DeskWorker.h"
#include <cstdio>

// Package C fills this in: hooks, the key that leads home and changes of the
// front window, tried for real. Refuses to run while Guild Wars 2 is open.
int main() {
    if(FindWindowW(L"ArenaNet_Gr_Window_Class",nullptr)) {std::puts("Close Guild Wars 2 first.");return 1;}
    std::puts("Nothing to try yet.");
    return 0;
}
