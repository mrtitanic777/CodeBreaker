/* CbVerify.h: Core.dll's Vf functions: asking the judge.

   Judge.exe is the program that runs an original function and its rebuild, and the only one that can record that they are the
   same (store/judge_seat.hpp). The kernel starts it, passes on how far it is, asks it to stop, and hands over what it said. It
   takes no part in the verdict: Core.dll has neither the comparison nor the store of verdicts in it, and what the judge says
   here is only its report. What counts is what it recorded. */
#ifndef CB_VERIFY_H
#define CB_VERIFY_H

#include "CbCore.h"

CB_EXTERN_C_BEGIN

/* How the judge is started: <program> CB_JUDGE_FLAG CB_JUDGE_WORK <folder>. */
#define CB_JUDGE_FLAG "--cb-worker"
#define CB_JUDGE_WORK "judge-module"

/* The files the kernel and the judge talk by, in that folder; the others in it are between the caller and the judge.
   Steps: the judge adds a line "<step> <done> <total>" as it goes. Stop: it is there when the judge is to stop. Answer: a
   first line that is one of the words below, then the judge's report, or why it failed. */
#define CB_JUDGE_STEPS_FILE "steps.txt"
#define CB_JUDGE_STOP_FILE "stop"
#define CB_JUDGE_ANSWER_FILE "answer.txt"
#define CB_JUDGE_JUDGED "judged"
#define CB_JUDGE_STOPPED "stopped"
#define CB_JUDGE_FAILED "failed"

/* Routines the kernel calls before VfAskJudge returns; they must not throw. The first two are called from another thread,
   never two at once; the report's from the caller's own. */
typedef void(CB_CALL* CbJudgeStepRoutine)(void* context, uint32_t step, uint64_t done, uint64_t total);
typedef uint32_t(CB_CALL* CbJudgeStopRoutine)(void* context); /* not 0: the judge is asked to stop */
typedef void(CB_CALL* CbJudgeReportRoutine)(void* context, const void* text, size_t size);

typedef struct CbJudgeRequest {
    uint32_t size;       /* the caller sets sizeof(CbJudgeRequest) */
    uint32_t exitCode;   /* set: what the judge's process ended with */
    const char* program; /* Judge.exe (UTF-8) */
    const char* folder;  /* what it is to judge, written there by the caller (UTF-8) */
    CbJudgeStepRoutine step;     /* or NULL */
    CbJudgeStopRoutine stop;     /* or NULL */
    CbJudgeReportRoutine report; /* or NULL */
    void* context;
} CbJudgeRequest;

/* Has the judge do what is in the folder, and returns when it is done; any number can be asked at once.
   CB_STATUS_SUCCESS: it judged. CB_STATUS_CANCELLED: it stopped when asked to. CB_STATUS_UNSUCCESSFUL: it could not judge;
   `reason` (NULL, or `reasonSize` bytes) says why. CB_STATUS_UNHANDLED_EXCEPTION: it ended without an answer.
   CB_STATUS_FILE_NOT_FOUND: there is no such program. CB_STATUS_IO_ERROR: it could not be started or its answer read
   (`reason`). */
CB_API CbStatus CB_CALL VfAskJudge(CbJudgeRequest* request, char* reason, size_t reasonSize);

CB_EXTERN_C_END

#endif /* CB_VERIFY_H */
