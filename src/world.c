#include "engine.h"
#include <stdlib.h>
#include <ctype.h>

World world;
Campaign game;
AreaState area;
WorldHooks hooks;
int runVar;
int32_t scriptParams[5];
const char *scriptString="";
static const NcsHost host={NULL,plotSignature,engineAction};
static char error[256];
static int depth;
static uint32_t caller;
static const char *running="";

typedef struct { const PlotResource *key; void *bytes; uint32_t access, users; } Cache;
static Cache cache[64];
static uint32_t counter,resident;

void worldFault(const char *code,const char *name,int n) {
    if (hooks.trace) hooks.trace(code,name,n);
    if (!error[0]) snprintf(error,sizeof(error),"%.11s / %.31s: %.64s %.63s (%d)",world.module,running,code,name,n);
}
const char *worldError(void) { return error; }
void worldClearError(void) { error[0]=0; }

uint32_t worldRandom(uint32_t count) {
    uint32_t x=game.random;
    x^=x<<13; x^=x>>17; x^=x<<5;
    game.random=x;
    return count ? (uint64_t)x*count>>32 : 0;
}

static Number *number(const char *name,bool create) {
    if (!name || !*name) return NULL;
    // Some journal scripts (notably HK's control cluster) pad a global
    // name with a trailing space. It is not a separate globalcat entry.
    size_t length=strlen(name);
    while (length && name[length-1]==' ') --length;
    if (!length || length>=sizeof(game.numbers[0].key)) return NULL;
    for (int i=game.numberCount-1;i>=0;--i) {
        Number *n=game.numbers+i;
        if (!strncasecmp(n->key,name,length) && !n->key[length]) return n;
    }
    if (!create) return NULL;
    if (game.numberCount==(int)COUNT(game.numbers)) { worldFault("global limit",name,game.numberCount); return NULL; }
    Number *n=&game.numbers[game.numberCount++];
    memcpy(n->key,name,length);
    n->key[length]=0;
    return n;
}
int worldNumber(const char *name) { Number *n=number(name,false); return n ? n->value : 0; }
void worldSetNumber(const char *name,int value) {
    Number *n=number(name,true);
    if (n && n->value!=value) {
        n->value=value;
        if (hooks.trace) hooks.trace("global",name,value);
    }
}
void worldSetBoolean(const char *name,bool value) { worldSetNumber(name,value); }

String *worldString(const char *key,bool create) {
    for (int i=0;i<game.stringCount;++i) if (!strcasecmp(game.strings[i].key,key)) return game.strings+i;
    if (!create) return NULL;
    if (game.stringCount==(int)COUNT(game.strings)) { worldFault("string limit",key,game.stringCount); return NULL; }
    String *s=game.strings+game.stringCount++;
    COPY(s->key,key);
    return s;
}

int worldLocal(uint32_t id,int index,bool boolean) {
    int key=boolean ? ~index : index;
    for (int i=area.localCount-1;i>=0;--i) if (area.locals[i].owner==id && area.locals[i].key==key) return area.locals[i].value;
    return 0;
}
void worldSetLocal(uint32_t id,int index,bool boolean,int value) {
    if (!worldGet(id) || index<0) return;
    int key=boolean ? ~index : index;
    if (boolean) value=!!value;
    for (int i=area.localCount-1;i>=0;--i) {
        Local *l=area.locals+i;
        if (l->owner==id && l->key==key) {
            if (value) l->value=value;
            else *l=area.locals[--area.localCount];
            return;
        }
    }
    if (!value) return;
    if (area.localCount==(int)COUNT(area.locals)) worldFault("local limit","",id);
    else area.locals[area.localCount++]=(Local){id,key,value};
}
void worldCopyLocals(uint32_t from,uint32_t to) {
    if (from==to) return;
    for (int i=area.localCount-1;i>=0;--i) if (area.locals[i].owner==to) area.locals[i]=area.locals[--area.localCount];
    int n=area.localCount;
    for (int i=0;i<n;++i) if (area.locals[i].owner==from) {
        Local l=area.locals[i];
        worldSetLocal(to,l.key<0 ? ~l.key : l.key,l.key<0,l.value);
    }
}

uint32_t worldLocation(WorldPos pos) {
    uint32_t id=game.locNext++%COUNT(game.locations);
    game.locations[id]=pos;
    return id+1;
}
WorldPos worldPosition(uint32_t handle) { return handle && handle<=COUNT(game.locations) ? game.locations[handle-1] : (WorldPos){0}; }

const Quest *worldQuests(int *count) { *count=game.questCount; return game.quests; }
static int findQuest(const char *name) {
    for (int i=0;i<game.questCount;++i) if (!strcasecmp(game.quests[i].tag,name)) return i;
    return -1;
}
int worldStage(const char *name) { int i=findQuest(name); return i<0 ? 0 : game.quests[i].stage; }
void worldJournal(const char *name,int stage,bool override) {
    if (!*name) return;
    int i=findQuest(name);
    if (stage<0) {
        if (i<0) return;
        --game.questCount;
        memmove(game.quests+i,game.quests+i+1,(game.questCount-i)*sizeof(Quest));
    } else {
        if (i>=0 && ((!override && game.quests[i].stage>stage) || game.quests[i].stage==stage)) return;
        if (i<0) {
            if (game.questCount==(int)COUNT(game.quests)) { worldFault("journal full",name,stage); return; }
            i=game.questCount++;
        }
        memmove(game.quests+1,game.quests,i*sizeof(Quest));
        COPY(game.quests[0].tag,name);
        game.quests[0].stage=stage;
        if (hooks.journalXP) worldReward(hooks.journalXP(name,stage),0);
    }
    if (hooks.trace) hooks.trace("journal",name,stage);
    worldMessage(stage<0 ? "Journal entry removed" : "Journal updated");
}

void worldReward(int xp,int alignment) {
    if (xp) membersXP(xp);
    if (alignment) membersAlignment(alignment);
    if (hooks.trace) {
        if (xp) hooks.trace("xp","",xp);
        if (alignment) hooks.trace("alignment","",alignment);
    }
}

void worldFormat(char *dest,size_t bytes,const char *text) {
    if (!bytes) return;
    char *end=dest+bytes-1;
    while (*text && dest<end) {
        const char *close=*text=='<' ? strchr(text,'>') : NULL;
        if (!close || close-text>=64) { *dest++=*text++; continue; }
        char key[64];
        memcpy(key,text+1,close-text-1); key[close-text-1]=0;
        const char *value=NULL;
        if (!strcasecmp(key,"FullName") || !strcasecmp(key,"FirstName") || !strcasecmp(key,"LastName") ||
            !strcasecmp(key,"PlayerName")) value=world.objects[W_EXILE].name;
        else if (!strcasecmp(key,"him/her")) value=world.objects[W_EXILE].gender ? "her" : "him";
        else if (!strcasecmp(key,"he/she")) value=world.objects[W_EXILE].gender ? "she" : "he";
        else if (!strcasecmp(key,"his/her")) value=world.objects[W_EXILE].gender ? "her" : "his";
        else if (!strncasecmp(key,"CUSTOM",6)) { String *s=worldString(key,false); value=s ? s->text : ""; }
        else if (!strncasecmp(key,"KOTOR",5) || !strncasecmp(key,"/color",6) || !strncasecmp(key,"color",5)) value="";
        if (!value) { *dest++=*text++; continue; }
        while (*value && dest<end) *dest++=*value++;
        text=close+1;
    }
    *dest=0;
}
void worldMessage(const char *text) {
    worldFormat(game.notice,sizeof(game.notice),text);
    game.noticeTime=3.0f;
    if (hooks.trace) hooks.trace("message",game.notice,0);
}
const char *worldNotice(void) { return game.noticeTime>0 ? game.notice : ""; }
static uint32_t hearing;
static int heard;
int worldListenMatch(uint32_t actor) {
    return actor && actor==hearing ? heard : -1;
}
static int patternNumber(const char *text) {
    char key[64];
    if (snprintf(key,sizeof(key),"listen:%s",text)>=(int)sizeof(key)) return -1;
    String *pattern=worldString(key,false);
    int number=pattern ? atoi(pattern->text) : -1;
    return (unsigned)number<32 ? number : -1;
}
void worldSpeak(uint32_t actor,const char *text,int volume) {
    // TALKVOLUME_SILENT_TALK and SILENT_SHOUT are AI events, not subtitles.
    if (volume<3) worldMessage(text);
    uint32_t previous=hearing, speaker=world.lastSpeaker;
    int previousMatch=heard, match=patternNumber(text), any=patternNumber("**");
    if (match<0 && any<0) {
        if (!previous) world.lastSpeaker=actor;
        return;
    }
    WorldPos source=position(actor);
    for (uint32_t i=1;i<world.count;++i) {
        ActorState *s=area.actors+i;
        if (i==actor || !s->listen) continue;
        int number=match>=0 && (s->patterns&(1u<<match)) ? match : any;
        if (number<0 || !(s->patterns&(1u<<number))) continue;
        WorldObject *o=worldGet(i);
        if (!o || o->flags&(WF_HIDDEN|WF_DEAD) || worldDistance(source,o->pos)>20) continue;
        hearing=i;
        heard=number;
        world.lastSpeaker=actor;
        worldEvent(i,WE_DIALOG,actor);
    }
    hearing=previous;
    heard=previousMatch;
    world.lastSpeaker=previous ? speaker : actor;
}
void worldFeat(uint32_t actor,uint32_t target,int feat) {
    area.actors[actor].combatFeat=feat;
    if (hooks.feat) hooks.feat(actor,target,feat);
}
void worldVisual(uint32_t actor,WorldPos pos,int effect,float duration) {
    if (hooks.effect) hooks.effect(actor,pos,effect,duration);
}
void worldBeam(uint32_t source,int node,uint32_t target,WorldPos pos,int effect,float duration) {
    if (hooks.beam) hooks.beam(source,node,target,pos,effect,duration);
}

void worldRequest(Request cmd) {
    if (game.pending==COUNT(game.requests)) { worldFault("event overflow",cmd.name,cmd.kind); return; }
    game.requests[game.pending++]=cmd;
    if (hooks.trace) hooks.trace("request",cmd.name,cmd.kind);
}
bool worldPoll(Request *out) {
    if (!game.pending) return false;
    *out=game.requests[0];
    memmove(game.requests,game.requests+1,--game.pending*sizeof(Request));
    return true;
}
bool worldBusy(void) { return game.pending || world.inDialog; }
void worldMovie(const char *ref) {
    if (!ref || !*ref) return;
    Request r={.kind=REQ_MOVIE}; COPY(r.name,ref); worldRequest(r);
}
void worldTransition(const char *module,const char *waypoint) {
    if (!module || !*module) return;
    Request r={.kind=REQ_MODULE}; COPY(r.name,module); COPY(r.other,waypoint); worldRequest(r);
}
bool worldSelectable(int planet) { return (unsigned)planet<32 && (game.selectable & game.available & (1u<<planet)); }
bool worldConversationPaused(void) { return game.conversationPaused; }
int worldCamera(void) { return game.camera; }
void worldSetCamera(int camera) { game.camera=camera; }
// SetPlayerRestrictMode limits party changes while in an environment suit.
// Walking to the next airlock must still work. NoClicksFor locks input.
bool worldFrozen(void) { return world.paused || game.controls>0; }

static uint32_t endingOwner;
void worldBegin(uint32_t actor,uint32_t target,const char *ref,int mode) {
    WorldObject *source=worldGet(actor), *dest=worldGet(target);
    if (!source) return;
    if (source->type==W_CREATURE && (source->flags&WF_DEAD)) {
        // A dying scene owner can hand an explicit follow-up to a living
        // character (Visquis → Kreia). Never start a corpse's own dialogue.
        if (!*ref || !dest || dest->type!=W_CREATURE || target==worldPC() || dest->flags&(WF_DEAD|WF_HIDDEN)) return;
        actor=target;
        target=worldPC();
        source=dest;
    }
    if (actor==worldPC() && dest && target!=actor) {
        uint32_t tmp=actor; actor=target; target=tmp;
        source=dest;
    }
    if (!*ref) {
        ref=source->talk;
        // Some restored NPCs use their OnDialogue handler for OnEndDialog.
        // Allow a handoff to a different DLG, but don't reopen the default
        // tree we just exited when its handler calls BeginConversation().
        if (actor==endingOwner && !strcasecmp(ref,game.dialogue)) return;
    }
    if (!*ref) return;
    if (world.inDialog && actor==game.scriptObject && !strcasecmp(ref,game.dialogue)) return;
    for (unsigned j=0;j<game.pending;++j) {
        const Request *queued=game.requests+j;
        if (queued->kind==REQ_DIALOG && queued->actor==actor && !strcasecmp(queued->name,ref)) return;
    }
    Request r={.kind=REQ_DIALOG,.actor=actor,.target=worldGet(target) ? target : worldPC(),.a=mode};
    COPY(r.name,ref); worldRequest(r);
}
void worldTalkEnd(uint32_t owner) {
    world.inDialog=false;
    game.conversationPaused=false;
    game.camera=-1;
    world.lastSpeaker=world.speaker;
    handoffConversation(owner);
    endingOwner=owner;
    worldEvent(owner,WE_END_DIALOG,worldPC());
    endingOwner=0;
    membersTalkEnd();
    world.speaker=world.listener=0;
}

static bool execute(uint32_t self,const char *name,const void *bytes,uint32_t size,NcsClosure *closure,int var,int *result) {
    if (depth>=32) { worldFault("nested script limit",name,depth); return false; }
    int previous=runVar;
    uint32_t obj=caller;
    const char *parent=running;
    running=name; caller=self; runVar=var; ++depth;
    if (hooks.trace) hooks.trace("script",name,self);
    NcsResult r={0};
    bool ok=closure ? ncs_resume(&host,closure,self,0,&r) : ncs_run(&host,bytes,size,self,0,&r);
    if (!ok) worldFault("script fault",r.error ? r.error : name,r.pc);
    if (result) *result=r.value;
    --depth; caller=obj; runVar=previous; running=parent;
    return ok;
}

bool worldScript(const char *ref,uint32_t self,int var,int *result) {
    if (result) *result=0;
    if (!ref || !*ref || !worldGet(self)) return false;
    const PlotResource *r=plotFind(2010,world.module,ref);
    if (!r) {
        // Reused areas may inherit an event from their source module.
        const WorldObject *source=worldGet(W_AREA);
        if (source && strcasecmp(source->ref,world.module)) r=plotFind(2010,source->ref,ref);
        if (!r) {
            if (hooks.trace) hooks.trace("absent script",ref,self);
            return false;
        }
    }
    Cache *slot=NULL;
    for (unsigned i=0;i<COUNT(cache);++i) if (cache[i].key==r) { slot=cache+i; break; }
    if (!slot) {
        if (r->size>4*1024*1024) return false;
        void *bytes=malloc(r->size);
        FILE *f=plotRead(r);
        if (!bytes || !f || !fread(bytes,r->size,1,f)) {
            free(bytes); worldFault("script I/O",ref,r->size); return false;
        }
        // Heartbeats call the AI through another script. Even when the cache
        // is full, evict cold code rather than rereading it for every NPC.
        for (unsigned i=0;i<COUNT(cache);++i) if (!cache[i].key) { slot=cache+i; break; }
        while (!slot || resident+r->size>1024*1024) {
            Cache *old=NULL;
            for (unsigned i=0;i<COUNT(cache);++i)
                if (cache[i].key && !cache[i].users && (!old || cache[i].access<old->access)) old=cache+i;
            if (!old) break;
            resident-=old->key->size; free(old->bytes); *old=(Cache){0}; slot=old;
        }
        if (!slot) {
            bool ok=execute(self,r->name,bytes,r->size,NULL,var,result);
            free(bytes); return ok;
        }
        slot->key=r; slot->bytes=bytes; resident+=r->size;
    }
    slot->access=++counter;
    ++slot->users;
    bool ok=execute(self,r->name,slot->bytes,r->size,NULL,var,result);
    --slot->users;
    return ok;
}
bool worldResume(uint32_t self,NcsClosure *closure) { return execute(self,"delayed",NULL,0,closure,0,NULL); }
bool worldTalkScript(void *ctx,const char *ref,const int32_t params[5],const char *str,bool condition) {
    (void)ctx;
    int result=0;
    memcpy(scriptParams,params,sizeof(scriptParams));
    scriptString=str ? str : "";
    bool ok=worldScript(ref,game.scriptObject ? game.scriptObject : world.speaker,0,&result);
    memset(scriptParams,0,sizeof(scriptParams)); scriptString="";
    return ok && (!condition || result!=0);
}
bool cinematicDeath;
bool worldEvent(uint32_t id,enum WorldEvent event,uint32_t source) {
    WorldObject *o=worldGet(id);
    if (event==WE_RECOVER) {
        const PlotRow *row=o ? plotRow(P_TRAPS,o->trap) : NULL;
        if (!row || !*row->trap.kit) return false;
        uint32_t kit=worldSpawn(row->trap.kit,W_ITEM,o->pos,0,1);
        return membersTransfer(kit,membersInParty(source) ? world.members.player : source);
    }
    if (o && (event==WE_ATTACK || event==WE_DAMAGE || (event==WE_SPELL && game.spellHarmful))) {
        WorldObject *attacker=worldGet(source);
        if (attacker && attacker->type==W_CREATURE && id!=source) area.actors[id].lastHostile=source;
    }
    if (o && event==WE_SPAWN && !world.loading && hooks.balance) hooks.balance(id);
    if (o && event==WE_TRAP && (o->flags&WF_TRAP)) {
        int effect=worldMineEffect(o->trap);
        if (effect) worldVisual(id,o->pos,effect,0);
    }
    if (o && event==WE_DIE) {
        if (o->type==W_CREATURE && o->race==5 && !membersInParty(id) && !(o->flags&WF_HIDDEN)) {
            WorldPos center=o->pos;
            center.z+=.65f;
            worldVisual(id,center,o->size>3 ? 4034 : 4035,0);
        }
        if (hooks.kill) hooks.kill(source,id);
    }
    if (!o || !o->scripts[event][0]) return false;
    uint32_t from=world.source, to=world.target;
    bool previous=cinematicDeath;
    if (event==WE_DIE && world.inDialog) cinematicDeath=true;
    world.source=source; world.target=id;
    bool called=worldScript(o->scripts[event],id,0,NULL);
    world.source=from; world.target=to;
    cinematicDeath=previous;
    return called;
}

void worldPlayerGlobals(void) {
    // The PC engine, not the module scripts, publishes these globalcat values.
    const WorldObject *pc=world.objects+W_EXILE;
    worldSetNumber("G_PC_Align_Val",pc->alignment);
    worldSetNumber("G_PC_LEVEL",pc->level);
}

void worldInit(WorldHooks api,uint32_t seed) {
    worldExit();
    hooks=api;
    world=(World){.count=W_FIRST,.leader=W_EXILE,.party={W_EXILE},.partySize=1,.difficulty=1,.planet=11};
    world.objects=calloc(W_LIMIT,sizeof(WorldObject));
    if (!world.objects) { worldFault("world memory","",W_LIMIT); return; }
    plotExile(world.objects+W_EXILE);
    game.random=seed ? seed : 1;
    game.camera=-1;
    for (int i=0;i<32;++i) for (int j=0;j<32;++j) game.reputation[i][j]=plotReputation(i,j);
    effectsInit();
    membersInit();
    worldPlayerGlobals();
}

void worldExit(void) {
    clearCommands(0,true);
    if (world.objects) effectsExit();
    engineFree();
    for (unsigned i=0;i<COUNT(cache);++i) free(cache[i].bytes);
    memset(cache,0,sizeof(cache)); counter=resident=0;
    free(world.objects); free(world.vertices); free(world.contents); free(world.cameras);
    world=(World){0};
    memset(&area,0,sizeof(area)); memset(&game,0,sizeof(game));
    worldClearError();
}
