#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <string>

int CL_RunGameWithExceptionHandler(int argc, char** argv);

// WinMain. Windows 0x004edb20 | Linux receives the host argv directly.
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR commandLine, int) {
    ULONG heapMode = 2;
    HeapSetInformation(GetProcessHeap(), HeapCompatibilityInformation, &heapMode, sizeof(heapMode));
    char programName[] = "WinCalled";
    std::string command = commandLine;
    std::array<char*, 30> args{programName, command.data()};
    int count = 2;
    // ORIGINAL_BEHAVIOR: Only literal spaces split the tail. Quotes survive and consecutive spaces create empty arguments.
    for (std::size_t i = 0; i < command.size() && count < 29; ++i) {
        if (command[i] != ' ') {
            continue;
        }
        command[i] = '\0';
        args[count++] = command.data() + i + 1;
    }
    for (int i = 0; i < count; ++i) {
        if (_stricmp(args[i], "-lowpri") == 0) {
            SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);
        }
        if (_stricmp(args[i], "-highpri") == 0) {
            SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
        }
    }
    return CL_RunGameWithExceptionHandler(count, args.data());
}
