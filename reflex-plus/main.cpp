#include <windows.h>
#include "controllerInput.h"
#include "window.h"

int main()
{
    return RunWindow(GetModuleHandleW(nullptr), SW_SHOWDEFAULT);
}
