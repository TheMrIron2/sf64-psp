"""Compile the generic traversal against a small symbolic matrix stack."""
from pathlib import Path
import subprocess
import tempfile


def between(path, first, last):
    data = Path(path).read_text()
    start = data.index(first)
    return data[start:data.index(last, start)]


source = r"""
#include <assert.h>
#include <stdbool.h>
#include <string.h>
typedef int s32, Gfx;
typedef struct {float x,y,z;} Vec3f;
typedef struct Limb {Gfx* dList; Vec3f trans,rot; struct Limb *sibling,*child;} Limb;
typedef bool (*OverrideLimbDraw)(s32,Gfx**,Vec3f*,Vec3f*,void*);
typedef void (*PostLimbDraw)(s32,Vec3f*,void*);
typedef struct {int timer_0C6,health; Vec3f vwork[16];} AqSculpin;
typedef struct {Vec3f pos, angles;} Matrix;
typedef struct {Matrix matrix; Vec3f light; int setup,red; Gfx* leaf;} Draw;
static Matrix calc[8],gfx[8],*gCalcMatrix=calc,*gGfxMatrix=gfx;
static Draw draws[8],state;
static int drawCount,lightCount;
static Vec3f D_i3_801C0250;
#define MTXF_APPLY 0
#define M_DTOR 0.017453293f
#define SEGMENTED_TO_VIRTUAL(p) (p)
#define SETUPDL_57 57
#define SETUPDL_60 60
#define SETUPDL_61 61
#define RCP_SetupDL(p,s) (state.setup=(s))
#define gDPSetPrimColor(p,a,b,r,g,v,t) (state.red=(r))
#define Matrix_SetGfxMtx(p) (state.matrix=*gGfxMatrix)
#define gSPDisplayList(p,dl) (state.leaf=(dl),draws[drawCount++]=state)
static void Matrix_Push(Matrix** p){(*p)[1]=**p; ++*p;}
static void Matrix_Pop(Matrix** p){--*p;}
static void Matrix_Copy(Matrix* a,Matrix* b){*a=*b;}
static void Matrix_Translate(Matrix* m,float x,float y,float z,int mode){
    m->pos.x+=x+m->angles.x; m->pos.y+=y+m->angles.y; m->pos.z+=z+m->angles.z;
}
static void Matrix_RotateX(Matrix* m,float v,int mode){m->angles.x+=v;}
static void Matrix_RotateY(Matrix* m,float v,int mode){m->angles.y+=v;}
static void Matrix_RotateZ(Matrix* m,float v,int mode){m->angles.z+=v;}
static void Matrix_MultVec3f(Matrix* m,Vec3f* v,Vec3f* d){*d=m->pos;}
static void Matrix_GetYPRAngles(Matrix* m,Vec3f* d){*d=m->angles;}
static void Matrix_Mult(Matrix* a,Matrix* b,int mode){*a=*b;}
static void Display_SetSecondLight(Vec3f* p){state.light=*p; lightCount++;}
"""
source += between("src/engine/fox_std_lib.c", "s32 Animation_GetLimbIndex", "s16 Animation_GetFrameData")


def check(program):
    with tempfile.TemporaryDirectory() as tmp:
        exe = str(Path(tmp) / "skeleton")
        subprocess.run(["cc", "-std=c99", "-O2", "-x", "c", "-", "-o", exe], input=program, text=True, check=True)
        subprocess.run([exe], check=True)
