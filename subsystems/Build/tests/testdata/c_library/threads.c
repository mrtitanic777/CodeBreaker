/* Four threads at once, each with all that the library keeps for a thread, and all on one stream. */
#include <errno.h>
#include <malloc.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

__declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void *handle, unsigned long time);
__declspec(dllimport) int __stdcall GetExitCodeThread(void *thread, unsigned long *code);
__declspec(dllimport) unsigned long __stdcall ResumeThread(void *thread);
__declspec(dllimport) int __stdcall CloseHandle(void *handle);

#define THREADS 4
#define ROUNDS 60
#define BLOCKS 20

static FILE *all;
static int wrong[THREADS];
static __declspec(thread) int own = 5;
static __declspec(thread) char own_text[20];

static void memory(int me) {
    char *blocks[BLOCKS];
    int i, k;
    for (i = 0; i < BLOCKS; ++i) {
        blocks[i] = malloc(17 * i + me + 1);
        memset(blocks[i], me + 1, 17 * i + me + 1);
    }
    for (i = 0; i < BLOCKS; ++i) {
        for (k = 0; k < 17 * i + me + 1; ++k) wrong[me] += blocks[i][k] != me + 1;
        free(blocks[i]);
    }
}

static void words(int me, int round) {
    char text[40];
    const char *word;
    int k = 0;
    sprintf(text, "%d,%d,%d", me, round, me * round);
    for (word = strtok(text, ","); word != 0; word = strtok(0, ","), ++k) wrong[me] += atoi(word) != (k == 0 ? me : k == 1 ? round : me * round);
    wrong[me] += k != 3;
}

static void files(int me, int round) {
    char name[20];
    FILE *f;
    int k, a, b;
    sprintf(name, "t%d_%d.txt", me, round % 7);
    f = fopen(name, "w");
    for (k = 0; k < 20; ++k) fprintf(f, "%d %d\n", me, k);
    wrong[me] += fclose(f) != 0;
    f = round % 3 != 0 ? fopen(name, "r") : freopen(name, "r", fopen("nul", "r"));
    for (k = 0; k < 20; ++k) wrong[me] += fscanf(f, "%d %d", &a, &b) != 2 || a != me || b != k;
    wrong[me] += fclose(f) != 0;
    wrong[me] += remove(name) != 0;
}

static unsigned __stdcall work(void *argument) {
    const int me = (int)argument;
    const time_t date = 86400L * (365 * (me + 1) + 100);
    int first[5], round, k;
    wrong[me] += own != 5 || own_text[0] != 0;
    own = me;
    sprintf(own_text, "%d", me);
    srand(me + 1);
    for (k = 0; k < 5; ++k) first[k] = rand();
    for (round = 0; round < ROUNDS; ++round) {
        const struct tm *t = gmtime(&date);
        errno = me + 100;
        memory(me);
        words(me, round);
        wrong[me] += own != me || atoi(own_text) != me || errno != me + 100 || t->tm_year != 71 + me;
        srand(me + 1);
        for (k = 0; k < 5; ++k) wrong[me] += rand() != first[k];
        files(me, round);
        fprintf(all, "thread %d round %d %s\n", me, round, "--------------------------------------------");
        if (round % 10 == 0) fflush(0);
    }
    if (me == 2) _endthreadex(1002);
    return 1000 + me;
}

static volatile long sum;
static void __cdecl simple(void *argument) {
    errno = 5;
    sum += (long)argument;
    if (sum == 7) _endthread();
}
static void run_simple(long number, long until) {
    const clock_t end = clock() + 20000;
    printf("%d ", _beginthread(simple, 0, (void *)number) != (unsigned long)-1);
    while (sum != until && clock() < end) {}
}

int main(void) {
    void *threads[THREADS];
    int rounds[THREADS] = {0}, i, a, b, odd = 0;
    unsigned id;
    char line[100];
    all = fopen("all.txt", "w");
    for (i = 0; i < THREADS; ++i) threads[i] = (void *)_beginthreadex(0, i * 65536, work, (void *)i, i == 1 ? 4 : 0, &id);      /* (the second one waits) */
    printf("%lu\n", ResumeThread(threads[1]));
    for (i = 0; i < THREADS; ++i) {
        unsigned long code;
        WaitForSingleObject(threads[i], 0xffffffff);
        GetExitCodeThread(threads[i], &code);
        printf("%lu %d %d\n", code, CloseHandle(threads[i]) != 0, wrong[i]);
    }
    fclose(all);
    all = fopen("all.txt", "r");
    while (fgets(line, sizeof line, all) != 0)
        if (sscanf(line, "thread %d round %d -", &a, &b) != 2 || b != rounds[a]++ || strlen(line) < 60) ++odd;
    fclose(all);
    remove("all.txt");
    for (i = 0; i < THREADS; ++i) printf("%d ", rounds[i]);
    printf("%d %d\n", odd, own);
    errno = 0;
    run_simple(7, 7);
    run_simple(8, 15);
    printf("%ld %d %d\n", sum, errno, _heapchk() == _HEAPOK);
    return 0;
}
