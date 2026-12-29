/**
 * @file broken_update.cpp
 * @brief Stands for a version that answers and then cannot run: update.ps1 puts it in the place of comms-hub.dll. See src/starter/main.cpp.
 */
extern "C" __declspec(dllexport) int hubMain(int count, char**, int, int)
{
    return count > 1 ? 0 : 3; // Only the question for the version has an argument.
}
