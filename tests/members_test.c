#include "members.h"
#include "effects.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define NUM(x) ((NcsValue){.type='i',.i=(x)})
#define OBJ(x) ((NcsValue){.type='o',.o=(x)})
#define STR(x) ((NcsValue){.type='s',.s=(x)})
#define A(self,id,...) action(self,id,(NcsValue[]){__VA_ARGS__},sizeof((NcsValue[]){__VA_ARGS__})/sizeof(NcsValue))
#define PC(id,...) A(W_EXILE,id,__VA_ARGS__)

World world;
static WorldObject objects[W_LIMIT], templates[96], initial;
static WorldItem contents[128];
static uint32_t templateCount, locals[W_LIMIT], spawns[W_FIRST], acquired, lost, levelled, disturbed;
static int telosXP, fpCost, modStr, modPersuade, params[2], joined;
static char signatures[877][20];
static struct { char ref[20]; uint32_t size; uint8_t bytes[2048]; } scripts[32];
static uint32_t scriptCount;
static const char *lastMessage;
static int lightTotal,darkTotal,alignment,playerLevel;

static int *global(const char *name) {
    if (!strcasecmp(name,"G_PC_Light_Total")) return &lightTotal;
    if (!strcasecmp(name,"G_PC_Dark_Total")) return &darkTotal;
    if (!strcasecmp(name,"G_PC_Align_Val")) return &alignment;
    assert(!strcasecmp(name,"G_PC_LEVEL"));
    return &playerLevel;
}
int worldNumber(const char *name) { return *global(name); }
void worldSetNumber(const char *name,int value) { *global(name)=value; }

static NcsValue action(uint32_t self, uint16_t id, const NcsValue *args, uint8_t count) {
    NcsValue result={0};
    assert(membersAction(self,id,args,count,&result));
    assert(result.type==signatures[id][0]);
    return result;
}

static NcsValue noArgs(uint32_t self, uint16_t id) { return action(self,id,NULL,0); }

static void load(FILE *f) {
    uint32_t size;
    assert(fread(&size,4,1,f)==1);
    uint8_t *data=malloc(size);
    assert(data && fread(data,1,size,f)==size);
    assert(!membersLoad(data,size-1));
    assert(membersLoad(data,size));
    free(data);
    assert(fread(signatures,sizeof signatures,1,f)==1);
    assert(fread(&scriptCount,4,1,f)==1 && scriptCount<=32);
    for (unsigned j=0;j<scriptCount;j++) {
        assert(fread(scripts[j].ref,20,1,f)==1);
        assert(fread(&scripts[j].size,4,1,f)==1 && scripts[j].size<=sizeof scripts[j].bytes);
        assert(fread(scripts[j].bytes,1,scripts[j].size,f)==scripts[j].size);
    }
    assert(fread(&initial,sizeof initial,1,f)==1);
    assert(fread(&telosXP,4,1,f)==1 && fread(&fpCost,4,1,f)==1);
    assert(fread(&templateCount,4,1,f)==1 && templateCount<=96);
    unsigned offset=0;
    for (unsigned j=0;j<templateCount;j++) {
        uint32_t count;
        assert(fread(&count,4,1,f)==1 && offset+count<=128);
        assert(fread(&templates[j],sizeof(WorldObject),1,f)==1 && templates[j].items==count);
        assert(fread(contents+offset,sizeof(WorldItem),count,f)==count);
        templates[j].contents=offset;
        offset+=count;
    }
    assert(fgetc(f)==EOF);
}

static void reset(void) {
    world=(World){.objects=objects,.count=W_FIRST};
    objects[W_EXILE]=initial;
    lightTotal=darkTotal=0;
    alignment=initial.alignment;
    playerLevel=initial.level;
    membersInit();
}

uint32_t worldSpawn(const char *ref, uint32_t type, WorldPos pos, uint32_t owner, int count) {
    for (unsigned j=0;j<templateCount;j++) {
        const WorldObject *src=&templates[j];
        if (type!=src->type || strcasecmp(src->ref,ref)) continue;
        assert(world.count<W_LIMIT);
        uint32_t id=world.count++;
        WorldObject *o=objects+id;
        *o=*src;
        o->pos=pos;
        o->owner=owner;
        o->stack*=count;
        for (unsigned k=0;k<o->items;k++) {
            WorldItem *entry=&contents[o->contents+k];
            uint32_t it=worldSpawn(entry->ref,W_ITEM,pos,id,entry->count);
            assert(worldGet(it));
            objects[it].slot=entry->slot;
        }
        return id;
    }
    return W_INVALID;
}

void worldCopyLocals(uint32_t from, uint32_t to) { locals[to]=locals[from]; }
void worldMessage(const char *text) { lastMessage=text; }
int worldPlotXP(const char *plot) { assert(!strcasecmp(plot,"Telos_Plot_Base_XP")); return telosXP; }
int worldSpellCost(uint32_t caster, int spell) { assert(caster==W_EXILE && spell==4); return fpCost; }
WorldPos worldPosition(uint32_t handle) { return objects[handle].pos; }
int effectsModifier(uint32_t id, int effect, int subtype, uint32_t versus) {
    assert(versus==W_INVALID);
    if (id!=W_EXILE) return 0;
    if (effect==FX_ABILITY && subtype==0) return modStr;
    if (effect==FX_SKILL && subtype==4) return modPersuade;
    return 0;
}

bool worldEvent(uint32_t id, enum WorldEvent ev, uint32_t source) {
    if (ev==WE_SPAWN) { assert(id>=W_NPC && id<W_FIRST && worldGet(id)); spawns[id]++; }
    if (ev==WE_LEVEL) { assert(id==W_MODULE); levelled=noArgs(id,542).o; assert(levelled==source); }
    if (ev==WE_DISTURB) {
        disturbed=noArgs(id,353).o;
        assert(worldGet(disturbed) && disturbed==world.lastItem);
        assert(noArgs(id,352).i==0 || noArgs(id,352).i==1);
    }
    if (ev==WE_ACQUIRE) { acquired=noArgs(id,282).o; assert(acquired==world.lastItem); }
    if (ev==WE_LOSE) { lost=noArgs(id,292).o; assert(lost==world.lastItem && noArgs(id,293).o==source); }
    return true;
}

static uint32_t find(const char *tag, unsigned occurrence) {
    for (uint32_t i=W_EXILE;i<world.count;i++) {
        WorldObject *o=worldGet(i);
        if (o && !(o->flags&WF_HIDDEN) && !strcasecmp(tag,o->tag) && !occurrence--) return i;
    }
    return W_INVALID;
}

static const char *signature(void *user, uint16_t id) {
    (void)user;
    return id<877 ? signatures[id] : NULL;
}

void worldDestroy(uint32_t id) {
    assert(worldGet(id));
    membersLose(id);
    objects[id].flags|=WF_DESTROYED;
}

static bool dispatch(void *user, uint32_t self, uint16_t id, const NcsValue *args, uint8_t count, NcsValue *out) {
    (void)user;
    switch (id) {
    case 42: out->i=worldGet(args[0].o)!=NULL; break;
    case 200: out->o=find(args[0].s,args[1].i); break;
    case 238: out->o=world.members.player; break;
    case 241: worldDestroy(args[0].o); break;
    case 581: assert(!strcasecmp(args[0].s,"101PER_Atton_Joined")); joined=args[1].i; break;
    case 768: assert(args[0].i>=1 && args[0].i<=2); out->i=params[args[0].i-1]; break;
    default: return membersAction(self,id,args,count,out);
    }
    return true;
}

static int run(const char *name,int first,int second) {
    params[0]=first; params[1]=second;
    NcsHost host={.signature=signature,.action=dispatch};
    for (unsigned j=0;j<scriptCount;j++) if (!strcmp(scripts[j].ref,name)) {
        NcsResult result;
        if (!ncs_run(&host,scripts[j].bytes,scripts[j].size,W_MODULE,0,&result)) {
            fprintf(stderr,"%s at %u: %s\n",name,result.pc,result.error);
            abort();
        }
        return result.value;
    }
    abort();
}

static void prologue(void) {
    reset();
    uint32_t droid=worldSpawn("c_drdastro001",W_CREATURE,(WorldPos){.x=20},0,1);
    uint32_t blaster=membersSlot(droid,4);
    locals[droid]=71;
    assert(worldGet(blaster));
    assert(PC(697,NUM(8),STR("p_t3m4")).i && !PC(697,NUM(8),STR("p_t3m4")).i);
    uint32_t t3=W_NPC+8, cfd=W_NPC+7;
    assert((objects[t3].flags&WF_HIDDEN) && !spawns[t3]);
    assert(PC(11,NUM(8)).i && noArgs(t3,548).o==t3 && spawns[t3]==1);
    uint32_t laser=membersSlot(t3,4);
    assert(PC(286,NUM(5),OBJ(t3)).i && !PC(286,NUM(7),OBJ(t3)).i);
    assert(!PC(286,NUM(4),OBJ(t3)).i && !PC(286,NUM(2),OBJ(t3)).i);
    assert(worldGet(laser) && !strcasecmp(objects[laser].tag,"MiningLaser") && objects[laser].owner==t3);
    run("a_add3cfd",0,0);
    assert(!worldGet(droid) && locals[cfd]==71 && membersSlot(cfd,4)==blaster);
    assert(world.partySize==2 && PC(13,NUM(7)).i && PC(577,NUM(0)).o==cfd);
    assert(noArgs(cfd,548).o==t3 && noArgs(cfd,549).o==cfd && noArgs(cfd,549).o==W_INVALID);
    assert(PC(844,OBJ(cfd)).i && !PC(875,OBJ(t3)).i);
    assert(PC(11,NUM(-1)).i && world.leader==W_EXILE && PC(875,OBJ(W_EXILE)).i);
    assert(PC(695,NUM(8)).i && PC(695,NUM(7)).i);
    assert(world.partySize==1 && !worldGet(laser) && !worldGet(blaster));
    assert(!PC(697,NUM(-1),STR("p_atton")).i && !PC(697,NUM(12),STR("p_atton")).i);
    assert(PC(698,NUM(0),OBJ(W_EXILE)).o==W_INVALID);
}

static void dismissal(void) {
    reset();
    assert(PC(697,NUM(0),STR("p_atton")).i && membersJoin(0));
    uint32_t jacket=membersSlot(W_NPC,1);
    assert(worldGet(jacket));
    world.inDialog=true;
    assert(PC(695,NUM(0)).i && !PC(696,NUM(0)).i && !membersInParty(W_NPC));
    assert(find("Atton",0)==W_NPC && membersSlot(W_NPC,1)==jacket);
    noArgs(W_EXILE,876);
    assert(!PC(696,NUM(0)).i);
    membersTalkEnd();
    assert(!worldGet(W_NPC) && !worldGet(jacket));

    // Some conversations exchange the occupant of a temporary NPC slot.
    assert(PC(697,NUM(1),STR("p_baodur")).i && membersJoin(1));
    assert(PC(695,NUM(1)).i && PC(697,NUM(1),STR("p_atton")).i);
    membersTalkEnd();
    assert(PC(696,NUM(1)).i && membersJoin(1) && find("Atton",0)==W_NPC+1);
}

static void recruitment(void) {
    reset();
    assert(PC(709,NUM(0)).i==-1);
    uint32_t old=worldSpawn("p_atton",W_CREATURE,(WorldPos){.x=15},0,1);
    uint32_t jacket=membersSlot(old,1);
    run("a_addatton",0,0);
    assert(joined==1 && PC(699,NUM(0)).i && PC(709,NUM(0)).i);
    assert(worldGet(jacket) && objects[jacket].owner==W_NPC && objects[W_NPC].pos.x==15);
    assert(!run("c_influence_gt",0,50));
    run("a_influence_inc",0,1);
    assert(run("c_influence_gt",0,50) && !run("c_influence_gt",0,58));
    run("a_setinfluence",0,100);
    assert(PC(795,NUM(0)).i==100);
    PC(201,OBJ(W_EXILE),NUM(2),NUM(30),NUM(0));
    assert(objects[W_NPC].alignment==80 && PC(127,OBJ(W_EXILE)).i==2);
    assert(lightTotal==30 && !darkTotal && alignment==80);
    PC(201,OBJ(W_EXILE),NUM(1),NUM(50),NUM(1));
    assert(objects[W_EXILE].alignment==50 && objects[W_NPC].alignment==80);
    run("a_setinfluence",0,-200);
    PC(201,OBJ(W_EXILE),NUM(3),NUM(40));
    assert(objects[W_NPC].alignment==90 && PC(127,OBJ(W_EXILE)).i==3);
    assert(lightTotal==30 && darkTotal==70 && alignment==10);
    PC(708,NUM(0),NUM(0));
    assert(PC(709,NUM(0)).i==1 && PC(696,NUM(0)).i);
    int before=objects[W_NPC].level;
    run("a_makejedi",0,0);
    assert(PC(341,NUM(2),OBJ(W_NPC)).i==5 && PC(343,NUM(5),OBJ(W_NPC)).i==1);
    assert(PC(341,NUM(3),OBJ(W_NPC)).i==255 && membersFeat(W_NPC,43) && levelled==W_NPC);
    run("a_makejedi",0,0);
    assert(objects[W_NPC].level==before+1 && objects[W_NPC].maxFP>0);
    uint32_t bao=worldSpawn("p_baodur",W_CREATURE,(WorldPos){.y=6},0,1);
    uint32_t remote=worldSpawn("p_remote",W_CREATURE,(WorldPos){.y=7},0,1);
    assert(PC(694,NUM(1),OBJ(bao)).i && PC(837,NUM(0),OBJ(remote)).i);
    assert(worldGet(bao) && worldGet(remote));
    objects[bao].flags|=WF_DESTROYED;
    objects[remote].flags|=WF_DESTROYED;
    assert(PC(709,NUM(1)).i==0);
    assert(PC(698,NUM(1),OBJ(W_NPC)).o==W_NPC+1);
    assert(PC(574,NUM(1),OBJ(W_NPC+1)).i && PC(838,NUM(0),NUM(1)).i);
    assert(PC(841,OBJ(W_PUP)).o==W_NPC+1 && PC(842,OBJ(W_PUP)).i && world.partySize==3);
    assert(PC(575,NUM(1)).i && !(objects[W_NPC+1].flags&WF_HIDDEN));
    assert(PC(841,OBJ(W_PUP)).o==W_INVALID && !PC(842,OBJ(W_PUP)).i);
    assert(membersJoin(1) && PC(842,OBJ(W_PUP)).i && PC(846,NUM(1)).i);
    assert(objects[W_NPC+1].flags&WF_HIDDEN);
    assert(PC(697,NUM(6),STR("p_kreia")).i && membersJoin(6));
    assert(objects[W_NPC+6].fp>0 && !membersJoin(1));
    PC(714,STR("Telos_Plot_Base_XP"),NUM(25));
    assert(objects[W_EXILE].xp==telosXP/4*103/100);
}

static void inventory(void) {
    reset();
    run("a_givespikes",3,0);
    uint32_t spike=PC(30,OBJ(W_EXILE),STR("k_computer_spike")).o;
    assert(worldGet(spike) && spike==acquired && lastMessage && *lastMessage);
    run("a_givespikes",2,0);
    assert(PC(138,OBJ(spike)).i==5);
    run("a_ia_use_comspk",3,0);
    assert(PC(138,OBJ(spike)).i==2);
    run("a_ia_use_comspk",2,0);
    assert(!worldGet(spike) && lost==spike && PC(30,OBJ(W_EXILE),STR("K_COMPUTER_SPIKE")).o==W_INVALID);
    uint32_t comp=PC(31,STR("compont_00001"),OBJ(W_EXILE),NUM(37),NUM(1)).o;
    assert(noArgs(W_EXILE,771).i==37 && PC(29,OBJ(comp)).o==W_EXILE);
    uint32_t belt=PC(31,STR("a_belt_15"),OBJ(W_EXILE),NUM(1),NUM(0)).o;
    assert(noArgs(W_EXILE,339).o==comp);
    PC(35,OBJ(comp));
    assert(noArgs(W_EXILE,340).o==belt && PC(29,OBJ(comp)).o==W_INVALID);
    PC(34,OBJ(comp));
    assert(noArgs(W_EXILE,771).i==37);
    int strength=initial.stats[0];
    assert(!run("c_ac_str_gt",strength,0));
    PC(32,OBJ(belt),NUM(10),NUM(1));
    assert(run("c_ac_str_gt",strength,0) && membersAbility(W_EXILE,0)==strength+2);
    PC(33,OBJ(belt),NUM(1));
    assert(!run("c_ac_str_gt",strength,0));
    uint32_t saber=PC(31,STR("g_w_lghtsbr01"),OBJ(W_EXILE),NUM(1),NUM(1)).o;
    assert(!membersEquip(W_EXILE,saber,10) && membersEquip(W_EXILE,saber,4));
    noArgs(W_EXILE,853);
    assert(membersSlot(W_EXILE,4)==W_INVALID && membersSlot(W_EXILE,18)==saber);
    noArgs(W_EXILE,853);
    assert(membersSlot(W_EXILE,4)==saber);
    uint32_t coins=worldSpawn("g_i_credits005",W_ITEM,(WorldPos){0},0,1);
    PC(34,OBJ(coins));
    assert(world.credits==100 && !worldGet(coins));
}

static void store(void) {
    reset();
    uint32_t shop=worldSpawn("m_202_001",W_STORE,(WorldPos){0},0,1);
    uint32_t parts=PC(30,OBJ(shop),STR("K_REPAIR_PART")).o;
    uint32_t card=PC(30,OBJ(shop),STR("G_I_PazCard_001")).o;
    assert(worldGet(parts) && worldGet(card));
    assert(membersPrice(shop,parts,true,0)==200 && membersPrice(shop,parts,true,-10)==180);
    run("a_givecredits",500,0);
    assert(run("c_chkcredits",500,0) && !run("c_chkcredits",501,0));
    run("a_takecredits",50,0);
    assert(world.credits==450 && !membersTrade(shop,parts,true,0,3));
    assert(world.credits==450 && membersTrade(shop,parts,true,0,2));
    uint32_t bought=PC(30,OBJ(W_EXILE),STR("K_REPAIR_PART")).o;
    assert(bought==acquired && bought!=parts && objects[parts].owner==shop && objects[bought].stack==2);
    assert(membersPrice(shop,bought,false,0)==110 && world.credits==50);
    assert(membersTrade(shop,bought,false,0,1) && objects[bought].stack==1 && world.credits==160);
    assert(!membersTrade(shop,card,true,0,2) && membersTrade(shop,card,true,0,1));
    assert(world.credits==60 && objects[card].owner==W_EXILE && !membersTrade(shop,card,true,0,1));
    uint32_t plot=PC(31,STR("compont_00001"),OBJ(W_EXILE),NUM(1),NUM(1)).o;
    assert(!membersTrade(shop,plot,false,0,1));
}

static void progression(void) {
    reset();
    // Repair is usable untrained; Demolitions and Security require a rank.
    assert(!PC(870,NUM(5),OBJ(W_EXILE)).i && PC(286,NUM(5),OBJ(W_EXILE)).i);
    assert(!PC(286,NUM(1),OBJ(W_EXILE)).i && !PC(286,NUM(6),OBJ(W_EXILE)).i);
    PC(869,OBJ(W_EXILE),NUM(1),NUM(1));
    assert(PC(286,NUM(1),OBJ(W_EXILE)).i);
    int strength=initial.stats[0], reflex=initial.saves[1];
    run("a_adjust_str",2,0);
    assert(run("c_ac_str_gt",strength,0));
    modStr=-2;
    assert(!run("c_ac_str_gt",strength,0));
    modStr=0;
    run("a_mod_ref_save",1,0);
    assert(PC(493,OBJ(W_EXILE)).i==reflex+1 && PC(491,OBJ(W_EXILE)).i==initial.saves[0]);
    int persuade=membersSkill(W_EXILE,4);
    assert(!run("c_sc_per_gt",persuade,0));
    modPersuade=3;
    assert(run("c_sc_per_gt",persuade,0) && PC(870,NUM(4),OBJ(W_EXILE)).i==4);
    modPersuade=0;
    PC(869,OBJ(W_EXILE),NUM(4),NUM(2));
    assert(PC(870,NUM(4),OBJ(W_EXILE)).i==6 && run("c_sc_per_gt",persuade,0));
    PC(787,NUM(4),OBJ(W_EXILE));
    assert(PC(784,NUM(4),OBJ(W_EXILE)).i && !PC(377,NUM(4),OBJ(W_EXILE)).i);
    run("a_addforcepoints",fpCost,0);
    assert(PC(377,NUM(4),OBJ(W_EXILE)).i && objects[W_EXILE].maxFP==initial.maxFP+fpCost);
    int next=membersNextXP(W_EXILE);
    PC(393,OBJ(W_EXILE),NUM(next-1));
    assert(!membersLevelUp(W_EXILE));
    PC(393,OBJ(W_EXILE),NUM(1));
    assert(membersLevelUp(W_EXILE) && objects[W_EXILE].level==2 && levelled==W_EXILE);
    assert(playerLevel==2);
    assert(objects[W_EXILE].saves[1]==reflex+2 && membersFeat(W_EXILE,116));
    run("a_pc_jedi",0,0);
    assert(PC(341,NUM(2),OBJ(W_EXILE)).i==11 && PC(343,NUM(11),OBJ(W_EXILE)).i==1);
    assert(PC(341,NUM(0),OBJ(W_INVALID)).i==255 && PC(125,OBJ(W_INVALID)).i==-1);
    assert(PC(315,NUM(8),OBJ(W_EXILE)).i==-1 && !PC(783,NUM(-1),OBJ(W_EXILE)).i);
    NcsValue other={0};
    assert(!membersAction(W_EXILE,378,NULL,0,&other));
}

int main(int argc, char **argv) {
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb");
    assert(f);
    load(f);
    fclose(f);
    prologue();
    dismissal();
    recruitment();
    inventory();
    store();
    progression();
    puts("Party scripts, recruitment, inventory, merchant, and progression passed");
    return 0;
}
