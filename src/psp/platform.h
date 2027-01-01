#ifndef PSP_PLATFORM_H
#define PSP_PLATFORM_H

#include "sf64thread.h"

void PspPlatform_Init(void);
void PspPlatform_PollInput(OSContPad* pads);
void PspPlatform_PostViEvent(void);
void PspPlatform_RunGfxTask(SPTask* task);
void PspPlatform_RunAudioTask(SPTask* task);
void PspPlatform_DebugFrame(void);
void PspPlatform_LogLine(const char* line);
void PspPlatform_LogAudioProfileLine(const char* line);
void PspPlatform_LogAudioVmeLine(const char* line);
void PspPlatform_ReportAudioVmeMix(void);
void PspPlatform_ReportAudioVmeFilter(void);
void PspPlatform_ReportAudioVmeAdpcmAudit(void);
void PspPlatform_ReportAudioVmeAdpcmHandoff(void);
void PspPlatform_ReportAudioVmeResample(void);
void PspPlatform_ReportAudioVmeResampleBench(void);
void PspPlatform_ReportAudioVmeResampleBatchBench(void);
void PspPlatform_ReportAudioVmeEnvBench(void);
void PspPlatform_ReportAudioVmeTransportBench(void);
void PspPlatform_ReportAudioVmeEnvBoundaryBench(void);
void PspPlatform_ReportAudioVmeEnvPipeline(void);
void PspPlatform_ReportAudioVmeEnvRamp(void);
void PspPlatform_ReportAudioVmeResidentTail(void);
void PspPlatform_ReportAudioVmeEnvRuns(void);
void PspPlatform_ReportAudioVmeBench(void);
void PspPlatform_LogFrame(const char* phase, u32 frame);
void PspPlatform_LogValue(const char* label, u32 value);

void PspPlatform_SetEventMesg(OSEvent event, OSMesgQueue* mq, OSMesg msg);
void PspPlatform_SetViEvent(OSMesgQueue* mq, OSMesg msg, u32 retraceCount);
u32 PspPlatform_GetViCount(void);
void PspPlatform_ClearVblank(void);
void PspPlatform_WaitVblank(void);
void PspPlatform_RequestExit(void);
void PspPlatform_ExitGame(void);
void PspPlatform_AcknowledgeViEvent(void);

#endif
