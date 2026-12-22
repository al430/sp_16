#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <wchar.h>

#define MAX_PLAYERS 10

struct boss_data {
    long long health;
    int resist;
    int damage;
    int special_damage;
    int attack_cooldown;
    int special_cooldown;
    int attack_timer;
    int special_timer;
};

struct player_data {
    char name[64];
    long long health;
    int damage;
    int special_damage;
    int attack_cooldown;
    int special_cooldown;
    int defense;
    int dodge_chance;
    int attack_timer;
    int special_timer;
    volatile int alive;
    long long damage_done;
};

boss_data boss;
player_data players[MAX_PLAYERS];
int player_count = 0;
volatile int battle_over = 0;
volatile int winner = 0;
long long battle_time_ms = 0;
int boss_special_counter = 0;
long long boss_special_raw = 0;
HANDLE start_event;
HANDLE pause_event;
HANDLE stop_event;
HANDLE done_event;
HANDLE special_event;
HANDLE hit_events[MAX_PLAYERS];
CRITICAL_SECTION g_lock;

void log_msg(const char* text) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    printf("[%02d:%02d:%02d] %s\n", st.wHour, st.wMinute, st.wSecond, text);
}

int is_paused() {
    return WaitForSingleObject(pause_event, 0) == WAIT_OBJECT_0;
}

int is_stopped() {
    return WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0;
}

void tick_cooldowns(int* attack_timer, int* special_timer, DWORD* last_tick, int* elapsed_ms) {
    DWORD now = GetTickCount();
    if (!is_paused()) {
        *elapsed_ms += (int)(now - *last_tick);
        while (*elapsed_ms >= 1000) {
            *elapsed_ms -= 1000;
            (*attack_timer)--;
            (*special_timer)--;
        }
    }
    *last_tick = now;
}

void check_battle_end() {
    int alive = 0;
    if (battle_over) return;
    if (boss.health <= 0) {
        boss.health = 0;
        battle_over = 1;
        winner = 1;
        return;
    }
    for (int i = 0; i < player_count; i++) {
        if (players[i].alive) alive++;
    }
    if (alive == 0) {
        battle_over = 1;
        winner = 2;
    }
}

void deal_boss_damage(int idx, long long raw_damage, int is_special) {
    long long eff = raw_damage * (100 - boss.resist) / 100;
    long long hp_left = 0;
    char buf[256];
    EnterCriticalSection(&g_lock);
    boss.health -= eff;
    if (boss.health < 0) boss.health = 0;
    players[idx].damage_done += eff;
    hp_left = boss.health;
    check_battle_end();
    LeaveCriticalSection(&g_lock);
    if (is_special) {
        sprintf_s(buf, "%s used SPECIAL attack on boss for %lld damage. Boss HP: %lld", players[idx].name, eff, hp_left);
    }
    else {
        sprintf_s(buf, "%s attacked boss for %lld damage. Boss HP: %lld", players[idx].name, eff, hp_left);
    }
    log_msg(buf);
}

void boss_hit_player(int idx, long long raw_damage) {
    long long hp_left = 0;
    int died = 0;
    char buf[256];
    if (!players[idx].alive) return;
    if (rand() % 100 < players[idx].dodge_chance) {
        sprintf_s(buf, "%s dodged boss attack", players[idx].name);
        log_msg(buf);
        return;
    }
    long long dmg = raw_damage * (100 - players[idx].defense) / 100;
    EnterCriticalSection(&g_lock);
    players[idx].health -= dmg;
    if (players[idx].health <= 0) {
        players[idx].health = 0;
        players[idx].alive = 0;
        died = 1;
    }
    hp_left = players[idx].health;
    check_battle_end();
    LeaveCriticalSection(&g_lock);
    if (died) {
        sprintf_s(buf, "Boss defeated %s!", players[idx].name);
    }
    else {
        sprintf_s(buf, "Boss hit %s for %lld damage. HP left: %lld", players[idx].name, dmg, hp_left);
    }
    log_msg(buf);
}

int pick_target() {
    int alive_list[MAX_PLAYERS];
    int n = 0;
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < player_count; i++) {
        if (players[i].alive) alive_list[n++] = i;
    }
    LeaveCriticalSection(&g_lock);
    if (n == 0) return -1;
    int target = alive_list[rand() % n];
    return target;
}

long long special_raw_damage() {
    int alive = 0;
    for (int i = 0; i < player_count; i++) {
        if (players[i].alive) alive++;
    }
    if (alive <= 1) return boss.special_damage;
    return (long long)boss.special_damage * (100 - 5 * (alive - 1)) / 100;
}

DWORD WINAPI boss_thread_func(LPVOID param) {
    HANDLE waits[2];
    DWORD last_tick = GetTickCount();
    int elapsed_ms = 0;
    char buf[256];
    waits[0] = start_event;
    waits[1] = stop_event;
    if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) return 0;
    log_msg("Boss entered the battle");
    while (!battle_over) {
        if (is_stopped()) break;
        if (!is_paused()) {
            tick_cooldowns(&boss.attack_timer, &boss.special_timer, &last_tick, &elapsed_ms);
            if (boss.attack_timer <= 0) {
                int target = pick_target();
                if (target >= 0) {
                    sprintf_s(buf, "Boss uses normal attack on %s", players[target].name);
                    log_msg(buf);
                    SetEvent(hit_events[target]);
                }
                boss.attack_timer = boss.attack_cooldown;
            }
            if (boss.special_timer <= 0) {
                long long raw = special_raw_damage();
                boss_special_raw = raw;
                boss_special_counter++;
                sprintf_s(buf, "Boss uses SPECIAL attack on all players. Raw damage: %lld", raw);
                log_msg(buf);
                SetEvent(special_event);
                Sleep(200);
                ResetEvent(special_event);
                boss.special_timer = boss.special_cooldown;
            }
        }
        else {
            last_tick = GetTickCount();
        }
        Sleep(50);
    }
    return 0;
}

DWORD WINAPI player_thread_func(LPVOID param) {
    int idx = (int)(INT_PTR)param;
    HANDLE waits[2];
    HANDLE gate[2];
    DWORD last_tick = GetTickCount();
    int elapsed_ms = 0;
    int last_special = -1;
    waits[0] = hit_events[idx];
    waits[1] = special_event;
    gate[0] = start_event;
    gate[1] = stop_event;
    if (WaitForMultipleObjects(2, gate, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) return 0;
    while (players[idx].alive && !battle_over) {
        if (is_stopped()) break;
        if (!is_paused()) {
            tick_cooldowns(&players[idx].attack_timer, &players[idx].special_timer, &last_tick, &elapsed_ms);
            if (players[idx].attack_timer <= 0) {
                deal_boss_damage(idx, players[idx].damage, 0);
                players[idx].attack_timer = players[idx].attack_cooldown;
                if (battle_over) break;
            }
            if (players[idx].special_timer <= 0) {
                deal_boss_damage(idx, players[idx].special_damage, 1);
                players[idx].special_timer = players[idx].special_cooldown;
                if (battle_over) break;
            }
        }
        else {
            last_tick = GetTickCount();
        }
        {
            DWORD r = WaitForMultipleObjects(2, waits, FALSE, 50);
            if (r == WAIT_OBJECT_0) {
                boss_hit_player(idx, boss.damage);
            }
            else if (r == WAIT_OBJECT_0 + 1) {
                int c;
                long long raw;
                EnterCriticalSection(&g_lock);
                c = boss_special_counter;
                LeaveCriticalSection(&g_lock);
                if (c != last_special) {
                    EnterCriticalSection(&g_lock);
                    raw = boss_special_raw;
                    LeaveCriticalSection(&g_lock);
                    last_special = c;
                    boss_hit_player(idx, raw);
                }
            }
        }
    }
    return 0;
}

int open_all_events() {
    wchar_t ev_name[64];
    start_event = OpenEvent(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, L"raid_start_event");
    pause_event = OpenEvent(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, L"raid_pause_event");
    stop_event = OpenEvent(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, L"raid_stop_event");
    done_event = OpenEvent(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, L"raid_done_event");
    special_event = OpenEvent(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, L"raid_special_event");
    if (!start_event || !pause_event || !stop_event || !done_event || !special_event) return 0;
    for (int i = 0; i < MAX_PLAYERS; i++) {
        swprintf_s(ev_name, L"raid_hit_%d", i);
        hit_events[i] = OpenEvent(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, ev_name);
        if (!hit_events[i]) return 0;
    }
    return 1;
}

int main(int argc, char* argv[]) {
    int opened = 0;
    int was_paused = 0;
    HANDLE waits[2];
    HANDLE player_threads[MAX_PLAYERS];
    int order[MAX_PLAYERS];

    if (argc > 1) player_count = atoi(argv[1]);
    else player_count = 3;
    if (player_count < 1 || player_count > 10) {
        printf("Bad player count!\n");
        return 1;
    }

    for (int i = 0; i < 50 && !opened; i++) {
        opened = open_all_events();
        if (!opened) Sleep(200);
    }
    if (!opened) {
        printf("Cannot open events! Is raid manager running?\n");
        return 1;
    }

    srand((unsigned)time(NULL));
    InitializeCriticalSection(&g_lock);

    boss.health = 2200000;
    boss.resist = 44;
    boss.damage = 73843;
    boss.special_damage = 150000;
    boss.attack_cooldown = 5;
    boss.special_cooldown = 10;
    boss.attack_timer = boss.attack_cooldown;
    boss.special_timer = boss.special_cooldown;

    for (int i = 0; i < MAX_PLAYERS; i++) {
        players[i].health = 500000;
        players[i].damage = 12000;
        players[i].special_damage = 30000;
        players[i].attack_cooldown = 2;
        players[i].special_cooldown = 5;
        players[i].defense = 20;
        players[i].dodge_chance = 15;
        players[i].attack_timer = players[i].attack_cooldown;
        players[i].special_timer = players[i].special_cooldown;
        players[i].alive = 0;
        players[i].damage_done = 0;
    }
    for (int i = 0; i < player_count; i++) {
        sprintf_s(players[i].name, "Hero%d", i + 1);
        players[i].alive = 1;
    }

    HANDLE boss_thread = CreateThread(NULL, 0, boss_thread_func, NULL, 0, NULL);
    for (int i = 0; i < player_count; i++) {
        player_threads[i] = CreateThread(NULL, 0, player_thread_func, (LPVOID)(INT_PTR)i, 0, NULL);
    }

    waits[0] = start_event;
    waits[1] = stop_event;
    DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);

    if (wr == WAIT_OBJECT_0) {
        log_msg("Battle started");
        DWORD last_tick = GetTickCount();
        while (!battle_over) {
            if (is_stopped()) {
                if (!battle_over) {
                    battle_over = 1;
                    winner = 3;
                }
                break;
            }
            int paused = is_paused();
            if (paused != was_paused) {
                was_paused = paused;
                if (paused) log_msg("Battle paused");
                else log_msg("Battle resumed");
            }
            DWORD now = GetTickCount();
            if (!paused) battle_time_ms += (long long)(now - last_tick);
            last_tick = now;
            Sleep(50);
        }

        const char* wname = winner == 1 ? "Player team" : (winner == 2 ? "Boss" : "Early stop");
        printf("\n===== BATTLE RESULTS =====\n");
        printf("Winner: %s\n", wname);
        printf("Battle time: %llu sec (pauses not counted)\n", battle_time_ms / 1000);
        printf("Top players by damage:\n");
        for (int i = 0; i < player_count; i++) order[i] = i;
        for (int i = 0; i < player_count; i++) {
            for (int j = i + 1; j < player_count; j++) {
                if (players[order[j]].damage_done > players[order[i]].damage_done) {
                    int t = order[i];
                    order[i] = order[j];
                    order[j] = t;
                }
            }
        }
        for (int i = 0; i < player_count && i < 3; i++) {
            printf("%d. %s - %lld damage\n", i + 1, players[order[i]].name, players[order[i]].damage_done);
        }
        printf("========================\n\n");
        SetEvent(stop_event);
    }
    else {
        log_msg("Server stopped before battle start");
    }

    SetEvent(done_event);
    WaitForSingleObject(boss_thread, INFINITE);
    for (int i = 0; i < player_count; i++) {
        WaitForSingleObject(player_threads[i], INFINITE);
    }

    CloseHandle(boss_thread);
    for (int i = 0; i < player_count; i++) CloseHandle(player_threads[i]);
    CloseHandle(start_event);
    CloseHandle(pause_event);
    CloseHandle(stop_event);
    CloseHandle(done_event);
    CloseHandle(special_event);
    for (int i = 0; i < MAX_PLAYERS; i++) CloseHandle(hit_events[i]);
    DeleteCriticalSection(&g_lock);

    return 0;
}
