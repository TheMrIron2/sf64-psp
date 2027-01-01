"""Check the two fixed poses against the original US limb callbacks."""
from pathlib import Path
import re
from skeleton import between, check, source

path = "src/assets/ast_macbeth/ast_macbeth.c"
actor = "src/overlays/ovl_i5/fox_ma.c"
assets = Path(path).read_text()
for animation, skeleton in (("D_MA_602EA0C", "D_MA_602EBB8"), ("D_MA_6027A04", "D_MA_6027AF0")):
    frames = between(path, "u16 " + animation + "_frame_data", "};").split("{")[1]
    assert re.findall(r"\d+", frames) == ["0"]
    start = assets.index("Limb " + skeleton + "_limb_1_")
    end = assets.index("};", assets.index("Limb* " + skeleton + "[]")) + 2
    limbs = assets[start:end]
    for name in set(re.findall(r"^    (\w+), \{", limbs, re.M)) - {"NULL"}:
        leaf = between(path, "Gfx " + name + "[]", "};")
        assert not re.search("GeometryMode|SPDisplayList|BranchList|Matrix", leaf)
        source += f"Gfx {name}[1];\n"
    source += limbs + "\n"
source += """
#define gSPSetGeometryMode(p,mode) (state.setup=1)
#define gSPClearGeometryMode(p,mode) (state.setup=0)
"""
source += between(actor, "bool Macbeth_801A0A74", "bool Macbeth_801A0B20")
source += Path("experiments/native-fx/train.inc.c").read_text()
source += r"""
int main(void) {
    Vec3f joints[14]={0};
    Matrix identity={0};
    for(int parts=0;parts<2;parts++){
        for(int initial=0;initial<2;initial++){
            drawCount=0;
            state.setup=initial;
            if(parts) Animation_DrawSkeleton(1,D_MA_6027AF0,joints,Macbeth_801A0B00,NULL,NULL,&identity);
            else Animation_DrawSkeleton(1,D_MA_602EBB8,joints,Macbeth_801A0A74,NULL,NULL,&identity);
            Draw reference[8];
            int final=state.setup, count=drawCount;
            assert(count==(parts?2:5));
            memcpy(reference,draws,sizeof(draws));
            drawCount=0;
            state.setup=initial;
            if(parts){
                Macbeth_DrawFixedPart(D_MA_6027AF0,6,1);
                Macbeth_DrawFixedPart(D_MA_6027AF0,5,2);
            } else Macbeth_DrawChassis();
            assert(count==drawCount && state.setup==final);
            assert(!memcmp(reference,draws,count*sizeof(Draw)));
            assert(gCalcMatrix==calc && gGfxMatrix==gfx);
        }
    }
}
"""
check(source)
print("Chassis and boulder supports match both initial cull states")
