"""Compare both traversals with symbolic transforms and the actual US skeleton."""
import re
from skeleton import between, check, source

data = "src/assets/ast_aquas/ast_aquas.c"
actor = "src/overlays/ovl_i3/fox_aq.c"
for n in range(1, 9):
    leaf = between(data, f"Gfx aAqSculpinDebris{n}DL[]", "};")
    assert not re.search("Light|MoveMem|SPDisplayList|BranchList|Matrix|GeometryMode|PrimColor|RenderMode|Combine", leaf)

source += "".join(f"Gfx aAqSculpinDebris{n}DL[1];\n" for n in range(1, 9))
source += between(data, "Limb aAqSculpinSkel_limb_1_", "char pad_ast_aquas_2")
source += "#define TARGET_PSP 1\n"
source += r"""
typedef Matrix Mtx;
enum { PSP_SKINNED_BONES = 8, PSP_SKINNED_SCULPIN = 0 };
Mtx bonePool[8], *gGfxMtx;
int recordCount;
#define PspFrameInterpolation_RecordMatrix(matrix, flags, site) ((void) (site))
#define PSP_SKINNED_DRAW(pkt, model, phase, matrices) (recordCount += (matrices) == bonePool)
"""
source += between(actor, "bool Aquas_AqSculpin_Override", "void Aquas_AqSculpin_Draw")
source += r"""
int main(void) {
    Vec3f joints[10];
    for(int t=0;t<1024;t++){
        for(int i=0;i<10;i++) joints[i]=(Vec3f){i+t,2*i-t,t*i};
        AqSculpin a={t%4,(t/4)%2}, b=a;
        state=(Draw){0};
        drawCount=lightCount=0;
        Animation_DrawSkeleton(3,aAqSculpinSkel,joints,Aquas_AqSculpin_OverrideLimbDraw,
                               Aquas_AqSculpin_PostLimbDraw,&a,gCalcMatrix);
        assert(drawCount==8 && lightCount==8);
        Draw reference[8];
        memcpy(reference,draws,sizeof(draws));
        state=(Draw){0};
        drawCount=lightCount=0;
        Aquas_SculpinDrawChain(&b,joints);
        assert(drawCount==8 && lightCount==5);
        assert(gCalcMatrix==calc && gGfxMatrix==gfx);
        for(int i=4;i<7;i++) reference[i].light=draws[i].light;
        assert(!memcmp(reference,draws,sizeof(draws)));
        assert(!memcmp(&a,&b,sizeof(a)));
        state=(Draw){0};
        drawCount=lightCount=recordCount=0;
        gGfxMtx=bonePool;
        Aquas_SculpinDrawSkinned(joints);
        assert(recordCount==1 && lightCount==1 && gGfxMtx==bonePool+8);
        assert(gCalcMatrix==calc && gGfxMatrix==gfx);
        for(int i=0;i<8;i++) assert(!memcmp(&bonePool[i],&reference[i].matrix,sizeof(Matrix)));
    }
}
"""
check(source)
print("1024 symbolic skeleton comparisons passed")
