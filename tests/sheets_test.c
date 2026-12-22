#undef NDEBUG
#include <assert.h>
#include "../src/sheets.c"

static bool press(uint32_t key) { return sheetsInput(key,(touchPosition){0}); }
static void openArea(const char *module) {
    worldInit((WorldHooks){0},4711);
    COPY(world.module,module);
}
static uint32_t give(const char *ref,int quantity) {
    uint32_t id=worldSpawn(ref,W_ITEM,(WorldPos){0},worldPC(),quantity);
    assert(worldGet(id));
    return id;
}
static int held(const char *ref) {
    int count=0;
    for (unsigned i=W_FIRST;i<world.count;++i) {
        WorldObject *it=worldGet(i);
        if (carried(it) && !strcmp(it->ref,ref)) count+=it->stack;
    }
    return count;
}
static void faces(void) {
    openArea("001ebo");
    WorldObject *pc=worldGet(W_EXILE);
    // TSLRCM enables PMHA03 between PMHA06 and PMHC01 in portraits.2da.
    assert(sheetsFaceAppearance(false,4)==(bank.h.restored ? 149u : 167u));
    assert(sheetsFaceAppearance(true,8)==547);
    assert(sheetsFaceAppearance(true,sheetsFaceCount(true)-1)==667);
    assert(sheetsFaceAppearance(false,sheetsFaceCount(false)-1)==579);
    uint16_t first[32*32],other[32*32];
    for (int sex=0;sex<2;++sex) {
        pc->appearance=sex ? 91 : 136;
        const uint16_t *pixels=sheetsPortrait(W_EXILE);
        assert(pixels);
        memcpy(first,pixels,sizeof(first));
        pc->appearance=sheetsFaceAppearance(sex,0);
        pixels=sheetsPortrait(W_EXILE);
        assert(pixels && !memcmp(first,pixels,sizeof(first)));
        if (!sex) memcpy(other,pixels,sizeof(other));
        else assert(memcmp(other,pixels,sizeof(other)));
        pc->appearance=sheetsFaceAppearance(sex,sheetsFaceCount(sex)-1);
        pixels=sheetsPortrait(W_EXILE);
        assert(pixels && memcmp(first,pixels,sizeof(first)));
    }
}
static void training(void) {
    openArea("001ebo");
    WorldObject *pc=worldGet(W_EXILE);
    pc->xp=membersNextXP(W_EXILE);
    int level=pc->level,rank=pc->skills[0];
    sheetsOpen(CHARACTER);
    press(KEY_A);press(KEY_A);press(KEY_B);
    assert(pc->level==level && pc->skills[0]==rank);
    press(KEY_A);press(KEY_A);press(KEY_X);
    assert(menu.page==POWER && selected()>=0);
    int spell=selected();
    press(KEY_A);
    assert(!bit(pc->spells,spell));
    press(KEY_A);
    assert(pc->level==level+1 && pc->skills[0]==rank+1 && bit(pc->spells,spell));
    press(KEY_A);
    assert(pc->level==level+1);
}
static void equipment(void) {
    openArea("001ebo");
    uint32_t implant=give("e_imp4_02",1);
    worldGet(W_EXILE)->stats[2]=16;
    sheetsOpen(INVENTORY);
    press(KEY_A);
    assert(worldGet(implant)->slot<0);
    worldGet(W_EXILE)->stats[2]=18;
    press(KEY_A);
    assert(membersSlot(W_EXILE,9)==implant);
    uint32_t blade=give("w_melee_05",1);
    give("u_m_grip_01",1);
    sheetsOpen(EQUIPMENT);
    press(KEY_DRIGHT);press(KEY_DDOWN);press(KEY_DDOWN);
    press(KEY_A);press(KEY_DDOWN);press(KEY_A);
    assert(membersSlot(W_EXILE,4)==blade);
    press(KEY_X);
    assert(membersSlot(W_EXILE,18)==blade && membersSlot(W_EXILE,4)==W_INVALID);
    press(KEY_X);
    Request work={.kind=REQ_UPGRADE,.actor=blade,.target=W_EXILE};
    sheetsRequest(work);
    press(KEY_A);press(KEY_A);press(KEY_A);
    assert(!held("u_m_grip_01") && worldGet(blade)->combat.bonus[0].type==11);
    assert(membersSlot(W_EXILE,4)==blade);
    // Re-open to ensure an installed part isn't just state on the menu.
    sheetsRequest(work);
    press(KEY_A);press(KEY_A);press(KEY_A);
    assert(held("u_m_grip_01")==1 && !worldGet(blade)->combat.bonus[0].type);
    assert(membersSlot(W_EXILE,4)==blade);
}
static void crystals(void) {
    openArea("001ebo");
    uint32_t saber=give("g_w_lghtsbr01",1);
    give("u_l_colo_04",1);
    give("u_l_crys_16",2);
    Request work={.kind=REQ_UPGRADE,.actor=saber,.target=W_EXILE};
    sheetsRequest(work);
    press(KEY_A);press(KEY_A);press(KEY_A);
    assert(held("u_l_crys_16")==1 && worldGet(saber)->combat.bonus[1].type==38);
    // Duplicate power crystals cannot be used together. Changing the blade
    // color, however, keeps the first crystal and returns the original color.
    press(KEY_DDOWN);press(KEY_A);press(KEY_A);
    assert(held("u_l_crys_16")==1);
    press(KEY_B);press(KEY_DUP);press(KEY_DUP);press(KEY_A);press(KEY_A);
    assert(held("g_w_lghtsbr02")==1 && !held("u_l_colo_04") && held("u_l_colo_01")==1);
    assert(worldGet(saber)->combat.bonus[1].type==38);
    sheetsRequest(work);
    press(KEY_A);press(KEY_A);press(KEY_A);
    assert(held("u_l_crys_16")==2 && !worldGet(saber)->combat.bonus[1].type);
}
static void workstations(void) {
    openArea("001ebo");
    worldGet(W_EXILE)->skills[5]=20;
    worldGet(W_EXILE)->skills[7]=20;
    give("compont_00001",9);
    sheetsRequest((Request){.kind=REQ_UPGRADE,.actor=W_INVALID,.target=W_EXILE,.c=1,.name="tutitemcreate"});
    press(KEY_A);
    assert(!held("g_i_parts01") && held("compont_00001")==9);
    give("compont_00001",1);
    press(KEY_A);
    assert(held("g_i_parts01")==1 && held("compont_00001")==0);
    give("chem_00001",20);
    sheetsRequest((Request){.kind=REQ_UPGRADE,.actor=W_INVALID,.target=W_EXILE,.a=1});
    press(KEY_A);
    assert(held("g_i_medeqpmnt01")==1 && held("chem_00001")==0);
    press(KEY_X);press(KEY_A);
    assert(!held("g_i_medeqpmnt01") && held("chem_00001")==20 && held("g_i_parts01")==1);
}
static void store(void) {
    openArea("202tel");
    uint32_t id=worldSpawn("m_202_001",W_STORE,(WorldPos){0},0,1);
    sheetsRequest((Request){.kind=REQ_STORE,.actor=id,.a=10,.b=5});
    press(KEY_DDOWN);
    int unit=price(selected());
    assert(unit>0 && !strcmp(worldGet(selected())->ref,"g_i_medeqpmnt01"));
    world.credits=unit*2;
    press(KEY_Y);press(KEY_A);
    assert(held("g_i_medeqpmnt01")==2 && !world.credits);
    press(KEY_A);
    assert(held("g_i_medeqpmnt01")==2);
    press(KEY_X);
    int returned=price(selected());
    press(KEY_A);
    assert(returned>0 && world.credits==returned && held("g_i_medeqpmnt01")==1);
}
static void locksAndLoot(void) {
    openArea("001ebo");
    uint32_t id=worldSpawn("cont_tunnel",W_PLACEABLE,(WorldPos){0},0,1);
    WorldObject *box=worldGet(id);
    assert(box && (box->flags&WF_LOCKED));
    NcsValue args[]={{.type='i',.i=8},{.type='s',.s="p_t3m4"}},result;
    assert(membersAction(W_EXILE,697,args,2,&result));
    assert(membersAction(W_EXILE,11,args,1,&result) && worldPC()==W_NPC+8);
    give("g_i_secspike01",1);
    // Use the prologue droid's actual rank. An unassisted check must fail;
    // the standard tunneler from the adjacent cylinder must be enough.
    assert(membersSkill(worldPC(),6)+20<box->dc);
    Request r;
    worldUse(id);
    assert(worldPoll(&r) && r.kind==REQ_UNLOCK && r.actor==id);
    sheetsRequest(r);
    press(KEY_DUP);
    assert(press(KEY_A));
    assert(!(box->flags&WF_LOCKED) && !held("g_i_secspike01"));
    assert(worldPoll(&r) && r.kind==REQ_CONTAINER && r.actor==id);
    sheetsRequest(r);
    assert(press(KEY_X));
    assert(held("g_i_parts01")==1 && held("compont_00001")==2 && held("g_i_progspike01")==1);
    assert(!(box->flags&WF_OPEN));
}
static int detonations;
static WorldPos blastPosition;
static void explosion(uint32_t actor,WorldPos at,int effect,float duration) {
    (void)actor; (void)duration;
    if (effect==3003) {
        ++detonations;
        blastPosition=at;
    }
}
static void mineLoop(void) {
    openArea("001ebo");
    uint32_t pc=worldPC();
    world.objects[pc].skills[1]=0;
    give("g_i_trapkit004",2);
    hooks.effect=explosion;
    sheetsOpen(INVENTORY);
    uint32_t mine=world.count;
    assert(!press(KEY_A) && world.count==mine && held("g_i_trapkit004")==2);
    world.objects[pc].skills[1]=5;
    assert(press(KEY_A) && held("g_i_trapkit004")==1);
    assert(world.objects[mine].owner==pc && worldMineVisible(&world.objects[mine]));
    Request req;
    worldUse(mine); assert(worldPoll(&req) && req.kind==REQ_UNLOCK);
    sheetsRequest(req); press(KEY_DDOWN); assert(press(KEY_A));
    assert(!worldMineVisible(&world.objects[mine]) && !detonations && held("g_i_trapkit004")==2);
    sheetsOpen(INVENTORY);
    assert(press(KEY_A) && held("g_i_trapkit004")==1);
    mine=world.count-1;
    WorldObject *trap=&world.objects[mine];
    trap->owner=0;
    trap->level=100;
    trap->pos=(WorldPos){8,3,2,0};
    assert(!worldMineVisible(trap));
    trap->flags|=WF_PERCEIVED;
    assert(worldMineVisible(trap));
    worldBurn(mine);
    worldBurn(mine);
    assert(!worldMineVisible(trap) && detonations==1);
    assert(blastPosition.x==8 && blastPosition.y==3 && blastPosition.z==2);
}
static void party(void) {
    openArea("001ebo");
    NcsValue args[]={{.type='i',.i=0},{.type='s',.s="p_atton"}},result;
    assert(membersAction(W_EXILE,697,args,2,&result));
    assert(world.available&1);
    Request request={.kind=REQ_PARTY,.a=0,.b=-1};
    sheetsRequest(request);
    press(KEY_DDOWN);press(KEY_A);
    assert(!press(KEY_B) && !membersInParty(W_NPC));
    assert(press(KEY_X) && membersInParty(W_NPC));
    request.a=-1;request.c=1;
    world.selectable|=1;
    sheetsRequest(request);
    press(KEY_DDOWN);press(KEY_A);
    assert(press(KEY_B) && membersInParty(W_NPC));
}
int main(int argc,char **argv) {
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb");
    uint32_t length;
    assert(f && fread(&length,4,1,f));
    assert(!sheetsLoad(f,length-1));
    assert(!fseek(f,4,SEEK_SET) && sheetsLoad(f,length));
    assert(!fseek(f,4+length,SEEK_SET) && plotLoad(f));
    faces();training();equipment();crystals();workstations();store();party();locksAndLoot();mineLoop();
    worldExit();plotFree();sheetsExit();fclose(f);
    return 0;
}
