"""Check the packed ring row against the US vertices and original FOV transforms."""
from pathlib import Path
import re
import subprocess
import tempfile

assets = Path("src/assets/ast_common/ast_common.c").read_text()
leaf = assets.split("Gfx aGoldRingEmptySlotDL[] = {")[1].split("};")[0]
assert re.findall(r"\b(gs\w+)\(", leaf) == [
    "gsDPLoadTextureBlock", "gsSPVertex", "gsSP1Triangle", "gsSPEndDisplayList"]
vertices = assets.split("Vtx ast_common_seg1_vtx_12160[] = {")[1].split("};")[0]
source = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>
typedef int s32;
typedef struct {short ob[3]; unsigned short flag; short tc[2]; unsigned char cn[4];} Vertex;
typedef union {Vertex v;} Vtx;
typedef struct {int type; Vtx* v;} Gfx;
static Gfx aGoldRingEmptySlotDL[7], *row;
static int gFovYMode, n, depth;
static float x,y,z,scale;
#define gSPVertex(p,v,n,k) (*(p)=(Gfx){n,v})
#define gSP2Triangles(p,a,b,c,d,e,f,g,h) (*(p)=(Gfx){2})
#define gSP1Triangle(p,a,b,c,d) (*(p)=(Gfx){1})
#define gSPEndDisplayList(p) (*(p)=(Gfx){-1})
#define RCP_SetupDL(p,k) ((void)0)
#define Matrix_Push(p) depth++
#define Matrix_Pop(p) depth--
#define Matrix_Translate(p,a,b,c,m) (x=(a),y=(b),z=(c))
#define Matrix_Scale(p,a,b,c,m) (scale=(a))
#define Matrix_SetGfxMtx(p) n++
#define gDPSetPrimColor(p,a,b,c,d,e,f) ((void)0)
#define gSPDisplayList(p,dl) (row=(dl))
Vtx ast_common_seg1_vtx_12160[3]={
""" + vertices + "};\n" + Path("experiments/native-fx/rings.inc.c").read_text() + r"""
int main(void){
    for(int i=0;i<7;i++) aGoldRingEmptySlotDL[i].type=10+i;
    for(int i=0;i<1200;i++){
        gFovYMode=i%3;
        int wide=gFovYMode==2;
        HUD_EmptyRingRow();
        assert(depth==0 && n==i+1);
        for(int j=0;j<7;j++) assert(row[j].type==10+j);
        assert(row[7].type==9 && row[8].type==2 && row[9].type==1 && row[10].type==-1);
        for(int j=0;j<9;j++){
            Vertex a=ast_common_seg1_vtx_12160[j%3].v,b=row[7].v[j].v;
            float size=0.28f+(wide?0.06f:0.0f);
            float oldX=(-30+4*(j/3)-7*wide)+a.ob[0]*size;
            float oldY=(28+7*wide)+a.ob[1]*size;
            assert(fabsf(x+b.ob[0]*scale-oldX)<0.00001f);
            assert(fabsf(y+b.ob[1]*scale-oldY)<0.00001f);
            assert(z==-100 && a.ob[2]==0 && b.ob[2]==0);
            assert(!memcmp(a.tc,b.tc,sizeof(a.tc)) && !memcmp(a.cn,b.cn,sizeof(a.cn)));
        }
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "rings")
    subprocess.run(["cc", "-std=c99", "-O2", "-x", "c", "-", "-o", exe], input=source, text=True, check=True)
    subprocess.run([exe], check=True)
print("1200 ring rows matched within 0.00001 view units")
