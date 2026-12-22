#include "sheets.h"
#include "engine.h"
#include "skirmish.h"
#ifdef __3DS__
#include "ui.h"
#include "language.h"
#else
enum { KEY_A=1,KEY_B=2,KEY_DRIGHT=16,KEY_DLEFT=32,KEY_DUP=64,KEY_DDOWN=128,
       KEY_R=256,KEY_L=512,KEY_X=1024,KEY_Y=2048,KEY_TOUCH=1<<20 };
#endif
#include <stdlib.h>
#include <limits.h>

// Only the directory, text and rules stay resident. The much larger RGB565
// icon bank shares the campaign file; visible cards are cached across frames.
enum { CLASSES=17, LEVELS=50, NPCS=W_PUP-W_NPC, TILE=36, ROWS=6, PITCH=22, LIST_Y=72 };
typedef struct {
    uint32_t name;
    uint8_t points,skills,feats[LEVELS],powers[LEVELS],pad[2];
} Class;
typedef struct {
    uint32_t name,description;
    uint16_t icon,requires[2];
    uint8_t minimum[CLASSES],npc[NPCS],flags,pad[4];
} Ability;
typedef struct {
    Class classes[CLASSES];
    uint32_t stats[6];
    uint16_t empty[2][9];
    Ability skills[8];
} Rules;
typedef struct {
    char ref[20],module[12];
    uint32_t name,description,cost;
    uint16_t icon,sockets,color,variant[3];
    uint8_t base,level,upgrade,spike,chemical,model,pad[2];
    uint32_t classes,races,deny;
    uint16_t subraces,wearers,feats[2];
    uint8_t alignments,genders,con,reserved;
} Card;
typedef struct { uint16_t card; uint8_t skill,rank; char table[20],tag[20]; } Recipe;
typedef struct { uint16_t appearance,small,large; } Face;
typedef struct {
    char magic[4];
    uint32_t cards,feats,powers,recipes,text,icons;
    uint16_t restored;
    uint8_t faces[2];
} SheetHeader;
_Static_assert(sizeof(SheetHeader)==32 && sizeof(Face)==6 && sizeof(Class)==108 && sizeof(Ability)==48 && sizeof(Rules)==2280 &&
               sizeof(Card)==88 && sizeof(Recipe)==44,"campaign sheet record layout");
static struct {
    SheetHeader h;
    FILE *file;
    long art,portraits;
    Rules *rules;
    Ability *feats,*powers;
    Card *cards;
    Recipe *recipes;
    const Face *faces;
    const char *text;
    uint16_t portrait[32*32];
    unsigned appearance,previewIndex;
    // The title preview and in-game item grid never draw together.
    union {
        uint16_t preview[96*96];
        uint16_t tiles[15][TILE*TILE];
    };
    unsigned keys[15],next;
} bank;

void sheetsExit(void) {
    free(bank.rules);
    memset(&bank,0,sizeof(bank));
}

static bool validAbility(const Ability *a) {
    return a->name<bank.h.text && a->description<bank.h.text && a->icon<=bank.h.icons;
}

bool sheetsLoad(FILE *file,uint32_t length) {
    sheetsExit();
    SheetHeader h;
    if (!file || length<sizeof(h) || !fread(&h,sizeof(h),1,file) || memcmp(h.magic,"SHT3",4) ||
        !h.faces[0] || !h.faces[1] ||
        !h.cards || h.cards>INT16_MAX || !h.feats || h.feats>384 || !h.powers || h.powers>384 ||
        h.recipes>W_LIMIT || !h.text || h.text>8*1024*1024 || h.icons>UINT16_MAX) return false;
    unsigned faces=h.faces[0]+h.faces[1];
    size_t size=sizeof(Rules)+(h.feats+h.powers)*sizeof(Ability)+h.cards*sizeof(Card)+
                h.recipes*sizeof(Recipe)+faces*sizeof(Face)+h.text;
    size_t icons=h.icons*sizeof(bank.tiles[0]);
    size_t art=icons+faces*(sizeof(bank.portrait)+sizeof(bank.preview));
    if (sizeof(h)+size+art!=length) return false;
    bank.rules=malloc(size);
    if (!bank.rules || !fread(bank.rules,size,1,file)) goto fail;
    bank.file=file;
    bank.h=h;
    bank.art=ftell(file);
    if (bank.art<0 || bank.art>LONG_MAX-(long)art) goto fail;
    bank.portraits=bank.art+icons;
    bank.feats=(Ability *)(bank.rules+1);
    bank.powers=bank.feats+h.feats;
    bank.cards=(Card *)(bank.powers+h.powers);
    bank.recipes=(Recipe *)(bank.cards+h.cards);
    bank.faces=(const Face *)(bank.recipes+h.recipes);
    bank.text=(const char *)(bank.faces+faces);
    for (unsigned i=0;i<faces;++i) if (!bank.faces[i].appearance) goto fail;
    if (bank.text[0] || bank.text[h.text-1]) goto fail;
    for (unsigned i=0;i<CLASSES;++i) if (bank.rules->classes[i].name>=h.text) goto fail;
    for (unsigned i=0;i<6;++i) if (bank.rules->stats[i]>=h.text) goto fail;
    for (unsigned i=0;i<8;++i) if (!validAbility(bank.rules->skills+i)) goto fail;
    for (unsigned i=0;i<h.feats+h.powers;++i) if (!validAbility(bank.feats+i)) goto fail;
    for (unsigned i=0;i<h.cards;++i) {
        Card *c=bank.cards+i;
        if (c->module[11] || c->ref[19] || c->name>=h.text || c->description>=h.text ||
            c->icon>h.icons || c->color>h.cards || c->upgrade>13 || c->cost>INT_MAX) goto fail;
        for (int j=0;j<3;++j) if (c->variant[j]>h.cards) goto fail;
    }
    for (unsigned i=0;i<h.recipes;++i) {
        Recipe *r=bank.recipes+i;
        if (!r->card || r->card>h.cards || r->skill>=8 || r->table[19] || r->tag[19]) goto fail;
    }
    return true;
fail:
    sheetsExit();
    return false;
}

int sheetsFaceCount(bool female) { return bank.h.faces[female]; }

static int faceIndex(bool female,int index) {
    if (index<0 || index>=sheetsFaceCount(female)) return -1;
    return index+(female ? bank.h.faces[0] : 0);
}

unsigned sheetsFaceAppearance(bool female,int index) {
    int n=faceIndex(female,index);
    return n<0 ? 0 : bank.faces[n].appearance;
}

static long faceOffset(unsigned n) {
    return bank.portraits+n*(sizeof(bank.portrait)+sizeof(bank.preview));
}

const uint16_t *sheetsPortrait(uint32_t id) {
    const WorldObject *o=worldGet(id);
    if (!o) return NULL;
    if (id!=W_EXILE) return skirmishPortrait(o->appearance);
    if (bank.appearance && bank.appearance==o->appearance) return bank.portrait;
    for (int i=0;i<bank.h.faces[0]+bank.h.faces[1];++i) {
        const Face *f=bank.faces+i;
        if (o->appearance!=f->appearance && o->appearance!=f->small && o->appearance!=f->large) continue;
        bank.appearance=0;
        if (fseek(bank.file,faceOffset(i),SEEK_SET) || !fread(bank.portrait,sizeof(bank.portrait),1,bank.file)) return NULL;
        bank.appearance=o->appearance;
        return bank.portrait;
    }
    return NULL;
}

#ifdef __3DS__
static void tile(int x,int y,unsigned icon) {
    if (!icon || icon>bank.h.icons) return;
    unsigned n=0;
    while (n<COUNT(bank.tiles) && bank.keys[n]!=icon) ++n;
    if (n==COUNT(bank.tiles)) {
        n=bank.next++%COUNT(bank.tiles);
        bank.keys[n]=bank.previewIndex=0;
        size_t bytes=sizeof(bank.tiles[n]);
        if (fseek(bank.file,bank.art+(icon-1)*bytes,SEEK_SET) || !fread(bank.tiles[n],bytes,1,bank.file)) return;
        bank.keys[n]=icon;
    }
    uiBlit(x,y,TILE,TILE,bank.tiles[n]);
}

void sheetsDrawFace(int x,int y,bool female,int index) {
    int n=faceIndex(female,index);
    if (n<0) return;
    if (bank.previewIndex!=(unsigned)n+1) {
        memset(bank.keys,0,sizeof(bank.keys));
        bank.previewIndex=0;
        if (fseek(bank.file,faceOffset(n)+sizeof(bank.portrait),SEEK_SET) ||
            !fread(bank.preview,sizeof(bank.preview),1,bank.file)) return;
        bank.previewIndex=n+1;
    }
    uiBlit(x,y,96,96,bank.preview);
}
#endif

static const Card *card(unsigned id) { return id && id<=bank.h.cards ? bank.cards+id-1 : NULL; }
static unsigned indexOf(const Card *c) { return c ? (unsigned)(c-bank.cards)+1 : 0; }
static const Card *itemCard(const WorldObject *it) {
    if (!it || it->type!=W_ITEM) return NULL;
    // An upgraded item remembers its original module's blueprint even in a
    // later area which shadows that resref with another UTI.
    if (it->skills[6]) return card(it->skills[6]);
    unsigned lo=0,hi=bank.h.cards;
    while (lo<hi) {
        unsigned mid=(lo+hi)/2;
        if (strcasecmp(bank.cards[mid].ref,it->ref)<0) lo=mid+1;
        else hi=mid;
    }
    const Card *shared=NULL;
    for (;lo<bank.h.cards;++lo) {
        const Card *c=bank.cards+lo;
        if (strcasecmp(c->ref,it->ref)) break;
        if (!strcasecmp(c->module,world.module)) return c;
        if (!*c->module) shared=c;
    }
    return shared;
}

static const char *text(uint32_t offset) { return bank.text+offset; }
static bool carried(const WorldObject *it) { return it && it->type==W_ITEM && membersInParty(it->owner); }
static bool loose(const WorldObject *it) { return carried(it) && it->slot<0; }
static bool bit(const uint32_t *bits,unsigned id) { return id<384 && (bits[id/32]&(1u<<(id%32))); }
static int clamp(int x,int low,int high) { return x<low ? low : x>high ? high : x; }

// Pages 0..4 have the same indices as the PC toolbar. Rows store actual world
// IDs, 2DA row numbers or socket numbers, never copies of mutable objects.
enum Page { EQUIPMENT,INVENTORY,CHARACTER,ABILITIES,PARTY,FIT,BUY,SELL,LOOT,UNLOCK,
            UPGRADE,CREATE,SALVAGE,SOCKET,INSTALL,ATTRIBUTE,TRAIN,FEAT,POWER,REVIEW };
enum { SKILLS,FEATS,POWERS,DISCIPLINES };
enum { CATEGORIES=6 };
enum { CRYSTAL=0, COLOR=12, SOCKETS=6, CHEMICALS=95, COMPONENTS=96 };
static const int slots[]={9,0,3,7,1,8,5,10,4,19,18};
#ifdef __3DS__
static const char *const slotNames[2][11]={
    {"Implant","Head","Hands","Left arm","Armor","Right arm","Left hand","Belt","Right hand","Left II","Right II"},
    {"Interface","Sensors","Interface","Left arm","Plating","Right arm","Left weapon","Shield","Right weapon","Left II","Right II"}
};
static const char *const socketNames[]={"Power crystal","Lens","Emitter","Energy cell","Scope","Power pack",
    "Firing chamber","Grip","Edge","Energy cell","Overlay","Underlay","Color crystal"};
static const char *const categories[CATEGORIES]={"All items","Weapons","Armor & gear","Usable","Upgrades","Quest items"};
static const char *const disciplines[DISCIPLINES]={"Skills","Feats","Force powers"};
#endif
typedef struct {
    Request cmd;
    enum Page page;
    uint32_t actor,base,chosen,forced;
    int tab,row,count,slot,socket,filter,discipline,quantity,scroll,materials;
    uint16_t list[W_LIMIT];
    const char *message;
    struct {
        int cls,attribute,ranks[8],feat,powers[2],known,points,featsLeft,powersLeft;
    } level;
} Menu;
static Menu menu;

static WorldObject *actor(void) { return worldGet(menu.actor); }
static int selected(void) { return menu.count ? menu.list[menu.row] : -1; }
static void add(unsigned id) { menu.list[menu.count++]=id; }
static bool notice(const char *msg) { menu.message=msg; return false; }
static bool droid(void) { return actor()->race==5; }
static uint32_t equipped(int n) { return membersSlot(menu.actor,slots[n]); }
static bool canAdvance(void) {
    int xp=membersNextXP(menu.actor);
    return xp>=0 && actor()->xp>=xp && !(actor()->flags&WF_DEAD) && !world.combat;
}
static int lastClass(const WorldObject *o) {
    for (int i=2;i>=0;--i) if (o->levels[i]>0 && (unsigned)o->classes[i]<CLASSES) return i;
    return -1;
}
static bool classSkill(int index) {
    static const int feats[]={184,185,188,183,-1,186,187,189};
    const WorldObject *o=actor();
    for (int i=0;i<3;++i) if (o->levels[i] && (unsigned)o->classes[i]<CLASSES &&
        (bank.rules->classes[o->classes[i]].skills&(1u<<index))) return true;
    return bit(o->feats,feats[index]);
}
static int skillLimit(int index) { return (actor()->level+4)/(classSkill(index) ? 1 : 2); }
static int skillCost(int index) { return classSkill(index) ? 1 : 2; }
static bool trainable(int index) {
    unsigned flags=bank.rules->skills[index].flags;
    return (!droid() || (flags&1)) && (menu.actor==W_EXILE || (flags&2));
}
static bool chosenPower(int id) {
    for (int i=0;i<menu.level.known;++i) if (menu.level.powers[i]==id) return true;
    return false;
}
static bool learnable(int n,bool power) {
    const Ability *a=(power ? bank.powers : bank.feats)+n;
    WorldObject *o=actor();
    const uint32_t *bits=power ? o->spells : o->feats;
    if (!a->name || bit(bits,n) || a->minimum[menu.level.cls]>o->level+1) return false;
    if (!power && menu.actor>=W_NPC && menu.actor<W_PUP && a->npc[menu.actor-W_NPC]) return false;
    if (power && ((n==6 || n==14) && menu.actor!=W_EXILE)) return false;
    if (power && chosenPower(n)) return false;
    for (int i=0;i<2;++i) {
        int req=a->requires[i];
        if (req!=UINT16_MAX && !bit(bits,req) && !(power && chosenPower(req))) return false;
    }
    return true;
}
static void changeStat(uint16_t action,int index,int delta) {
    NcsValue args[]={{.type='o',.o=menu.actor},{.type='i',.i=index},{.type='i',.i=delta}},result;
    membersAction(menu.actor,action,args,3,&result);
}
static void setPoints(void) {
    int intelligence=actor()->stats[3]+(menu.level.attribute==3);
    int gained=bank.rules->classes[menu.level.cls].points+intelligence/2-5;
    menu.level.points=(gained<1 ? 1 : gained)+actor()->reserved;
}
static bool startTraining(void) {
    WorldObject *o=actor();
    int j=lastClass(o);
    if (!canAdvance() || j<0) return notice("Not enough experience to advance.");
    const Class *c=bank.rules->classes+o->classes[j];
    memset(&menu.level,0,sizeof(menu.level));
    menu.level.cls=o->classes[j];
    menu.level.attribute=menu.level.feat=-1;
    menu.level.featsLeft=c->feats[o->levels[j]];
    menu.level.powersLeft=c->powers[o->levels[j]];
    setPoints();
    menu.page=(o->level+1)%4 ? TRAIN : ATTRIBUTE;
    return false;
}
static bool finishTraining(void) {
    if (!canAdvance()) return notice("Level up unavailable.");
    WorldObject *o=actor();
    if (menu.level.attribute>=0) changeStat(833,menu.level.attribute,1);
    for (int i=0;i<8;++i) if (menu.level.ranks[i]) changeStat(869,i,menu.level.ranks[i]);
    o->reserved=menu.level.points;
    if (menu.level.feat>=0) membersGrantFeat(menu.actor,menu.level.feat);
    if (menu.actor>=W_NPC && menu.actor<W_PUP)
        for (unsigned i=0;i<bank.h.feats;++i) if (bank.feats[i].npc[menu.actor-W_NPC]==o->level+1)
            membersGrantFeat(menu.actor,i);
    for (int i=0;i<menu.level.known;++i) {
        int n=menu.level.powers[i];
        o->spells[n/32]|=1u<<(n%32);
    }
    // Finalize after the choices so the module's OnPlayerLevelUp can see them.
    membersLevelUp(menu.actor);
    menu.page=CHARACTER;
    return notice("Level gained.");
}

static bool allowed(unsigned mask,unsigned n) { return !mask || (n<32 && (mask&(1u<<n))); }
static const char *restriction(const Card *c) {
    if (!c) return NULL;
    const WorldObject *o=actor();
    if (!allowed(c->wearers,menu.actor-W_EXILE)) return "Restricted to another character.";
    if (!allowed(c->genders,o->gender) || !allowed(c->races,o->race) || !allowed(c->subraces,o->subrace) ||
        (c->deny && allowed(c->deny,o->subrace))) return "Restricted by race or gender.";
    if (o->stats[2]<c->con) return "Higher base Constitution required.";
    if (c->classes) {
        bool ok=false;
        for (int i=0;i<3;++i) if (o->levels[i] && allowed(c->classes,o->classes[i])) ok=true;
        if (!ok) return "Restricted to another class.";
    }
    int side=o->alignment>=60 ? 2 : o->alignment<=40 ? 3 : 1;
    if (!(c->alignments&1) && !allowed(c->alignments,side) && !(o->alignment==0 && (c->alignments&16)) &&
        !(o->alignment==100 && (c->alignments&32))) return "Restricted by alignment.";
    for (int i=0;i<2;++i) if (c->feats[i]!=UINT16_MAX && !membersFeat(menu.actor,c->feats[i]))
        return c->feats[i]<bank.h.feats ? text(bank.feats[c->feats[i]].name) : "Required feat not learned.";
    return NULL;
}

static const char *wearable(const WorldObject *it,int slot) {
    if (!it || slot<0) return NULL;
    if (it->member.flags&MF_BLOCKED) return "Cannot equip this item.";
    if (((it->member.flags&MF_HUMAN) && actor()->race!=6) || ((it->member.flags&MF_DROID) && !droid()))
        return "Cannot equip on this character.";
    if (it->member.reqFeat>=0 && !membersFeat(menu.actor,it->member.reqFeat))
        return (unsigned)it->member.reqFeat<bank.h.feats ? text(bank.feats[it->member.reqFeat].name) : "Required feat not learned.";
    const char *why=restriction(itemCard(it));
    for (int i=0;!why && i<SOCKETS;++i) why=restriction(card(it->skills[i]));
    return why;
}

static bool chooseEquipment(int slot,uint32_t id) {
    WorldObject *it=worldGet(id);
    const char *why=wearable(it,slot);
    if (why) return notice(why);
    uint32_t old=equipped(slot);
    if (old==id) return false;
    if (world.combat && slots[slot]!=4 && slots[slot]!=5 && slots[slot]<18)
        return notice("Cannot change armor during combat.");
    if (!it) {
        if (worldGet(old)) membersTransfer(old,world.members.player);
    } else if (!membersEquip(menu.actor,id,slots[slot])) return notice("Incompatible equipment or weapon pair.");
    menu.page=EQUIPMENT;
    menu.row=slot;
    return false;
}

static int stockType(void) { return menu.cmd.a ? CHEMICALS : COMPONENTS; }
static int stock(void) {
    int total=0;
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *it=worldGet(i);
        if (loose(it) && it->baseItem==(unsigned)stockType()) total+=it->stack;
    }
    return total;
}
static int cost(const Card *c) {
    int n=c->cost/(menu.cmd.a ? 2 : 20);
    return n ? n : 1;
}
static int recovered(const Card *c) {
    uint32_t user=menu.cmd.a || bank.h.restored ? menu.actor : world.members.player;
    int rank=membersSkill(user,menu.cmd.a ? 7 : 5);
    int n=cost(c)*clamp(rank,0,20)/20;
    return n ? n : 1;
}
static bool make(const Recipe *r) {
    const Card *c=card(r->card);
    if (membersSkill(menu.actor,r->skill)<r->rank) return notice("Skill rank too low.");
    int price=cost(c);
    if (stock()<price) return notice("Not enough materials.");
    uint32_t id=worldSpawn(c->ref,W_ITEM,actor()->pos,0,1);
    WorldObject *made=worldGet(id);
    if (!made) return notice("Could not create item.");
    if (*r->tag) COPY(made->tag,r->tag);
    for (uint32_t i=W_FIRST;price && i<world.count;++i) {
        WorldObject *it=worldGet(i);
        if (!loose(it) || it->baseItem!=(unsigned)stockType()) continue;
        int n=clamp(price,0,it->stack);
        membersConsume(i,n);
        price-=n;
    }
    membersTransfer(id,world.members.player);
    return notice("Item created.");
}
static bool salvage(uint32_t id) {
    WorldObject *it=worldGet(id);
    const Card *c=itemCard(it);
    for (int i=0;i<SOCKETS;++i) if (it->skills[i]) return notice("Remove upgrades first.");
    int amount=recovered(c);
    uint32_t materialId=worldSpawn(menu.cmd.a ? "chem_00001" : "compont_00001",W_ITEM,actor()->pos,0,amount);
    if (!worldGet(materialId)) return notice("Cannot recover materials.");
    membersConsume(id,1);
    membersTransfer(materialId,world.members.player);
    return notice("Item broken down.");
}

// Power crystals occupy two distinct slots. The remaining sockets follow the
// blueprint's bit order; W_ITEM.skills[] is saved with the item and is separate
// from MemberObject.skills[], which supplies live bonuses to the wearer.
static int socketType(const Card *c,int index) {
    if (c) for (int t=0;t<=COLOR;++t) if (c->sockets&(1u<<t)) {
        int count=t==CRYSTAL ? 2 : 1;
        if (index<count) return t;
        index-=count;
    }
    return -1;
}
static const Card *installed(const WorldObject *it,int n) {
    const Card *c=itemCard(it);
    if (!it->skills[n] && socketType(c,n)==COLOR) return card(c->color);
    return card(it->skills[n]);
}
static bool fits(const Card *c,const Card *mod,int n) {
    int t=socketType(c,n);
    return mod && t>=0 && mod->upgrade==t+1 && mod->level<=c->level &&
        (t!=COLOR || ((unsigned)(c->base-8)<3 && mod->variant[c->base-8]));
}
static bool blueprint(const Card *c,WorldObject *o) {
    FILE *f=plotRead(plotFind(2025,c->module,c->ref));
    uint32_t contents;
    return f && fread(&contents,4,1,f) && fread(o,sizeof(*o),1,f) && o->type==W_ITEM;
}
static bool applyMod(WorldObject *base,const WorldObject *mod) {
    MemberObject *m=&base->member;
    for (int i=0;i<6;++i) m->stats[i]+=mod->member.stats[i];
    for (int i=0;i<8;++i) m->skills[i]+=mod->member.skills[i];
    for (int i=0;i<3;++i) m->saves[i]+=mod->member.saves[i];
    for (int i=0;i<4;++i) m->properties[i]|=mod->member.properties[i];
    for (int i=0;i<12;++i) base->feats[i]|=mod->feats[i];
    m->ac+=mod->member.ac;
    unsigned next=0;
    for (unsigned i=0;i<COUNT(mod->combat.bonus);++i) if (mod->combat.bonus[i].type) {
        while (next<COUNT(base->combat.bonus) && base->combat.bonus[next].type) ++next;
        if (next>=COUNT(base->combat.bonus)) return false;
        base->combat.bonus[next++]=mod->combat.bonus[i];
    }
    return true;
}
static bool install(uint32_t id) {
    WorldObject *it=worldGet(menu.base),*part=worldGet(id);
    const Card *c=itemCard(it),*mod=itemCard(part),*old=installed(it,menu.socket);
    if (mod==old) return notice("Already installed.");
    int type=socketType(c,menu.socket);
    if (!part && type==COLOR) return notice("A color crystal must remain installed.");
    if (part && (!loose(part) || !fits(c,mod,menu.socket))) return notice("Incompatible upgrade.");
    if (type==CRYSTAL && mod && installed(it,1-menu.socket)==mod) return notice("Choose a different crystal.");
    // Rebuild every bonus from pristine templates. Removing one of two mods
    // granting the same feat must not strip the other one's contribution.
    WorldObject base,piece;
    if (!blueprint(c,&base)) return notice("Item blueprint unavailable.");
    for (int j=0;j<SOCKETS;++j) {
        const Card *addOn=j==menu.socket ? mod : card(it->skills[j]);
        if (!addOn || addOn->upgrade==COLOR+1) continue;
        if (!blueprint(addOn,&piece) || !applyMod(&base,&piece)) return notice("Cannot combine these upgrades.");
    }
    uint32_t returned=0;
    if (old) {
        returned=worldSpawn(old->ref,W_ITEM,actor()->pos,0,1);
        if (!worldGet(returned)) return notice("Could not remove upgrade.");
    }
    if (it->stack>1) {
        uint32_t rest=worldSpawn(it->ref,W_ITEM,it->pos,it->owner,1);
        if (!worldGet(rest)) {
            if (returned) worldDestroy(returned);
            return notice("Could not split stack.");
        }
        world.objects[rest]=*it;
        world.objects[rest].stack--;
        world.objects[rest].slot=-1;
        it->stack=1;
    }
    it->skills[menu.socket]=indexOf(mod);
    it->skills[6]=indexOf(c);
    if (type==COLOR) {
        const Card *variant=card(mod->variant[c->base-8]);
        if (!strcasecmp(it->tag,it->ref)) COPY(it->tag,variant->ref);
        COPY(it->ref,variant->ref);
        it->appearance=variant->model;
        if (mod==card(c->color)) it->skills[menu.socket]=0;
    }
    it->member=base.member;
    memcpy(it->feats,base.feats,sizeof(it->feats));
    memcpy(it->combat.bonus,base.combat.bonus,sizeof(it->combat.bonus));
    if (part) membersConsume(id,1);
    if (old) membersTransfer(returned,world.members.player);
    menu.page=SOCKET;
    menu.row=menu.socket;
    return notice(mod ? "Upgrade installed." : "Upgrade removed.");
}

static unsigned npcBit(uint32_t id) { return id>=W_NPC && id<W_PUP ? 1u<<(id-W_NPC) : 0; }
static int chosenCount(void) {
    int count=1;
    for (unsigned i=0;i<NPCS;++i) if (menu.chosen&(1u<<i)) ++count;
    return count;
}
static bool restrictedParty(void) {
    return menu.cmd.kind!=REQ_PARTY && (world.combat || world.restricted || world.unescapable || game.noSwitch || world.inDialog);
}
static bool selectable(uint32_t id) {
    WorldObject *o=worldGet(id);
    return o && (npcBit(id)&world.selectable&world.available) && !(o->flags&(WF_DEAD|WF_UNSELECTABLE));
}
static void openParty(void) {
    if (menu.cmd.kind==REQ_PARTY) {
        if ((unsigned)menu.cmd.a<NPCS) menu.forced|=1u<<menu.cmd.a;
        if ((unsigned)menu.cmd.b<NPCS) menu.forced|=1u<<menu.cmd.b;
    }
    menu.forced&=~npcBit(world.members.player);
    menu.chosen=menu.forced;
    for (unsigned i=0;i<world.partySize && chosenCount()<W_PARTY;++i) {
        uint32_t id=world.party[i];
        if (id!=world.members.player && (selectable(id) || restrictedParty())) menu.chosen|=npcBit(id);
    }
}
static bool toggleParty(uint32_t id) {
    if (restrictedParty()) return notice("Party changes are not allowed here.");
    unsigned bit=npcBit(id);
    if (id==world.members.player || (menu.forced&bit)) return notice("This character must stay in the party.");
    if (!selectable(id)) return notice("Character is unavailable.");
    if (!(menu.chosen&bit) && chosenCount()>=W_PARTY) return notice("Remove a party member first.");
    menu.chosen^=bit;
    return false;
}
static bool confirmParty(void) {
    if (restrictedParty()) return notice("Party changes are not allowed here.");
    if ((menu.chosen&world.available)!=menu.chosen || chosenCount()>W_PARTY) return notice("Required character unavailable.");
    for (int i=0;i<NPCS;++i) {
        uint32_t id=W_NPC+i;
        if (id==world.members.player || !membersInParty(id) || (menu.chosen&npcBit(id))) continue;
        // A shared stack looted by the outgoing companion must remain with the party.
        for (uint32_t j=W_FIRST;j<world.count;++j) {
            WorldObject *it=worldGet(j);
            if (loose(it) && it->owner==id) membersTransfer(j,world.members.player);
        }
        membersLeave(i);
    }
    for (int i=0;i<NPCS;++i) if ((menu.chosen&(1u<<i)) && !membersInParty(W_NPC+i) && !membersJoin(i))
        return notice("Could not add companion.");
    if (*menu.cmd.name) worldScript(menu.cmd.name,worldGet(menu.cmd.actor) ? menu.cmd.actor : worldPC(),1,NULL);
    return true;
}

static int category(const WorldObject *it) {
    if (!menu.filter) return true;
    const Card *c=itemCard(it);
    switch (menu.filter) {
    case 1:return it->member.slots&0x30;
    case 2:return it->member.slots && !(it->member.slots&0x30);
    case 3:return it->combat.spell!=0;
    case 4:return c && c->upgrade;
    default:return it->flags&WF_PLOT;
    }
}
static int price(uint32_t id) {
    return membersPrice(menu.cmd.actor,id,menu.page==BUY,menu.page==BUY ? menu.cmd.a : menu.cmd.b);
}
static bool canUpgrade(void) {
    return !menu.cmd.a && !menu.cmd.c;
}
static bool canCreate(void) {
    return !menu.cmd.b && !(canUpgrade() && worldGet(menu.cmd.actor));
}
static const char *recipeTable(void) {
    if (*menu.cmd.name) return menu.cmd.name;
    return menu.cmd.a ? "chemicalcreate" : "itemcreate";
}
static bool listed(uint32_t id,const WorldObject *it) {
    switch (menu.page) {
    case FIT: {
        int slot=slots[menu.slot];
        if (slot>=18) slot-=14;
        return loose(it) && (it->member.slots&(1u<<slot));
    }
    case INVENTORY:return carried(it) && (it->slot<0 || it->owner==menu.actor) && category(it);
    case BUY:case SELL:return price(id)>=0 && category(it);
    case LOOT: {
        WorldObject *owner=worldGet(menu.cmd.actor);
        return owner && it->owner==menu.cmd.actor && (!(owner->flags&WF_DEAD) || !it->combat.noDrop);
    }
    case SALVAGE: {
        if (!loose(it) || (it->flags&WF_PLOT) || it->baseItem==COMPONENTS || it->baseItem==CHEMICALS) return false;
        const Card *c=itemCard(it);
        return c && c->cost && (!menu.cmd.a || c->chemical);
    }
    case UPGRADE: {
        if (worldGet(menu.cmd.actor) ? menu.cmd.actor!=id : !carried(it)) return false;
        const Card *c=itemCard(it);
        return c && c->sockets;
    }
    case INSTALL:
        return loose(it) && fits(itemCard(worldGet(menu.base)),itemCard(it),menu.socket);
    case UNLOCK: {
        const WorldObject *obj=worldGet(menu.cmd.actor);
        if (it->baseItem==59) return obj && !(obj->flags&WF_KEY) && loose(it);
        return worldExplosive(obj,it);
    }
    default:return false;
    }
}
static void listAbilities(void) {
    WorldObject *o=actor();
    if (menu.discipline==SKILLS) {
        for (int i=0;i<8;++i) add(i);
    } else if (menu.discipline==POWERS) {
        for (unsigned i=0;i<bank.h.powers;++i) if (bank.powers[i].name && bit(o->spells,i)) add(i);
    } else {
        uint32_t known[12];
        memcpy(known,o->feats,sizeof(known));
        for (uint32_t i=W_FIRST;i<world.count;++i) {
            WorldObject *it=worldGet(i);
            if (it && it->type==W_ITEM && it->owner==menu.actor && it->slot>=0 && it->slot<18)
                for (int j=0;j<12;++j) known[j]|=it->feats[j];
        }
        for (unsigned i=0;i<bank.h.feats;++i) if (bank.feats[i].name && bit(known,i)) add(i);
    }
}
static void rebuild(void) {
    menu.count=menu.scroll=0;
    menu.quantity=1;
    if (!actor()) return;
    if (menu.cmd.kind==REQ_UPGRADE) menu.materials=stock();
    switch (menu.page) {
    case EQUIPMENT:
        for (unsigned i=0;i<COUNT(slots);++i) add(i);
        break;
    case CHARACTER:case ATTRIBUTE:
        for (int i=0;i<6;++i) add(i);
        break;
    case ABILITIES:listAbilities();break;
    case TRAIN:
        for (int i=0;i<8;++i) if (trainable(i)) add(i);
        break;
    case FEAT:case POWER: {
        bool power=menu.page==POWER;
        if (power ? menu.level.powersLeft : menu.level.featsLeft) {
            for (unsigned i=0;i<(power ? bank.h.powers : bank.h.feats);++i) if (learnable(i,power)) add(i);
        }
        if (!menu.count) {
            menu.page=power ? REVIEW : POWER;
            rebuild();
            return;
        }
        break;
    }
    case REVIEW:
        if (menu.level.attribute>=0) add(menu.level.attribute);
        for (int i=0;i<8;++i) if (menu.level.ranks[i]) add(6+i);
        if (menu.level.feat>=0) add(14+menu.level.feat);
        for (int i=0;i<menu.level.known;++i) add(398+menu.level.powers[i]);
        break;
    case PARTY:
        add(world.members.player);
        for (int i=0;i<NPCS;++i) if ((world.available&(1u<<i)) && W_NPC+i!=(int)world.members.player && worldGet(W_NPC+i)) add(W_NPC+i);
        break;
    case CREATE:
        if (!canCreate()) break;
        for (unsigned i=0;i<bank.h.recipes;++i)
            if (!strcasecmp(bank.recipes[i].table,recipeTable())) add(i);
        break;
    case SOCKET:
        for (int i=0;i<SOCKETS && socketType(itemCard(worldGet(menu.base)),i)>=0;++i) add(i);
        break;
    default:
        if (menu.page==UNLOCK) {
            const WorldObject *obj=worldGet(menu.cmd.actor);
            if (!obj) break;
            if (obj->type==W_TRIGGER) { add(0);add(1);break; }
            // Keyless, unbashable key locks only reach this sheet with a mine.
            if (!(obj->flags&WF_KEY) || *obj->key || worldBashable(obj)) {
                add(0);add(1);add(2);
            }
        }
        if (menu.page==FIT || (menu.page==INSTALL && installed(worldGet(menu.base),menu.socket) &&
            socketType(itemCard(worldGet(menu.base)),menu.socket)!=COLOR)) add(0);
        for (uint32_t i=W_FIRST;i<world.count;++i) {
            WorldObject *it=worldGet(i);
            if (it && it->type==W_ITEM && listed(i,it)) add(i);
        }
        break;
    }
    menu.row=clamp(menu.row,0,menu.count ? menu.count-1 : 0);
}

void sheetsOpen(int tab) {
    memset(&menu,0,sizeof(menu));
    menu.actor=worldPC();
    menu.page=tab;
    menu.tab=tab;
    if (tab==PARTY) openParty();
    rebuild();
}
void sheetsRequest(Request cmd) {
    memset(&menu,0,sizeof(menu));
    menu.actor=worldPC();
    menu.cmd=cmd;
    menu.tab=-1;
    switch (cmd.kind) {
    case REQ_PARTY:menu.page=PARTY;openParty();break;
    case REQ_STORE:
        worldEvent(cmd.actor,WE_OPEN,worldPC());
        menu.page=worldGet(cmd.actor) && (worldGet(cmd.actor)->member.flags&MF_SELLS) ? BUY : SELL;
        break;
    case REQ_UPGRADE:
        if (worldGet(cmd.target) && worldGet(cmd.target)->type==W_CREATURE) menu.actor=cmd.target;
        menu.page=canUpgrade() ? UPGRADE : CREATE;
        break;
    case REQ_CONTAINER:menu.page=LOOT;break;
    case REQ_UNLOCK:menu.page=UNLOCK;break;
    default:return;
    }
    rebuild();
}
static bool closeSheet(void) {
    switch (menu.cmd.kind) {
    case REQ_PARTY:
        if (!menu.cmd.c) return notice("Confirm your party to continue.");
        if (*menu.cmd.name) worldScript(menu.cmd.name,worldGet(menu.cmd.actor) ? menu.cmd.actor : worldPC(),0,NULL);
        break;
    case REQ_STORE:worldEvent(menu.cmd.actor,WE_CLOSE,worldPC());break;
    case REQ_CONTAINER:worldDoor(menu.cmd.actor,false);break;
    default:break;
    }
    return true;
}
static bool back(void) {
    switch (menu.page) {
    case FIT:menu.page=EQUIPMENT;menu.row=menu.slot;return false;
    case INSTALL:menu.page=SOCKET;menu.row=menu.socket;return false;
    case SOCKET:menu.page=UPGRADE;menu.row=0;return false;
    case ATTRIBUTE:case TRAIN:case FEAT:case POWER:case REVIEW:
        menu.page=CHARACTER;menu.row=0;
        return notice("Level up cancelled.");
    default:return closeSheet();
    }
}
static bool cycleActor(int dir) {
    if (menu.page>=ATTRIBUTE || menu.page==PARTY || menu.page==INSTALL || menu.page==SOCKET ||
        (menu.cmd.kind==REQ_UPGRADE && worldGet(menu.cmd.target))) return false;
    for (unsigned i=0;i<world.partySize;++i) if (world.party[i]==menu.actor) {
        menu.actor=world.party[(i+world.partySize+dir)%world.partySize];
        break;
    }
    if (menu.page==FIT) menu.page=EQUIPMENT;
    menu.row=0;
    return false;
}
static bool takeLoot(bool all) {
    bool taken=false;
    for (int n=0;n<menu.count;++n) {
        if (!all && n!=menu.row) continue;
        uint32_t id=menu.list[n];
        WorldObject *it=worldGet(id);
        if (it && it->owner==menu.cmd.actor && membersTransfer(id,world.members.player)) taken=true;
    }
    if (all || (taken && menu.count==1)) return closeSheet();
    return notice(taken ? "Item acquired." : "Nothing to take.");
}
static bool cast(int spell,uint32_t item) {
    if ((unsigned)spell>=bank.h.powers || effectsDebilitated(menu.actor) || (actor()->flags&WF_DEAD))
        return notice("Cannot use now.");
    const Ability *power=bank.powers+spell;
    uint32_t target=(power->flags&1) ? skirmishTarget() : menu.actor;
    if (!worldGet(target)) return notice("No hostile target selected.");
    if (item ? skirmishUse(menu.actor,item,target) : skirmishCast(menu.actor,spell,target)) return true;
    return notice("Power unavailable or invalid target.");
}
static bool useInventory(uint32_t id) {
    WorldObject *it=worldGet(id);
    if (it->baseItem==58) {
        int rank=membersSkill(menu.actor,1);
        for (unsigned j=0;j<plotCount(P_TRAPS);++j) {
            const PlotRow *row=plotRow(P_TRAPS,j);
            if (strcasecmp(row->trap.kit,it->ref)) continue;
            if (!actor()->skills[1] || rank+10<row->trap.setDC) return notice("Demolitions rank too low.");
            NcsValue args[]={{.i=j},{.o=worldLocation(actor()->pos)},{.i=rank},{.i=rank},{.o=menu.actor}},result={0};
            uint32_t before=world.count;
            engineAction(NULL,menu.actor,788,args,5,&result);
            if (world.count==before) return notice("Cannot place mine.");
            membersConsume(id,1);
            worldMessage("Mine placed.");
            return true;
        }
    }
    int power=skirmishItemSpell(id);
    if (power>=0 && (!it->member.slots || it->slot>=0)) return cast(power,id);
    if (it->slot>=0) {
        for (unsigned i=0;i<COUNT(slots);++i) if (slots[i]==it->slot) return chooseEquipment(i,0);
    }
    if (it->member.slots) {
        int best=-1;
        for (int i=0;i<9;++i) if (it->member.slots&(1u<<slots[i])) {
            if (slots[i]==5 && !worldGet(equipped(8))) continue;
            best=i;
            if (!worldGet(equipped(i))) break;
        }
        if (best>=0) return chooseEquipment(best,id);
    }
    return notice("Inspect the item on the upper screen.");
}

static bool unlock(int n) {
    uint32_t target=menu.cmd.actor;
    WorldObject *obj=worldGet(target);
    if (!obj) return true;
    if (obj->type==W_TRIGGER) {
        if (!(obj->flags&WF_TRAP)) return true;
        if (!actor()->skills[1]) return notice("Demolitions training is required.");
        NcsValue args[]={{.i=1},{.o=target},{.i=n ? 101 : 0}},result={0};
        effectsAction(menu.actor,288,args,3,&result);
        if (obj->flags&WF_TRAP) return notice("Demolitions check failed.");
        return true;
    }
    if (!(obj->flags&WF_LOCKED)) return true;
    if (n==1) {
        if (!worldBashable(obj) || obj->hp<=0 || (obj->flags&WF_DEAD)) return notice("This lock cannot be bashed.");
        worldAttack(menu.actor,target);
        return true;
    }
    if (n==2) {
        for (uint32_t i=W_FIRST;*obj->key && i<world.count;++i) {
            WorldObject *it=worldGet(i);
            if (carried(it) && (!strcasecmp(it->tag,obj->key) || !strcasecmp(it->ref,obj->key))) {
                worldDoor(target,true);
                if (worldGet(target) && !(obj->flags&WF_LOCKED) && !worldBusy()) worldUse(target);
                return true;
            }
        }
        return notice("No matching key in inventory.");
    }
    if (n>=W_FIRST && worldExplosive(obj,worldGet(n))) {
        if (!worldBlast(menu.actor,target,n)) return notice("Demolitions training is required.");
        return true;
    }
    if (obj->flags&WF_KEY) {
        if (worldBashable(obj) && worldEvent(target,WE_FAIL,menu.actor)) return true;
        return notice("A key is required.");
    }
    if (!actor()->skills[6]) return notice("Security training is required.");
    int bonus=0;
    if (n>=W_FIRST) {
        const Card *spike=itemCard(worldGet(n));
        if (!spike || !spike->spike) return notice("Tunneler unavailable.");
        bonus=spike->spike;
        membersConsume(n,1);
    }
    if (worldPick(target,menu.actor,6,bonus)) {
        if (!worldBusy()) worldUse(target);
        return true;
    }
    if (worldBusy()) return true;
    return notice("Security check failed.");
}
static bool buySell(int n) {
    bool buy=menu.page==BUY;
    if (!membersTrade(menu.cmd.actor,n,buy,buy ? menu.cmd.a : menu.cmd.b,menu.quantity))
        return notice(buy ? "Not enough credits or stock." : "This item cannot be sold.");
    return notice(buy ? "Purchase completed." : "Item sold.");
}
static bool activate(void) {
    int n=selected();
    if (menu.page==REVIEW) return finishTraining();
    if (n<0) return notice("No entries available.");
    switch (menu.page) {
    case EQUIPMENT:menu.slot=n;menu.page=FIT;menu.row=0;break;
    case FIT:return chooseEquipment(menu.slot,n);
    case INVENTORY:return useInventory(n);
    case CHARACTER:menu.row=0;return startTraining();
    case ABILITIES:
        if (menu.discipline==POWERS && effectsSpell(n) && effectsSpell(n)->userType==6) {
            NcsValue args[]={{.type='o',.o=menu.actor},{.type='i',.i=n}},result;
            effectsAction(menu.actor,859,args,2,&result);
            return notice(effectsForm(menu.actor)==n ? "Form active." : "Equip a lightsaber to use this form.");
        }
        if (menu.discipline==POWERS && n!=6 && n!=14) return cast(n,0);
        return notice("See the upper screen for details.");
    case PARTY:return toggleParty(n);
    case BUY:case SELL:return buySell(n);
    case LOOT:return takeLoot(false);
    case UNLOCK:return unlock(n);
    case UPGRADE:menu.base=n;menu.page=SOCKET;menu.row=0;break;
    case CREATE:return make(bank.recipes+n);
    case SALVAGE:return salvage(n);
    case SOCKET:menu.socket=n;menu.page=INSTALL;menu.row=0;break;
    case INSTALL:return install(n);
    case ATTRIBUTE:
        menu.level.attribute=n;
        setPoints();
        menu.page=TRAIN;menu.row=0;
        break;
    case TRAIN:
        if (actor()->skills[n]+menu.level.ranks[n]>=skillLimit(n)) return notice("Maximum rank reached.");
        if (menu.level.points<skillCost(n)) return notice("Insufficient points. X to continue.");
        menu.level.points-=skillCost(n);
        ++menu.level.ranks[n];
        break;
    case FEAT:
        menu.level.feat=n;
        menu.page=POWER;menu.row=0;
        break;
    case POWER:
        menu.level.powers[menu.level.known++]=n;
        --menu.level.powersLeft;
        menu.row=0;
        break;
    case REVIEW:break;
    }
    return false;
}
static bool secondary(void) {
    switch (menu.page) {
    case EQUIPMENT:case FIT: {
        NcsValue result;
        membersAction(menu.actor,853,NULL,0,&result);
        menu.page=EQUIPMENT;menu.row=8;
        return notice("Weapon sets exchanged.");
    }
    case INVENTORY:menu.filter=(menu.filter+1)%CATEGORIES;break;
    case CHARACTER:menu.page=ABILITIES;menu.tab=ABILITIES;menu.discipline=SKILLS;break;
    case ABILITIES:menu.discipline=(menu.discipline+1)%DISCIPLINES;break;
    case PARTY:return confirmParty();
    case BUY:case SELL:menu.page=menu.page==BUY ? SELL : BUY;menu.filter=0;break;
    case LOOT:return takeLoot(true);
    case UNLOCK:return cycleActor(1);
    case UPGRADE:if (canCreate()) menu.page=CREATE;break;
    case CREATE:if (canCreate()) menu.page=SALVAGE;break;
    case SALVAGE:menu.page=canUpgrade() ? UPGRADE : CREATE;break;
    case SOCKET:case INSTALL:return back();
    case TRAIN:menu.page=FEAT;break;
    case ATTRIBUTE:case FEAT:case POWER:case REVIEW:return startTraining();
    }
    menu.row=0;
    return false;
}

static int firstRow(void) { return menu.count>ROWS ? clamp(menu.row-ROWS/2,0,menu.count-ROWS) : 0; }
static int quantityLimit(void) {
    WorldObject *it=worldGet(selected());
    if (!it) return 1;
    int max=it->member.maxStack ? it->member.maxStack : 1;
    if (menu.page==BUY && (it->member.flags&MF_INFINITE)) return max;
    return clamp(it->stack,1,max);
}
static void selectRow(int row) {
    if (!menu.count) return;
    menu.row=(row+menu.count)%menu.count;
    menu.quantity=1;
    menu.scroll=0;
}
static bool tapTitle(void) {
    if (menu.page==BUY || menu.page==SELL) {
        menu.filter=(menu.filter+1)%CATEGORIES;
        menu.row=0;
        return false;
    }
    return cycleActor(1);
}
bool sheetsInput(uint32_t down,touchPosition touch) {
    if (!actor()) return true;
    if (!down) return false;
    int x=touch.px,y=touch.py;
    bool tap=(down&KEY_TOUCH)!=0;
    menu.message=NULL;
    if (tap && y<40 && menu.tab>=0) {
        if (x<200) sheetsOpen(x/40);
        return false;
    }
    bool done=false;
    if ((down&KEY_B) || (tap && y>=206 && x>=213)) done=back();
    else if ((down&KEY_X) || (tap && y>=206 && x>=107)) done=secondary();
    else if ((down&KEY_A) || (tap && y>=206)) done=activate();
    else if ((down&KEY_L) || (tap && y>=40 && y<LIST_Y && x<42)) cycleActor(-1);
    else if ((down&KEY_R) || (tap && y>=40 && y<LIST_Y && x>=278)) cycleActor(1);
    else if (tap && y>=40 && y<LIST_Y) tapTitle();
    else if (tap && y>=LIST_Y && y<LIST_Y+ROWS*PITCH && x<286) {
        int row=firstRow()+(y-LIST_Y)/PITCH;
        if (row==menu.row && row<menu.count) done=activate();
        else {
            if (row<menu.count) selectRow(row);
            return false;
        }
    } else if (down&KEY_Y) {
        if (menu.page==TRAIN) {
            int n=selected();
            if (n>=0 && menu.level.ranks[n]) { --menu.level.ranks[n];menu.level.points+=skillCost(n); }
        } else if (menu.page==BUY || menu.page==SELL) {
            menu.quantity=menu.quantity%quantityLimit()+1;
            return false;
        } else {
            ++menu.scroll;
            return false;
        }
    } else {
        int step=0;
        if (down&KEY_DUP) step=-1;
        if (down&KEY_DDOWN) step=1;
        if ((down&KEY_DLEFT) || (tap && x>=286 && y>=LIST_Y && y<138)) step=-ROWS;
        if ((down&KEY_DRIGHT) || (tap && x>=286 && y>=138 && y<206)) step=ROWS;
        if (step==ROWS || step==-ROWS) {
            if (step<0 && !menu.row) selectRow(menu.count-1);
            else if (step>0 && menu.row==menu.count-1) selectRow(0);
            else selectRow(clamp(menu.row+step,0,menu.count-1));
        } else if (step) selectRow(menu.row+step);
        return false;
    }
    if (done) return true;
    rebuild();
    return false;
}

#ifdef __3DS__
static const char *nameOf(const WorldObject *o) { return o ? (*o->name ? o->name : o->ref) : "Empty"; }
static const char *slotName(int n) { return slotNames[droid()][n]; }
static const char *material(void) { return menu.cmd.a ? "Chemicals" : "Components"; }
static const char *pageName(void) {
    switch (menu.page) {
    case EQUIPMENT:return "Equipment";
    case FIT:return slotName(menu.slot);
    case INVENTORY:return categories[menu.filter];
    case CHARACTER:return "Character";
    case ABILITIES:return disciplines[menu.discipline];
    case PARTY:return "Party selection";
    case BUY:return "Buy";
    case SELL:return "Sell";
    case LOOT:return "Container";
    case UNLOCK:return worldGet(menu.cmd.actor) && world.objects[menu.cmd.actor].type==W_TRIGGER ? "Mine" : "Locked";
    case UPGRADE:return "Upgrade items";
    case CREATE:return "Create items";
    case SALVAGE:return "Break down";
    case SOCKET:return "Upgrade slots";
    case INSTALL:return socketNames[socketType(itemCard(worldGet(menu.base)),menu.socket)];
    case ATTRIBUTE:return "Level up: Attributes";
    case TRAIN:return "Level up: Skills";
    case FEAT:return "Level up: Feat";
    case POWER:return "Level up: Force powers";
    case REVIEW:return "Confirm level";
    }
    return "";
}
static const char *primaryTitle(void) {
    static const char *const titles[]={
        "A  Change","A  Use / Equip","A  Level up","A  Inspect","A  Select","A  Equip",
        "A  Buy","A  Sell","A  Take","A  Attempt","A  Upgrade","A  Create","A  Break down",
        "A  Modify","A  Install","A  Increase","A  Add rank","A  Learn","A  Learn","A  Accept"
    };
    if ((menu.page==FIT || menu.page==INSTALL) && selected()==0) return "A  Remove";
    if (menu.page==ABILITIES && menu.discipline==POWERS) return "A  Use";
    if (menu.page==INVENTORY && selected()>=0 && worldGet(selected())->slot>=0 && skirmishItemSpell(selected())<0)
        return "A  Remove";
    return titles[menu.page];
}
static const char *secondTitle(void) {
    switch (menu.page) {
    case EQUIPMENT:case FIT:return "X  Swap sets";
    case INVENTORY:return "X  Filter";
    case CHARACTER:return "X  Abilities";
    case ABILITIES:return menu.discipline==SKILLS ? "X  Feats" : menu.discipline==FEATS ? "X  Powers" : "X  Skills";
    case PARTY:return "X  Confirm";
    case BUY:return "X  Sell";
    case SELL:return "X  Buy";
    case LOOT:return "X  Take all";
    case UNLOCK:return "X  Character";
    case UPGRADE:return canCreate() ? "X  Create" : "";
    case CREATE:return canCreate() ? "X  Break down" : "";
    case SALVAGE:return canUpgrade() ? "X  Upgrade" : "X  Create";
    case SOCKET:case INSTALL:return "";
    case TRAIN:return "X  Next";
    default:return "X  Restart";
    }
}
static const Ability *abilityRow(int n) {
    if (menu.page==TRAIN || (menu.page==ABILITIES && menu.discipline==SKILLS)) return bank.rules->skills+n;
    if (menu.page==FEAT || (menu.page==ABILITIES && menu.discipline==FEATS)) return bank.feats+n;
    return bank.powers+n;
}
static const WorldObject *rowObject(int n) {
    if (n<0) return NULL;
    switch (menu.page) {
    case EQUIPMENT:return worldGet(equipped(n));
    case FIT:case INVENTORY:case BUY:case SELL:case LOOT:case UPGRADE:case SALVAGE:case INSTALL:return worldGet(n);
    case UNLOCK:return n>=W_FIRST ? worldGet(n) : NULL;
    default:return NULL;
    }
}
static const Card *displayCard(const WorldObject *it) {
    const Card *c=itemCard(it);
    if (!c || (unsigned)(c->base-8)>=3) return c;
    const Card *color=card(it->skills[SOCKETS-1]);
    return color && color->upgrade==COLOR+1 ? card(color->variant[c->base-8]) : c;
}
static const Card *rowCard(int n) {
    if (n<0) return NULL;
    if (menu.page==CREATE) return card(bank.recipes[n].card);
    if (menu.page==SOCKET) return installed(worldGet(menu.base),n);
    return displayCard(rowObject(n));
}
static const char *partyStatus(uint32_t id) {
    if (id==world.members.player) return "Player";
    if (menu.forced&npcBit(id)) return "Required";
    if (menu.chosen&npcBit(id)) return "Selected";
    return selectable(id) ? "Available" : "Unavailable";
}
static void rowLabel(int n,int y,bool active) {
    u16 color=active ? GOLD : PALE;
    char value[112]="";
    const char *label="";
    int span=84;
    const WorldObject *it=rowObject(n);
    switch (menu.page) {
    case EQUIPMENT:
        span=188;
        label=slotName(n);
        COPY(value,nameOf(it));
        break;
    case CHARACTER:case ATTRIBUTE: {
        label=text(bank.rules->stats[n]);
        int score=menu.page==ATTRIBUTE ? actor()->stats[n] : membersAbility(menu.actor,n);
        if (menu.page==ATTRIBUTE) snprintf(value,sizeof(value),"%d  >  %d",score,score+1);
        else snprintf(value,sizeof(value),"%d   (%+d)",score,score/2-5);
        break;
    }
    case PARTY:
        label=nameOf(worldGet(n));
        COPY(value,partyStatus(n));
        if (!active && !selectable(n) && !(npcBit(n)&menu.chosen)) color=DIM;
        break;
    case ABILITIES:case POWER:case FEAT:case TRAIN:
        label=text(abilityRow(n)->name);
        if (menu.page==TRAIN) {
            snprintf(value,sizeof(value),"%d / %d   -%d",actor()->skills[n]+menu.level.ranks[n],skillLimit(n),skillCost(n));
        } else if (menu.page==ABILITIES && menu.discipline==SKILLS)
            snprintf(value,sizeof(value),"%+d",membersSkill(menu.actor,n));
        else if (menu.page==POWER || (menu.page==ABILITIES && menu.discipline==POWERS))
            snprintf(value,sizeof(value),"%d %s",effectsCost(menu.actor,n),languageText("FP"));
        break;
    case REVIEW:
        if (n<6) { label=text(bank.rules->stats[n]);COPY(value,"+1"); }
        else if (n<14) { label=text(bank.rules->skills[n-6].name);snprintf(value,sizeof(value),"+%d",menu.level.ranks[n-6]); }
        else if (n<398) label=text(bank.feats[n-14].name);
        else label=text(bank.powers[n-398].name);
        break;
    case SOCKET: {
        span=154;
        label=socketNames[socketType(itemCard(worldGet(menu.base)),n)];
        const Card *part=rowCard(n);
        COPY(value,part ? text(part->name) : "Empty");
        break;
    }
    case CREATE: {
        const Recipe *r=bank.recipes+n;
        const Card *c=card(r->card);
        label=text(c->name);
        if (!active && (cost(c)>menu.materials || membersSkill(menu.actor,r->skill)<r->rank)) color=DIM;
        snprintf(value,sizeof(value),"%d",cost(c));
        break;
    }
    case UNLOCK:
        if (worldGet(menu.cmd.actor) && world.objects[menu.cmd.actor].type==W_TRIGGER) label=n ? "Recover" : "Disarm";
        else label=n==0 ? "Security" : n==1 ? "Bash" : n==2 ? "Use key" : nameOf(it);
        if (n>=W_FIRST && it && it->baseItem==58) strcpy(value,"Blast");
        else if (n>=W_FIRST && itemCard(it)) snprintf(value,sizeof(value),"+%u",itemCard(it)->spike);
        break;
    default:
        label=it ? nameOf(it) : "Remove";
        if (!it) break;
        if (menu.page==BUY || menu.page==SELL) {
            snprintf(value,sizeof(value),"%d %s",price(n),languageText("cr"));
            if (!active && menu.page==BUY && price(n)>world.credits) color=DIM;
        } else if (menu.page==SALVAGE) snprintf(value,sizeof(value),"+%d",recovered(itemCard(it)));
        else if (it->slot>=0) COPY(value,"Equipped");
        else if (it->stack>1) snprintf(value,sizeof(value),"x%lu",(unsigned long)it->stack);
        else if (it->combat.capacity) snprintf(value,sizeof(value),"%u / %u",it->combat.charges,it->combat.capacity);
        break;
    }
    uiRect(6,y,277,PITCH-1,active ? 0x1248 : 0x0082);
    if (active) uiRect(6,y,3,PITCH-1,GOLD);
    uiLabel(13,y+3,*value ? 264-span : 264,label,color);
    if (*value) uiLabel(280-span,y+3,span-2,value,active ? GOLD : MINT);
}

void sheetsBottom(void) {
    uiBegin(menu.tab<0);
    uiRect(0,40,320,200,0x0041);
    if (menu.tab>=0) uiRect(3+40*menu.tab,37,34,2,GOLD);
    else {
        const char *title=menu.cmd.kind==REQ_UPGRADE ? (menu.cmd.a ? "Lab station" : "Workbench") :
                          menu.cmd.kind==REQ_PARTY ? "Party selection" : nameOf(worldGet(menu.cmd.actor));
        uiLabel(19,13,282,title,GOLD);
    }
    if (!actor()) { uiPresent();return; }
    char caption[160];
    const char *page=languageText(pageName());
    if (menu.page==PARTY) snprintf(caption,sizeof(caption),"%s     %d / %d",page,chosenCount(),W_PARTY);
    else if (menu.page==BUY || menu.page==SELL) snprintf(caption,sizeof(caption),"%s   /   %s",page,languageText(categories[menu.filter]));
    else if (menu.page==TRAIN) snprintf(caption,sizeof(caption),"%s    %s: %d     Y  %s",languageText("Skills"),
                                        languageText("Points"),menu.level.points,languageText("Undo"));
    else if (menu.page==POWER) snprintf(caption,sizeof(caption),"%s    %s: %d",languageText("Force powers"),
                                        languageText("Remaining"),menu.level.powersLeft);
    else snprintf(caption,sizeof(caption),"%s   /   %s",page,languageText(nameOf(actor())));
    bool canCycle=menu.page<ATTRIBUTE && menu.page!=PARTY && menu.page!=SOCKET && menu.page!=INSTALL &&
                  !(menu.cmd.kind==REQ_UPGRADE && worldGet(menu.cmd.target)) && world.partySize>1;
    if (canCycle) {
        uiButton(5,42,36,"L <",false);
        uiButton(279,42,36,"> R",false);
    }
    uiButton(canCycle ? 44 : 5,42,canCycle ? 232 : 310,caption,false);
    int first=firstRow();
    for (int j=0;j<ROWS && first+j<menu.count;++j) rowLabel(menu.list[first+j],LIST_Y+PITCH*j,first+j==menu.row);
    if (!menu.count) uiCenter(160,129,menu.page==REVIEW ? "Confirm level up" : "No entries",DIM);
    if (menu.count>ROWS) {
        uiButton(287,LIST_Y,28,"^",false);
        uiButton(287,176,28,"v",false);
        uiRect(298,103,5,69,0x1248);
        uiRect(297,103+60*menu.row/(menu.count-1),7,9,MINT);
    }
    uiButton(5,208,99,primaryTitle(),true);
    const char *other=secondTitle();
    if (*other) uiButton(108,208,102,other,false);
    if (menu.cmd.kind!=REQ_PARTY || menu.cmd.c) uiButton(214,208,101,menu.page>=ATTRIBUTE ? "B  Cancel" : "B  Back",false);
    uiPresent();
}

// Break long journal-like datapads and multi-paragraph feat descriptions at
// word boundaries. Y cycles the entire text, not just the first six GUI lines.
static void description(const char *source,int y,int lines) {
    const char *start=languageText(source), *p=start;
    if (!*p) return;
    for (int page=0;page<menu.scroll;++page) {
        p=uiLines(17,y,366,p,0,lines);
        if (!*p) { menu.scroll=0;p=start;break; }
    }
    p=uiLines(17,y,366,p,PALE,lines);
    if (menu.scroll || *p) uiLabel(289,215,95,*p ? "Y  More" : "Y  Start",MINT);
}
static void bar(int x,int y,int w,int value,int max,u16 color) {
    uiRect(x,y,w,4,0x1268);
    if (max>0 && value>0) uiRect(x,y,(int)((int64_t)w*clamp(value,0,max)/max),4,color);
}
static void portrait(int x,int y,uint32_t id) {
    const uint16_t *pixels=sheetsPortrait(id);
    if (pixels) uiBlit(x+2,y+2,32,32,pixels);
}
static void classLabel(int x,int y,int span,WorldObject *o) {
    char value[192]="";
    size_t pos=0;
    for (int j=0;j<3 && pos<sizeof(value);++j) if (o->levels[j] && (unsigned)o->classes[j]<CLASSES)
        pos+=snprintf(value+pos,sizeof(value)-pos,"%s%s %d",pos ? " / " : "",languageText(text(bank.rules->classes[o->classes[j]].name)),o->levels[j]);
    uiLabel(x,y,span,value,MINT);
}
static void characterCard(uint32_t id) {
    WorldObject *o=worldGet(id);
    if (!o) return;
    char line[128];
    portrait(16,39,id);
    uiLabel(61,39,190,nameOf(o),GOLD);
    classLabel(61,58,192,o);
    snprintf(line,sizeof(line),"%s  %ld / %ld",languageText("Vitality"),(long)o->hp,(long)o->maxHP);
    uiLabel(257,34,126,line,PALE);
    bar(257,50,124,o->hp,o->maxHP,0xcac9);
    snprintf(line,sizeof(line),"%s  %ld / %ld",languageText("Force"),(long)o->fp,(long)o->maxFP);
    uiLabel(257,57,126,line,PALE);
    bar(257,73,124,o->fp,o->maxFP,0x555f);
    uiRect(16,84,367,1,0x23ed);
    int next=membersNextXP(id);
    if (next>=0) snprintf(line,sizeof(line),"%s  %ld / %d",languageText("XP"),(long)o->xp,next);
    else snprintf(line,sizeof(line),"%s  %ld   %s",languageText("XP"),(long)o->xp,languageText("Max level"));
    uiLabel(16,90,178,line,next>=0 && o->xp>=next ? GOLD : MINT);
    snprintf(line,sizeof(line),"%s   %ld",languageText(o->alignment>=60 ? "Light side" : o->alignment<=40 ? "Dark side" : "Neutral"),(long)o->alignment);
    uiLabel(203,90,115,line,PALE);
    bar(320,95,61,o->alignment,100,0x555f);
    if (menu.page==PARTY) {
        if (id>=W_NPC && id<W_PUP && world.influence[id-W_NPC]>=0) {
            snprintf(line,sizeof(line),"%s   %ld",languageText("Influence"),(long)world.influence[id-W_NPC]);
            uiLabel(16,111,172,line,MINT);
            bar(16,130,148,world.influence[id-W_NPC],100,GOLD);
        }
        uiLabel(201,111,180,partyStatus(id),GOLD);
        uint32_t ids[W_PARTY]={world.members.player};
        int count=1;
        for (int i=0;i<NPCS && count<W_PARTY;++i) if (menu.chosen&(1u<<i)) ids[count++]=W_NPC+i;
        for (int i=0;i<W_PARTY;++i) {
            int x=17+i*124;
            uiRect(x,144,116,61,ids[i] ? 0x1248 : 0x00a3);
            if (ids[i]) portrait(x+40,147,ids[i]);
            uiLabel(x+4,186,109,ids[i] ? nameOf(worldGet(ids[i])) : "Empty",ids[i]==id ? GOLD : MINT);
        }
        return;
    }
    int saves[3]={o->saves[0],o->saves[1],o->saves[2]};
    int ac=0;
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *it=worldGet(i);
        if (!it || it->type!=W_ITEM || it->owner!=id || it->slot<0 || it->slot>=18) continue;
        ac+=it->member.ac;
        for (int j=0;j<3;++j) saves[j]+=it->member.saves[j];
    }
    static const char *const saveNames[]={"Fortitude","Reflex","Will"};
    static const int saveStat[]={2,1,4};
    for (int j=0;j<3;++j) {
        int score=membersAbility(id,saveStat[j]);
        int value=saves[j]+score/2-5+effectsModifier(id,FX_SAVE,j+1,0);
        snprintf(line,sizeof(line),"%s  %+d",languageText(saveNames[j]),value);
        uiLabel(16+124*j,113,120,line,PALE);
    }
    snprintf(line,sizeof(line),"%s  %+d      %s  %+d",languageText("Armor bonus"),ac+effectsModifier(id,FX_AC,-1,0),
             languageText("Attack effects"),effectsModifier(id,FX_ATTACK,0,0));
    uiLabel(16,134,366,line,MINT);
    if (menu.page==REVIEW || menu.page==ATTRIBUTE) {
        snprintf(line,sizeof(line),"%s %ld   >   %ld      %s: %d",languageText("Level"),(long)o->level,(long)o->level+1,
                 languageText("Skill points carried"),menu.level.points);
        uiLabel(16,161,366,line,GOLD);
        uiLabel(16,185,366,menu.page==REVIEW ? "A  Confirm choices     X  Start over" : "Choose one permanent attribute increase.",PALE);
    } else {
        static const char *const explains[]={
            "Melee accuracy and damage.","Ranged accuracy, Defense and Reflex saves.",
            "Vitality, Fortitude saves and implant requirements.","Skill points gained at each level.",
            "Force points, Force difficulty and Will saves.","Force points, opposite alignment costs and Persuade."
        };
        int n=selected();
        if (n<0) return;
        snprintf(line,sizeof(line),"%s   %s %d   %s %d",languageText(text(bank.rules->stats[n])),languageText("Base stat"),
                 o->stats[n],languageText("Total"),membersAbility(id,n));
        uiLabel(16,163,366,line,GOLD);
        uiLabel(16,183,366,explains[n],PALE);
    }
}

static void talentCard(int n) {
    const Ability *a=abilityRow(n);
    char line[160];
    tile(16,39,a->icon);
    uiLabel(61,39,322,text(a->name),GOLD);
    if (menu.page==TRAIN || (menu.page==ABILITIES && menu.discipline==SKILLS)) {
        int added=menu.page==TRAIN ? menu.level.ranks[n] : 0;
        snprintf(line,sizeof(line),"%s   %s %d   %s %+d   %d %s",languageText(classSkill(n) ? "Class" : "Cross-class"),
                 languageText("Rank"),actor()->skills[n]+added,languageText("Total"),
                 membersSkill(menu.actor,n)+added,skillCost(n),languageText(classSkill(n) ? "point / rank" : "points / rank"));
    } else if (menu.page==POWER || (menu.page==ABILITIES && menu.discipline==POWERS)) {
        if (effectsSpell(n) && effectsSpell(n)->userType==6)
            COPY(line,effectsForm(menu.actor)==n ? "Active form" : "A  Adopt form");
        else snprintf(line,sizeof(line),"%s  %d %s     %s  %ld / %ld",languageText("Cost"),effectsCost(menu.actor,n),
                      languageText("FP"),languageText("Force"),(long)actor()->fp,(long)actor()->maxFP);
    } else if (menu.page==FEAT) {
        snprintf(line,sizeof(line),"%s: %u",languageText("Minimum level"),a->minimum[menu.level.cls]);
    } else COPY(line,bit(actor()->feats,n) ? "Learned feat" : "Granted by equipment");
    uiLabel(61,58,322,line,MINT);
    uiRect(16,81,368,1,0x23ed);
    description(text(a->description),88,8);
}
static void itemNumbers(int x,int y,int span,const WorldObject *it) {
    if (!it) return;
    char line[160];
    if (it->member.damage) {
        int attack=0;
        for (unsigned i=0;i<COUNT(it->combat.bonus);++i) {
            CombatBonus b=it->combat.bonus[i];
            if (b.type==38) attack+=b.cost*b.param;
        }
        snprintf(line,sizeof(line),"%s %d%s   %s %+d   %s",languageText("Base damage"),it->member.damage/2,
                 it->member.damage%2 ? languageText(".5") : "",languageText("Attack"),attack,
                 (it->member.flags&MF_TWO_HANDED) ? languageText("Two hands") : "");
    } else if (it->combat.capacity) {
        snprintf(line,sizeof(line),"%s %u / %u",languageText("Charges"),it->combat.charges,it->combat.capacity);
    } else if (it->member.slots) {
        snprintf(line,sizeof(line),"%s %+d    %s %+d / %+d / %+d",languageText("Defense"),it->member.ac,languageText("Saves"),it->member.saves[0],
                 it->member.saves[1],it->member.saves[2]);
    } else snprintf(line,sizeof(line),"%s %lu     %s %lu %s",languageText("Quantity"),(unsigned long)it->stack,
                    languageText("Base value"),(unsigned long)it->cost,languageText("cr"));
    uiLabel(x,y,span,line,MINT);
}
static void gearCard(int n) {
    int active=menu.page==FIT ? menu.slot : n;
    const WorldObject *candidate=rowObject(n),*current=worldGet(equipped(active));
    const Card *c=displayCard(candidate);
    for (int j=0;j<9;++j) {
        int k=active>=9 && (j==6 || j==8) ? (j==6 ? 9 : 10) : j;
        const Card *worn=displayCard(worldGet(equipped(k)));
        int x=16+(j%3)*43,y=38+(j/3)*43;
        uiRect(x,y,41,41,k==active ? GOLD : 0x23ed);
        uiRect(x+1,y+1,39,39,0x0082);
        tile(x+2,y+2,worn ? worn->icon : bank.rules->empty[droid()][j]);
    }
    char line[128];
    portrait(151,38,menu.actor);
    uiLabel(193,38,190,slotName(active),MINT);
    uiLabel(193,57,190,nameOf(current),GOLD);
    itemNumbers(151,74,231,current);
    const char *why=wearable(candidate,active);
    if (menu.page==FIT) {
        if (c) tile(151,95,c->icon);
        uiLabel(193,95,190,candidate ? nameOf(candidate) : "Remove item",GOLD);
        itemNumbers(193,112,190,candidate);
    } else if (candidate) {
        int pos=0;
        line[0]=0;
        for (int j=0;j<6;++j) if (candidate->member.stats[j] && pos<(int)sizeof(line))
            pos+=snprintf(line+pos,sizeof(line)-pos,"%s %+d  ",languageText(text(bank.rules->stats[j])),candidate->member.stats[j]);
        uiLabel(151,97,231,line,PALE);
        if (c && c->sockets) uiLabel(151,115,231,"Upgradeable",MINT);
    }
    if (why) uiLabel(151,138,231,why,GOLD);
    else if (c && c->con) {
        snprintf(line,sizeof(line),"%s %u",languageText("Requires Constitution"),c->con);
        uiLabel(151,138,231,line,PALE);
    }
    if (c) description(text(c->description),167,3);
}
static void itemPanel(int n) {
    const WorldObject *it=rowObject(n);
    const Card *c=rowCard(n);
    const char *name=c && !it ? text(c->name) : nameOf(it);
    if (menu.page==SOCKET && !c) name="Empty slot";
    if (menu.page==INSTALL && !c) name="Remove upgrade";
    if (c) tile(16,38,c->icon);
    uiLabel(61,39,322,name,GOLD);
    char line[160]="";
    if (menu.page==CREATE) {
        const Recipe *r=bank.recipes+n;
        int rank=membersSkill(menu.actor,r->skill);
        snprintf(line,sizeof(line),"%s  %d / %u     %s  %d",languageText(text(bank.rules->skills[r->skill].name)),rank,r->rank,languageText("Cost"),cost(c));
        uiLabel(61,58,322,line,rank<r->rank || menu.materials<cost(c) ? GOLD : MINT);
    } else if (menu.page==SALVAGE) {
        snprintf(line,sizeof(line),"%s  +%d",languageText(material()),recovered(c));
        uiLabel(61,58,322,line,MINT);
    } else if (menu.page==SOCKET || menu.page==INSTALL) {
        int type=socketType(itemCard(worldGet(menu.base)),menu.page==SOCKET ? n : menu.socket);
        snprintf(line,sizeof(line),"%s  /  %s",languageText(nameOf(worldGet(menu.base))),languageText(socketNames[type]));
        uiLabel(61,58,322,line,MINT);
    } else itemNumbers(61,58,322,it);
    uiRect(16,81,368,1,0x23ed);
    if (menu.page==BUY || menu.page==SELL) {
        snprintf(line,sizeof(line),"Y  %s %d / %d   %s %lld %s   %s",languageText("Qty"),menu.quantity,quantityLimit(),
                 languageText("Total"),(long long)price(n)*menu.quantity,languageText("cr"),languageText("Tap title: filter"));
        uiLabel(16,88,366,line,GOLD);
    } else if (menu.page==UPGRADE) {
        int filled=0,total=0;
        for (int i=0;i<SOCKETS && socketType(c,i)>=0;++i) {
            ++total;
            if (installed(it,i)) ++filled;
        }
        snprintf(line,sizeof(line),"%s   %d / %d",languageText("Installed upgrades"),filled,total);
        uiLabel(16,88,366,line,PALE);
    } else if (menu.page==INVENTORY && it && it->member.slots) {
        const char *why=wearable(it,0);
        uiLabel(16,88,366,why ? why : it->slot>=0 ? "Equipped" : "Available to equip",why ? GOLD : MINT);
    } else if (menu.page==INSTALL && it) {
        const Card *previous=installed(worldGet(menu.base),menu.socket);
        snprintf(line,sizeof(line),"%s: %s",languageText("Replacing"),languageText(previous ? text(previous->name) : "Empty"));
        uiLabel(16,88,366,line,PALE);
    }
    if (c) description(text(c->description),106,7);
}
static void lockPanel(int n) {
    WorldObject *obj=worldGet(menu.cmd.actor);
    if (!obj) return;
    char line[128];
    uiIcon(18,45,DOOR);
    uiLabel(56,40,326,nameOf(obj),GOLD);
    if (obj->type==W_TRIGGER) {
        snprintf(line,sizeof(line),"%s %d     %s %ld",languageText("Demolitions"),membersSkill(menu.actor,1),
                 languageText("Difficulty"),(long)obj->dc+(n ? 10 : 0));
        uiLabel(56,60,326,line,MINT);
        description(n ? "Recover the mine for reuse." : "Disable the mine without recovering it.",111,6);
        return;
    }
    bool blast=n>=W_FIRST && worldExplosive(obj,worldGet(n));
    if (blast) snprintf(line,sizeof(line),"%s %d",languageText("Demolitions"),membersSkill(menu.actor,1));
    else snprintf(line,sizeof(line),"%s %d     %s %ld",languageText("Security"),membersSkill(menu.actor,6),languageText("Difficulty"),(long)obj->dc);
    uiLabel(56,60,326,line,MINT);
    uiRect(16,84,367,1,0x23ed);
    const Card *spike=rowCard(n);
    const char *message=n==0 ? "Attempt to pick the lock using Security." :
        n==1 ? "Attack the lock with the party leader's equipped weapon." :
        n==2 ? "Use a matching key from party inventory." : spike ? text(spike->description) : "";
    if (blast) message="Use this mine to blast the lock open.";
    else if (obj->flags&WF_KEY) uiLabel(16,91,366,"Security cannot pick this lock.",GOLD);
    description(message,111,6);
}
void sheetsTop(void) {
    if (!actor()) return;
    char status[128];
    int n=selected();
    uiLabel(16,12,210,pageName(),GOLD);
    if (menu.cmd.kind==REQ_UPGRADE) snprintf(status,sizeof(status),"%s  %d",languageText(material()),menu.materials);
    else if (menu.page==BUY || menu.page==SELL || menu.page==INVENTORY || menu.page==LOOT)
        snprintf(status,sizeof(status),"%s  %ld",languageText("Credits"),(long)world.credits);
    else if (menu.page==PARTY) snprintf(status,sizeof(status),"%s   %d / %d",languageText("Party"),chosenCount(),W_PARTY);
    else snprintf(status,sizeof(status),"%s   %s %ld",languageText(nameOf(actor())),languageText("Lv"),(long)actor()->level);
    uiLabel(237,12,146,status,MINT);
    uiRect(16,30,368,1,0x23ed);
    if (menu.page==CHARACTER || menu.page==ATTRIBUTE || menu.page==REVIEW) characterCard(menu.actor);
    else if (menu.page==PARTY) characterCard(n);
    else if (n<0) uiCenter(200,114,menu.page==LOOT ? "Empty" : "No available entries",DIM);
    else if (menu.page==EQUIPMENT || menu.page==FIT) gearCard(n);
    else if (menu.page==UNLOCK) lockPanel(n);
    else if (menu.page==ABILITIES || menu.page==TRAIN || menu.page==FEAT || menu.page==POWER) talentCard(n);
    else itemPanel(n);
    uiRect(16,211,368,1,0x23ed);
    if (menu.message) uiLabel(16,215,266,menu.message,GOLD);
    else {
        snprintf(status,sizeof(status),"%d / %d    %s",menu.count ? menu.row+1 : 0,menu.count,
                 languageText(menu.page==PARTY && restrictedParty() ? "Party locked" : menu.page==CHARACTER && canAdvance() ?
                 "Level up available" : menu.page==TRAIN ? "X  Save unused points" : "Left / Right   Page"));
        uiLabel(16,215,266,status,MINT);
    }
}
#endif
