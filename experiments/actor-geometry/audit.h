#ifndef PSP_ACTOR_GEOMETRY_AUDIT_H
#define PSP_ACTOR_GEOMETRY_AUDIT_H

#include "experiments/frame-pacing/trace.h"

#define ACTOR_AUDIT_OBJECT 0x4F420000u
#define ACTOR_AUDIT_MASK 0xFFFF0000u
#define ACTOR_AUDIT_NO_OBJECT 1024
#define ACTOR_AUDIT_STRIDE 8

int ActorAudit_Sample(unsigned* replay);
void ActorAudit_Save(void);
void ActorAudit_BackendCopyBegin(void);
void ActorAudit_BackendCopyEnd(void);

#endif
