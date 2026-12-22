#include <windows.h>
#include <stdio.h>
#include <wchar.h>
#include <conio.h>

int main() {
    int player_count = 0;
    int battle_started = 0;
    wchar_t exe_path[MAX_PATH];
    wchar_t cmd_line[512];
    wchar_t ev_name[64];
    STARTUPINFO si = { sizeof(si) };
    PROCESS_INFORMATION pi = { 0 };

    printf("=== RAID MANAGER ===\n");
    printf("Enter number of players (1-10): ");
    if (scanf_s("%d", &player_count) != 1 || player_count < 1 || player_count > 10) {
        printf("Wrong number of players!\n");
        return 1;
    }
    while (_kbhit()) _getch();

    HANDLE start_event = CreateEvent(NULL, TRUE, FALSE, L"raid_start_event");
    HANDLE pause_event = CreateEvent(NULL, TRUE, FALSE, L"raid_pause_event");
    HANDLE stop_event = CreateEvent(NULL, TRUE, FALSE, L"raid_stop_event");
    HANDLE done_event = CreateEvent(NULL, TRUE, FALSE, L"raid_done_event");
    HANDLE special_event = CreateEvent(NULL, TRUE, FALSE, L"raid_special_event");
    HANDLE hit_events[10];
    for (int i = 0; i < 10; i++) {
        swprintf_s(ev_name, L"raid_hit_%d", i);
        hit_events[i] = CreateEvent(NULL, FALSE, FALSE, ev_name);
    }
    if (!start_event || !pause_event || !stop_event || !done_event || !special_event) {
        printf("Cannot create events!\n");
        return 1;
    }
    for (int i = 0; i < 10; i++) {
        if (!hit_events[i]) {
            printf("Cannot create events!\n");
            return 1;
        }
    }

    GetModuleFileName(NULL, exe_path, MAX_PATH);
    wchar_t* slash = wcsrchr(exe_path, L'\\');
    if (slash != NULL) *(slash + 1) = L'\0';
    swprintf_s(cmd_line, L"\"%lsgame_server.exe\" %d", exe_path, player_count);
    printf("Starting game_server.exe with %d players\n", player_count);

    if (!CreateProcess(NULL, cmd_line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        printf("Cannot start game server! Error: %lu\n", GetLastError());
        CloseHandle(start_event);
        CloseHandle(pause_event);
        CloseHandle(stop_event);
        CloseHandle(done_event);
        CloseHandle(special_event);
        for (int i = 0; i < 10; i++) CloseHandle(hit_events[i]);
        return 1;
    }
    CloseHandle(pi.hThread);

    printf("\nCommands:\n");
    printf(" 1 - Start battle\n");
    printf(" 2 - Pause\n");
    printf(" 3 - Resume\n");
    printf(" 4 - Stop battle\n\n");

    while (1) {
        if (_kbhit()) {
            int key = _getch();
            if (key == '1' && !battle_started) {
                SetEvent(start_event);
                battle_started = 1;
                printf("Battle started!\n");
            }
            else if (key == '2' && battle_started) {
                SetEvent(pause_event);
                printf("Battle paused.\n");
            }
            else if (key == '3') {
                ResetEvent(pause_event);
                printf("Battle resumed.\n");
            }
            else if (key == '4') {
                SetEvent(stop_event);
                printf("Stop signal sent!\n");
            }
        }
        if (battle_started && WaitForSingleObject(done_event, 0) == WAIT_OBJECT_0) break;
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) break;
        Sleep(50);
    }

    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hProcess);
    CloseHandle(start_event);
    CloseHandle(pause_event);
    CloseHandle(stop_event);
    CloseHandle(done_event);
    CloseHandle(special_event);
    for (int i = 0; i < 10; i++) CloseHandle(hit_events[i]);

    printf("Manager finished.\n");
    return 0;
}
