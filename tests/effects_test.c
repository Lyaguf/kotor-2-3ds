#include "effects.h"
#include "members.h"
#include "plot.h"
#include <assert.h>
#include <math.h>
#include <string.h>
#include <strings.h>

#define I(x) ((NcsValue){.type='i',.i=(x)})
#define O(x) ((NcsValue){.type='o',.o=(x)})
#define F(x) ((NcsValue){.type='f',.f=(x)})
#define ACT(id,...) run(id,(NcsValue[]){__VA_ARGS__},sizeof((NcsValue[]){__VA_ARGS__})/sizeof(NcsValue))
#define NOARGS(id) run(id,NULL,0)
enum { PC=W_EXILE, TWIN=W_FIRST, MED=TWIN+1, ARMOR=MED+1 };
World world;
static WorldObject objects[ARMOR+1];
static PlotRow spells[384];
static uint32_t spellCount, scriptCount, randomSeed=1;
static char signatures[877][20], dialogRef[20], dialogTag[64];
static int32_t params[5];
static struct { char ref[20]; uint32_t size; uint8_t bytes[131072]; } scripts[10];
static int currentImplant, previousImplant, events[W_EVENTS], visuals, lastVFX, featured;
static WorldPos location;
static NcsClosure *delayed;
static struct { uint32_t actor,target; uint16_t action; WorldPos pos; int param; } queued;

static NcsValue run(uint16_t id,const NcsValue *a,int argc) {
    NcsValue out={0};
    assert(effectsAction(PC,id,a,argc,&out));
    assert(out.type==signatures[id][0]);
    return out;
}
static void put(uint32_t id,NcsValue e,float duration) {
    assert(e.type=='e' && e.o);
    ACT(220,I(duration<0?2:duration>0?1:0),e,O(id),F(duration<0?0:duration));
}
const PlotRow *plotRow(enum PlotTable table,unsigned id) {
    assert(table==P_SPELLS);
    return id<spellCount?&spells[id]:NULL;
}
int worldSpellCost(uint32_t caster,int spell) { assert(worldGet(caster)); return spells[spell].value; }
int membersAbility(uint32_t id,int stat) { return objects[id].stats[stat]+effectsModifier(id,FX_ABILITY,stat,W_INVALID); }
int membersSkill(uint32_t id,int skill) { return objects[id].skills[skill]+effectsModifier(id,FX_SKILL,skill,W_INVALID); }
bool membersFeat(uint32_t id,int feat) { return (objects[id].feats[feat/32]&(1u<<(feat%32)))!=0; }
uint32_t membersSlot(uint32_t id,int slot) {
    return id==objects[ARMOR].owner && slot==objects[ARMOR].slot ? ARMOR:W_INVALID;
}
uint32_t worldRandom(uint32_t count) { randomSeed=randomSeed*1664525u+1013904223u; return (randomSeed>>8)%count; }
void worldSetNumber(const char *name,int value) { assert(*name); currentImplant=value; }
void worldAction(uint32_t id,uint16_t action,uint32_t target,WorldPos pos,float seconds,int param) {
    (void)seconds;
    if(action==501 || action==48) {
        queued.actor=id; queued.target=target; queued.action=action; queued.pos=pos; queued.param=param;
        return;
    }
    assert(action==300);
    objects[id].animation=param;
}
void worldVisual(uint32_t id,WorldPos pos,int vfx,float duration) {
    (void)pos; (void)duration;
    assert(id==W_INVALID || worldGet(id));
    lastVFX=vfx; visuals++;
}
static struct { uint32_t source,target; int node,vfx; float duration; } beam;
void worldBeam(uint32_t source,int node,uint32_t target,WorldPos pos,int vfx,float duration) {
    (void)pos;
    beam.source=source; beam.target=target; beam.node=node; beam.vfx=vfx; beam.duration=duration;
}
void worldFeat(uint32_t actor,uint32_t target,int feat) { assert(actor==PC && target==TWIN); featured=feat; }
void worldDestroy(uint32_t id) { objects[id].flags|=WF_DESTROYED; }
bool worldEvent(uint32_t id,enum WorldEvent ev,uint32_t source) {
    assert(worldGet(id) && worldGet(source)); events[ev]++; return true;
}
float worldDistance(WorldPos a,WorldPos b) { return hypotf(a.x-b.x,a.y-b.y); }
bool worldMove(uint32_t actor,WorldPos *at,WorldPos to,float distance) {
    assert(worldGet(actor) && distance>0); *at=to; return true;
}
void worldAttack(uint32_t actor,uint32_t target) { worldEvent(target,WE_ATTACK,actor); }
uint32_t worldLocation(WorldPos pos) { location=pos; return 1; }
WorldPos worldPosition(uint32_t handle) { assert(handle==1); return location; }
static const char *sig(void *ctx,uint16_t id) { (void)ctx; return id<877?signatures[id]:NULL; }
static bool action(void *ctx,uint32_t self,uint16_t id,const NcsValue *a,uint8_t n,NcsValue *out) {
    (void)ctx;
    if(effectsAction(self,id,a,n,out)) return true;
    switch(id) {
    case 7:
        assert(!delayed && a[0].f==2.0f);
        delayed=ncs_retain(a[1].a);
        break;
    case 42: out->i=worldGet(a[0].o)!=NULL; break;
    case 49: case 50: case 55: case 56: {
        WorldObject *obj=worldGet(n?a[0].o:self);
        out->i=!obj?0:id==49?obj->hp:id==50?obj->maxHP:id==55?obj->fp:obj->maxFP;
        break;
    }
    case 98: out->i=1+(int)worldRandom(6); break;
    case 107: out->i=objects[a[0].o].race; break;
    case 126: out->i=world.partySize; break;
    case 129: out->o=W_INVALID; break; // No shape iterator was started for a single target.
    case 131: worldEvent(a[0].o,WE_SPELL,a[1].o); break;
    case 155: out->o=membersSlot(a[1].o,a[0].i); break;
    case 168: out->s=objects[a[0].o].tag; break;
    case 200:
        out->o=W_INVALID;
        for(uint32_t i=1;i<world.count;i++) if(worldGet(i) && !strcasecmp(a[0].s,objects[i].tag)) {
            out->o=i;
            break;
        }
        break;
    case 213: out->o=worldLocation(objects[a[0].o].pos); break;
    case 230: out->f=a[0].i; break;
    case 235: out->i=objects[a[0].o].faction!=objects[a[1].o].faction; break;
    case 236: out->i=objects[a[0].o].faction==objects[a[1].o].faction; break;
    case 244: assert(a[1].i==8 && !a[2].i); out->o=a[0].o; break;
    case 285: out->i=membersFeat(a[1].o,a[0].i); break;
    case 315: out->i=membersSkill(a[1].o,a[0].i); break;
    case 331: out->i=membersAbility(a[1].o,a[0].i)/2-5; break;
    case 548: out->o=PC; break;
    case 577: out->o=(unsigned)a[0].i<world.partySize?world.party[a[0].i]:W_INVALID; break;
    case 580:
        if(!strcasecmp(a[0].s,"CANDEROUS_P_IMPLANT")) out->i=previousImplant;
        else { assert(!strcasecmp(a[0].s,"CANDEROUS_CUR_IMPLANT")); out->i=currentImplant; }
        break;
    case 768: out->i=params[a[0].i-1]; break;
    case 831: out->s=dialogTag; break;
    default: fprintf(stderr,"Unhandled host action %u\n",id); return false;
    }
    return true;
}
bool worldScript(const char *ref,uint32_t self,int var,int *result) {
    (void)var;
    const NcsHost host={NULL,sig,action};
    for(unsigned i=0;i<scriptCount;i++) if(!strcasecmp(scripts[i].ref,ref)) {
        NcsResult r;
        bool ok=ncs_run(&host,scripts[i].bytes,scripts[i].size,self,0,&r);
        if(!ok) fprintf(stderr,"%s:%u: %s\n",ref,r.pc,r.error);
        if(result) *result=r.value;
        return ok;
    }
    return false;
}
static void load(FILE *f) {
    assert(effectsLoad(f));
    assert(fread(signatures,sizeof signatures,1,f)==1);
    assert(fread(&spellCount,4,1,f)==1 && spellCount<=384);
    assert(fread(spells,sizeof(*spells),spellCount,f)==spellCount);
    assert(fread(dialogRef,20,1,f)==1 && fread(dialogTag,64,1,f)==1 && fread(params,sizeof params,1,f)==1);
    assert(fread(&scriptCount,4,1,f)==1 && scriptCount<=10);
    for(unsigned i=0;i<scriptCount;i++) {
        assert(fread(scripts[i].ref,20,1,f)==1 && fread(&scripts[i].size,4,1,f)==1);
        assert(scripts[i].size<=sizeof scripts[i].bytes && fread(scripts[i].bytes,scripts[i].size,1,f)==1);
    }
    assert(fgetc(f)==EOF);
}
static void originals(void) {
    assert(worldScript(dialogRef,PC,0,NULL));
    assert(effectsModifier(TWIN,FX_MOVEMENT,-1,PC)==-20 && !effectsHas(PC,49));
    effectsTick(8.5f);
    assert(effectsHas(TWIN,49));
    effectsTick(0.5f);
    assert(!effectsHas(TWIN,49));
    objects[PC].hp=3; objects[PC].fp=2;
    assert(worldScript("a_healplayer",PC,0,NULL) && objects[PC].hp==100);
    assert(worldScript("a_forcepointheal",PC,0,NULL) && objects[PC].fp==100);
    assert(worldScript("a_don_spacesuit",PC,0,NULL));
    assert(objects[PC].appearance==279 && objects[TWIN].appearance==279);
    assert(worldScript("a_doff_disguise",PC,0,NULL));
    assert(objects[PC].appearance==21 && objects[TWIN].appearance==17);
    currentImplant=2;
    assert(worldScript("a_swapimplant",PC,0,NULL));
    assert(membersAbility(PC,0)==14);
    previousImplant=2; currentImplant=1;
    assert(worldScript("a_swapimplant",PC,0,NULL));
    assert(membersAbility(PC,0)==10 && effectsHas(PC,FX_REGEN));
    ACT(858,I(1));
    objects[PC].hp=50;
    effectsTick(5.5f); assert(objects[PC].hp==50);
    effectsTick(0.5f); assert(objects[PC].hp==54);
    previousImplant=1; currentImplant=0;
    assert(worldScript("a_swapimplant",PC,0,NULL) && !effectsHas(PC,FX_REGEN));
    objects[PC].skills[7]=3; objects[PC].stats[4]=14;
    objects[TWIN].hp=10;
    assert(effectsCastItem(PC,MED,64,TWIN,objects[TWIN].pos));
    assert(objects[TWIN].hp==25 && objects[PC].hp==54 && objects[PC].fp==100);
    assert(NOARGS(248).i==-1 && NOARGS(723).i==64);
    put(PC,ACT(250,I(3)),-1);
    assert(ACT(751,O(PC)).i && effectsCastItem(PC,MED,67,PC,objects[PC].pos));
    assert(!ACT(751,O(PC)).i);
}
static void delayedEffect(void) {
    objects[W_NPC]=objects[PC]; strcpy(objects[W_NPC].tag,"Atton");
    assert(worldScript("a_run_atton",PC,0,NULL) && delayed);
    effectsMark(delayed);
    effectsCollect();
    FILE *save=tmpfile();
    assert(save && effectsSave(save) && ncs_save(save,delayed));
    ncs_release(delayed);
    rewind(save);
    assert(effectsRestore(save));
    delayed=ncs_load(save); assert(delayed); fclose(save);
    NcsResult result;
    const NcsHost host={NULL,sig,action};
    assert(ncs_resume(&host,delayed,PC,0,&result));
    ncs_release(delayed); delayed=NULL;
    effectsCollect();
    assert(effectsModifier(W_NPC,FX_MOVEMENT,-1,W_INVALID)==50);
    effectsTick(14);
    assert(!effectsHas(W_NPC,FX_MOVEMENT));
}
static void statuses(void) {
    // Secondary droid arcs come from the first victim's chest, not OBJECT_SELF.
    NcsValue arc=ACT(207,I(2028),O(TWIN),I(BODY_CHEST),I(0));
    put(PC,ACT(199,arc,ACT(180,I(1021))),1);
    assert(beam.source==TWIN && beam.node==BODY_CHEST && beam.target==PC);
    assert(beam.vfx==2028 && beam.duration==1 && lastVFX==1021);
    effectsTick(1);
    put(TWIN,ACT(207,I(2066),O(PC),I(BODY_HAND),I(1)),1);
    assert(beam.target==W_INVALID && beam.source==PC && beam.vfx==2066);
    effectsTick(1);
    NcsValue stun=NOARGS(161),vfx=ACT(180,I(1040));
    NcsValue link=ACT(199,stun,vfx);
    put(TWIN,ACT(273,I(12)),-1);
    assert(ACT(390,O(TWIN),link).i);
    int before=visuals;
    put(TWIN,link,2);
    assert(!effectsDebilitated(TWIN) && visuals==before);
    NcsValue mixed=ACT(199,link,ACT(80,I(1),I(2)));
    assert(ACT(390,O(TWIN),mixed).i);
    put(TWIN,mixed,1);
    assert(!effectsDebilitated(TWIN) && visuals==before+1 && membersAbility(TWIN,1)==12);
    effectsTick(1);
    assert(membersAbility(TWIN,1)==10);
    put(TWIN,NOARGS(756),1);
    assert(effectsDebilitated(TWIN));
    effectsTick(1);
    ACT(867,O(TWIN),I(FX_IMMUNITY));
    put(TWIN,ACT(114,link),3);
    assert(effectsDebilitated(TWIN) && lastVFX==1040);
    NcsValue e=ACT(85,O(TWIN));
    assert(ACT(90,e).i==24 && ACT(89,e).i==1 && ACT(91,e).o==PC);
    ACT(87,O(TWIN),e);
    assert(!effectsDebilitated(TWIN) && !ACT(86,O(TWIN)).o && !ACT(88,e).i);
    put(PC,ACT(80,I(1),I(5)),4);
    put(PC,ACT(463,I(33)),1);
    put(PC,ACT(463,I(44)),4);
    effectsTick(1.5f);
    assert(objects[PC].appearance==44);
    FILE *save=tmpfile(); assert(save && effectsSave(save));
    rewind(save); effectsExit(); assert(effectsRestore(save)); fclose(save);
    effectsTick(2);
    assert(membersAbility(PC,1)==15 && objects[PC].appearance==44);
    effectsTick(0.5f);
    assert(membersAbility(PC,1)==10 && objects[PC].appearance==21);
    assert(!ACT(458,I(101)).o && !ACT(164,I(3),F(0)).o);
    assert(ACT(89,e).i==-1);
    put(PC,NOARGS(467),2);
    assert(effectsDebilitated(TWIN) && !effectsDebilitated(PC));
    assert(effectsCondition(PC,TWIN,FX_SLOW,1));
    effectsTick(2);
    assert(!effectsDebilitated(TWIN) && effectsHas(TWIN,FX_SLOW));
    effectsTick(1);
    assert(!effectsHas(TWIN,FX_SLOW));
    for(int i=0;i<200;i++) NOARGS(148);
    assert(effectsNeedsCollection());
    effectsCollect();
    assert(!ACT(88,stun).i);
}
static void damage(void) {
    objects[TWIN].hp=100;
    put(TWIN,ACT(459,I(6)),10);
    int before=events[WE_DAMAGE];
    assert(effectsDamage(PC,TWIN,25,FX_ENERGY,0)==0 && events[WE_DAMAGE]==before);
    assert(effectsDamage(PC,TWIN,25,FX_ENERGY,0)==10 && !effectsHas(TWIN,FX_SHIELD));
    put(TWIN,ACT(314,I(10)),1);
    assert(objects[TWIN].hp==100 && objects[TWIN].maxHP==110);
    put(TWIN,ACT(79,I(6)),0);
    effectsTick(1);
    assert(objects[TWIN].hp==90 && objects[TWIN].maxHP==100);
    objects[ARMOR]=(WorldObject){.type=W_ITEM,.owner=TWIN,.slot=1};
    objects[ARMOR].combat.bonus[0]=(CombatBonus){14,0,50,1};
    objects[ARMOR].combat.bonus[1]=(CombatBonus){17,0,5,1};
    assert(effectsDamage(PC,TWIN,30,FX_FIRE,0)==10);
    objects[ARMOR].combat.bonus[2]=(CombatBonus){24,8,0,0};
    assert(ACT(108,O(TWIN),I(100),I(12)).i==2);
    objects[TWIN].flags=WF_MIN_HP;
    put(TWIN,NOARGS(133),0);
    assert(objects[TWIN].hp==1 && !events[WE_DIE]);
    before=events[WE_DAMAGE];
    assert(effectsDamage(PC,TWIN,10,FX_UNIVERSAL,0)==0);
    assert(objects[TWIN].hp==1 && !events[WE_DIE] && events[WE_DAMAGE]==before+1);
    assert(world.lastDamage==0 && world.lastAttacker==PC && world.lastDamaged==TWIN);
    objects[TWIN].flags=0;
    put(TWIN,NOARGS(133),0);
    assert(objects[TWIN].hp==0 && (objects[TWIN].flags&WF_DEAD) && events[WE_DIE]==1);
    assert(world.lastKiller==PC && world.lastDamage==1 && events[WE_DYING]==1);
    put(TWIN,ACT(82,I(50)),0);
    assert(objects[TWIN].hp==50 && !(objects[TWIN].flags&WF_DEAD));
}
static void talents(void) {
    objects[PC].feats[0]=(1u<<8)|(1u<<19);
    NcsValue best=ACT(308,I(0x1104),I(6));
    assert(ACT(362,best).i==1 && ACT(363,best).i==19);
    ACT(309,best,O(TWIN)); assert(featured==19 && NOARGS(724).i==19);
    NcsValue excluded=ACT(308,I(0x1104),I(6),O(PC),I(0),I(1),I(19));
    assert(ACT(363,excluded).i==8);
    assert(!ACT(308,I(0x1104),I(2)).o);
    objects[PC].spells[0]=1u<<8;
    assert(ACT(306,ACT(301,I(8))).i && ACT(735,ACT(301,I(8))).i==0x1808);
    assert(effectsSpell(8)->userType==1 && effectsSpell(8)->range==0);
    int fp=objects[PC].fp;
    int before=visuals;
    ACT(501,I(46),O(TWIN));
    assert(visuals==before);
    assert(effectsCommand(queued.actor,queued.action,queued.target,queued.pos,queued.param)>0);
    assert(lastVFX==1040 && !effectsDebilitated(TWIN));
    assert(objects[PC].fp==fp && !ACT(304,I(8),O(TWIN)).i);
    assert(!effectsCast(PC,17,PC));
    ACT(48,I(8),O(PC));
    assert(!ACT(304,I(8),O(PC)).i && objects[PC].fp==fp);
    assert(effectsCommand(queued.actor,queued.action,queued.target,queued.pos,queued.param)>0);
    assert(objects[PC].fp==fp-(int)spells[8].value && events[WE_SPELL]==1);
    assert(ACT(304,I(8),O(PC)).i && ACT(305,ACT(85,O(PC))).i==8);
    assert(effectsModifier(PC,FX_MOVEMENT,-1,W_INVALID)==99 && effectsModifier(PC,FX_AC,-1,TWIN)==2);
    effectsTick(36);
    assert(!ACT(304,I(8),O(PC)).i && !effectsModifier(PC,FX_MOVEMENT,-1,W_INVALID));
    objects[PC].spells[268/32]|=1u<<(268%32);
    ACT(859,O(PC),I(268));
    assert(effectsForm(PC)==268 && effectsCost(PC,8)==30);
    put(PC,ACT(770,I(1)),10);
    assert(effectsCost(PC,8)==12);
    int hp=objects[PC].hp;
    fp=objects[PC].fp;
    assert(effectsCast(PC,8,PC));
    assert(objects[PC].hp==hp-12 && objects[PC].fp==fp-12);
    effectsTick(37);
    assert(ACT(304,I(8),O(PC)).i && !effectsHas(PC,FX_FORCE_BODY));
    effectsTick(17);
    assert(!ACT(304,I(8),O(PC)).i);
}
int main(int argc,char **argv) {
    assert(argc==2); FILE *f=fopen(argv[1],"rb"); assert(f); load(f); fclose(f);
    world=(World){.objects=objects,.count=ARMOR+1,.party={PC,TWIN},.partySize=2,.leader=PC};
    objects[PC]=(WorldObject){.type=W_CREATURE,.hp=100,.maxHP=100,.fp=100,.maxFP=100,.level=10,
                              .appearance=21,.stats={10,10,10,10,10,10},.race=6};
    objects[TWIN]=objects[PC]; objects[TWIN].appearance=17; strcpy(objects[TWIN].tag,"TwinSun2");
    objects[MED]=(WorldObject){.type=W_ITEM,.owner=PC,.stack=2};
    effectsInit(); originals(); delayedEffect(); statuses(); damage(); talents(); effectsExit();
    puts("PC script, dialogue, effect and talent cases passed");
    return 0;
}
