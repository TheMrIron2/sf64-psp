"""Check the real Macbeth helper against a per-instance draw trace."""
from pathlib import Path
import re
import subprocess
import tempfile

assets = Path("src/assets/ast_common/ast_common.c").read_text()
for i in (1, 2):
    leaf = assets.split(f"Gfx aDebris{i}DL[] = {{")[1].split("};")[0]
    assert re.findall(r"\b(gs\w+)\(", leaf) == [
        "gsDPLoadTextureBlock", "gsSPVertex", *["gsSP2Triangles"] * 3, "gsSPEndDisplayList"]
source = Path("src/engine/fox_edisplay.c").read_text()
helper = source[source.index("static bool psp_draw_macbeth_effect"):].split("#endif")[0]
flush = source[source.index("            if (debrisRun) {", source.index("void Effect_DrawAll(")):].split("            }")[0]
program = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
typedef int s32;
typedef struct {int id;} Object;
typedef void (*ObjectFunc)(Object*);
typedef struct {Object obj; int alpha, index, scale2; struct {int unk_14; ObjectFunc draw;} info;} Effect;
enum {OBJ_EFFECT_357=357,OBJ_EFFECT_ELECTRIC_ARC=389,SETUPDL_29=29,SETUPDL_64=64,aDebris1DL=1,aDebris2DL=2};
static bool hidden;
static int setup, transforms, scales, arcs, standard, changes, leaf;
#define RCP_SetupDL(p,n) (setup=(n), ++changes)
#define gSPDisplayList(p,dl) (assert(setup==29), leaf=(dl))
static void Effect_Effect357_Draw(Effect* e) {assert(false);}
static void Effect_ElectricArc_Draw(Effect* e) {assert(setup==64); arcs++;}
static bool Effect_SkipHidden(Effect* e) {return hidden;}
static void Boss_SetMatrix(Object* obj,int mode) {assert(mode==0);transforms++;}
static void Graphics_SetScaleMtx(int scale) {assert(scale==3);scales++;}
static void Effect_DrawOnRails(Effect* e,int d) {assert(d==1 && setup==64);standard++;}
""" + helper + r"""
int main(void) {
    for(unsigned pattern=0;pattern<65536;pattern++){
        bool debrisRun=false, prior=false;
        int runs=0;
        setup=64;
        changes=0;
        for(int i=0;i<5;i++){
            int kind=(pattern>>(3*i))&7;
            Effect e={{357},0,i,3,{0,(ObjectFunc)Effect_Effect357_Draw}};
            if(kind==1) e.alpha=1;
            if(kind==2) e.info.unk_14=-1;
            if(kind==3) e.info.draw=NULL;
            if(kind==4 || kind==5 || kind==6){
                e.obj.id=389;
                e.info.draw=(ObjectFunc)Effect_ElectricArc_Draw;
                if(kind==5) e.info.unk_14=-1;
                if(kind==6) e.info.draw=(ObjectFunc)Effect_Effect357_Draw;
            }
            if(kind==7) e.obj.id=360;
            // a hidden effect draws nothing and leaves the run open
            hidden=(i&1) && (kind==4 || kind==7);
            leaf=transforms=scales=arcs=standard=0;
            debrisRun=psp_draw_macbeth_effect(&e,1,debrisRun);
            assert(debrisRun==(hidden ? prior : kind==0));
            assert(leaf==(kind==0 ? (i%2 ? 1:2):0));
            assert(scales==(kind==0) && arcs==(kind==4 && !hidden));
            assert(transforms==scales+arcs && standard==!hidden-transforms);
            runs+=debrisRun && !prior;
            prior=debrisRun;
            if(i==2 && (pattern&32768)){
                """ + flush + """
                }
                prior=false;
            }
        }
""" + flush + """
        }
        assert(!debrisRun && setup==64 && changes==2*runs);
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "debris")
    subprocess.run(["cc", "-std=c99", "-O2", "-x", "c", "-", "-o", exe], input=program, text=True, check=True)
    subprocess.run([exe], check=True)
print("65536 debris sequences passed")
