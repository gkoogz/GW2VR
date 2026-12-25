// Stands in for another program's d3d11.dll in the game folder: it has the
// name, and not the function Windows' own capture library asks for.
extern "C" __declspec(dllexport) int standsIn() {return 1;}
