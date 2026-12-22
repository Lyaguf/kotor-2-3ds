#include "engine.h"
#include <stdlib.h>
#include <ctype.h>

// The VM supplies arguments in NWScript declaration order. OBJECT_SELF has
// already been resolved by the VM. Never reinterpret an invalid object as PC.
#define I(n) (a[n].i)
#define O(n) (a[n].o)
#define F(n) (a[n].f)
#define S(n) (a[n].s)
#define V(n) ((WorldPos){a[n].v[0],a[n].v[1],a[n].v[2],0})
#define LOC(n) worldPosition(O(n))
#define RET(v) do { out->i=(v); return true; } while (0)
#define OBJ(v) do { uint32_t obj_=(v); out->o=worldGet(obj_) ? obj_ : W_INVALID; return true; } while (0)
#define FLOAT(v) do { out->f=(v); return true; } while (0)
#define STR(v) do { out->s=(v); return true; } while (0)
#define VEC(value) do { WorldPos vec_=(value); memcpy(out->v,&vec_,sizeof(out->v)); return true; } while (0)

static bool visible(WorldPos a,WorldPos b) { return !hooks.sight || hooks.sight(a,b); }
// Party members belong to the player's faction, not the friendly NPC
// faction in their UTC. Keep the latter for when they leave the party.
static int faction(uint32_t id) {
    return membersInParty(id) ? 0 : world.objects[id].faction;
}
static bool criterion(uint32_t candidate,uint32_t origin,int key,int value) {
    WorldObject *o=worldGet(candidate);
    if (!o) return false;
    switch (key) {
        case -1:return true;
        case 0:return o->race==value;
        case 1:return (candidate==world.members.player)==!!value;
        case 2:return o->classes[0]==value || o->classes[1]==value || o->classes[2]==value;
        case 3:{ int r=worldReputation(origin,candidate); return value==(r>=90 ? 0 : r<=10 ? 1 : 2); }
        case 4:return !(o->flags&WF_DEAD)==!!value;
        case 5: case 6:{
            NcsValue args[2]={{.type='i',.i=value},{.type='o',.o=candidate}},result={.type='i'};
            return effectsAction(origin,304,args,2,&result) && (key==5)==!!result.i;
        }
        case 7:{
            WorldPos from=position(origin);
            bool seen=visible(from,o->pos), heard=worldDistance(from,o->pos)<12;
            const bool modes[]={seen&&heard,!seen&&!heard,heard&&!seen,seen&&!heard,!heard,heard,!seen,seen};
            return (unsigned)value<COUNT(modes) && modes[value];
        }
        default:return false;
    }
}
static uint32_t nearest(uint32_t from,uint32_t types,const char *tag,int nth,const NcsValue *criteria) {
    if (!worldGet(from) || nth<1 || (unsigned)nth>=world.count) return W_INVALID;
    WorldPos p=position(from);
    float previous=-1;
    uint32_t last=0;
    for (int j=0;j<nth;++j) {
        uint32_t best=W_INVALID;
        float closest=INFINITY;
        for (uint32_t i=W_EXILE;i<world.count;++i) {
            WorldObject *o=worldGet(i);
            if (!o || from==i || o->owner || o->flags&WF_HIDDEN || !(o->type&types) || (tag && strcasecmp(o->tag,tag))) continue;
            float d=worldDistance(p,o->pos);
            if (d>=closest || d<previous || (d==previous && i<=last)) continue;
            if (criteria && !(criterion(i,from,criteria[0].i,criteria[1].i) && criterion(i,from,criteria[4].i,criteria[5].i) && criterion(i,from,criteria[6].i,criteria[7].i))) continue;
            best=i; closest=d;
        }
        if (best==W_INVALID) return best;
        last=best; previous=closest;
    }
    return last;
}
static uint32_t iterate(uint16_t id,uint32_t self,const NcsValue *a) {
    bool shape=id==128 || id==129, zone=id==262 || id==263;
    uint32_t *cursor=shape ? &area.shapeCursor : zone ? &area.zoneCursor : &area.areaCursor;
    if (id==93 || id==128 || id==262) *cursor=W_EXILE-1;
    uint32_t filter=shape ? I(4) : I(1);
    for (++*cursor;*cursor<world.count;++*cursor) {
        WorldObject *o=worldGet(*cursor);
        if (!o || (o->owner && o->type==W_ITEM) || o->flags&WF_HIDDEN || !(o->type&filter)) continue;
        if (!zone && !shape && o->type==W_CREATURE && (o->flags&WF_DEAD) && !(o->flags&WF_PERSIST_BODY)) continue;
        if (zone && !worldInside(worldGet(O(0)),o->pos)) continue;
        if (shape) {
            WorldPos p=LOC(2), pos=o->pos;
            if (I(0)==0) pos.z=p.z;
            if (I(0)==2) {
                float half=F(1)*.5f;
                if (fabsf(p.x-pos.x)>half || fabsf(p.y-pos.y)>half || fabsf(p.z-pos.z)>half) continue;
            } else if (worldDistance(p,pos)>F(1)) continue;
            if (I(0)==1 || I(0)==3) {
                WorldPos from=V(5);
                if (!from.x && !from.y && !from.z) from=position(self);
                if (cosf((bearing(from,pos)-bearing(from,p))*RAD)<0.7071f) continue;
            }
            if (I(3) && !visible(p,pos)) continue;
        }
        return *cursor;
    }
    return W_INVALID;
}

static int currentAction(uint32_t id) {
    if (!worldGet(id)) return 65535;
    ActorState *s=area.actors+id;
    if (s->attack) return 3;
    switch (s->action) {
        case 20: case 21: case 22: case 23: case 167: case 382: case 383:return 0;
        case 37:return 3;
        case 43:return 5;
        case 44:return 6;
        case 48:return 4;
        case 483:return 13;
        case 202:return 36;
        default:return 65535;
    }
}
static void audio(int id,int row,const char *ref) { if (hooks.audio) hooks.audio(id,row,ref); }
static void setMask(uint32_t *mask,int index,int value) {
    if ((unsigned)index<32) *mask=value ? *mask|(1u<<index) : *mask&~(1u<<index);
}
static void textBox(int ref,const char *icon) {
    Request r={.kind=REQ_MESSAGE,.a=ref}; COPY(r.name,icon); worldRequest(r);
}
static void signalEvent(uint32_t target,uint32_t value,uint32_t self) {
    uint32_t event=world.userEvent;
    if (value&0x80000000u) {
        game.spellCaster=(value>>16)&0xfff; game.spellHarmful=(value>>30)&1;
        world.lastSpell=value&0xffff;
        worldEvent(target,WE_SPELL,game.spellCaster);
    } else {
        world.userEvent=value;
        worldEvent(target,WE_USER,self);
    }
    world.userEvent=event;
}

bool engineAction(void *ctx,uint32_t self,uint16_t id,const NcsValue *a,uint8_t argc,NcsValue *out) {
    (void)ctx;
    if (membersAction(self,id,a,argc,out) || effectsAction(self,id,a,argc,out)) return true;
    WorldObject *me=worldGet(self), *o=argc && a[0].type=='o' ? worldGet(O(0)) : NULL;
    ActorState *state=o ? area.actors+O(0) : NULL;
    if (out->type=='o') out->o=W_INVALID;
    if (out->type=='s') out->s="";
    static char buffer[8192];
    Command *q;
    switch (id) {
        case 0: RET(I(0)>0 ? worldRandom(I(0)) : 0);
        case 1: case 582: if (hooks.trace) hooks.trace("print",S(0),self); break;
        case 3: snprintf(buffer,sizeof(buffer),"%*.*f",I(1)>100 ? 100 : (int)I(1),I(2)>30 ? 30 : (int)I(2),F(0)); STR(buffer);
        case 6: if (o && !state->noCommand) worldResume(O(0),a[1].a); break;
        case 7: case 294:
            if ((q=queueCommand(self,id))) {
                q->parallel=id==7; q->remaining=id==7 ? F(0) : 0;
                q->closure=ncs_retain(a[id==7].a);
            }
            break;
        case 8: worldScript(S(0),O(1),I(2),NULL); break;
        case 9: clearCommands(self,false); break;
        case 10: if (me) me->pos.yaw=F(0); break;
        case 14: world.unescapable=I(0)!=0; break;
        case 15: RET(world.unescapable);
        case 16: RET((13+(int)(world.clock/120))%24);
        case 17: RET((int)(world.clock*.5f)%60);
        case 18: RET((int)(world.clock*30)%60);
        case 19: RET((int)fmodf(world.clock*30000,1000));
        case 20: case 43: case 44: case 196: case 205: case 206: case 379: case 483: case 484:
            worldAction(self,id,argc ? O(0) : 0,(WorldPos){0},-1,0); break;
        case 21: case 22: case 23: case 382: case 383:
            if ((q=queueCommand(self,id))) {
                q->run=I(1);
                if (id==21 || id==382) q->pos=LOC(0);
                else { q->target=O(0); q->range=F(2); }
                if (id==382 || id==383) q->remaining=F(argc-1);
            }
            break;
        case 24: OBJ(o ? W_AREA : W_INVALID);
        case 25: case 26: case 256: OBJ(world.source);
        case 27: VEC(position(O(0)));
        case 28: FLOAT(o ? o->pos.yaw : 0);
        case 36: case 346: OBJ(world.lastAttacker);
        case 556:{
            uint32_t actor=state ? state->lastHostile : W_INVALID;
            WorldObject *source=worldGet(actor);
            OBJ(source && !(source->flags&(WF_DEAD|WF_HIDDEN)) ? actor : W_INVALID);
        }
        case 37: worldAction(self,37,O(0),(WorldPos){0},0,I(1)); break;
        case 38: OBJ(nearest(O(2),W_CREATURE,NULL,I(3),a));
        case 40: if ((q=queueCommand(self,id))) { q->param=I(0); q->rate=F(1); q->remaining=F(2); } break;
        case 41: case 335: case 151: case 319:{
            uint32_t source=id==41 || id==335 ? self : O(1);
            if (!o || !worldGet(source)) FLOAT(-1);
            WorldPos p=position(source);
            if (id==335 || id==319) p.z=o->pos.z;
            FLOAT(worldDistance(o->pos,p));
        }
        case 42: RET(o!=NULL);
        case 46: audio(id,0,S(0)); break;
        case 54: if (state) { clearCommands(O(0),false); state->attack=0; } break;
        case 57: world.paused=I(0); break;
        case 58: world.restricted=I(0); break;
        case 59: RET(strlen(S(0)));
        case 60: case 61:
            COPY(buffer,S(0));
            for (char *p=buffer;*p;++p) *p=id==60 ? toupper((unsigned char)*p) : tolower((unsigned char)*p);
            STR(buffer);
        case 62: case 63: case 65:{
            int len=strlen(S(0)), n=id==65 ? I(2) : I(1);
            int start=id==65 ? I(1) : id==62 && len>n ? len-n : 0;
            if (n<=0 || start<0 || start>=len) STR("");
            if (n>len-start) n=len-start;
            if (n>=(int)sizeof(buffer)) n=sizeof(buffer)-1;
            memcpy(buffer,S(0)+start,n); buffer[n]=0; STR(buffer);
        }
        case 66:{ const char *found=strstr(S(0),S(1)); RET(found ? (int)(found-S(0)) : -1); }
        case 67: FLOAT(fabsf(F(0)));
        case 73: FLOAT(atanf(F(0))/RAD);
        case 83: RET(world.restricted);
        case 92: snprintf(buffer,sizeof(buffer),"%d",(int)I(0)); STR(buffer);
        case 93: case 94: case 128: case 129: case 262: case 263: OBJ(iterate(id,self,a));
        case 95: case 96: case 97: case 98: case 99: case 100: case 101: case 102: case 103:{
            static const int dice[]={2,3,4,6,8,10,12,20,100};
            int total=0;
            for (int j=0;j<I(0) && j<65536;++j) total+=1+worldRandom(dice[id-95]);
            RET(total);
        }
        case 104: FLOAT(worldDistance((WorldPos){0},V(0)));
        case 106: RET(o ? o->type : 0);
        case 121: FLOAT(I(0)*3.0f);
        case 124: if (state) state->soundVariance=F(1); break;
        case 131: signalEvent(O(0),O(1),self); break;
        case 132: RET(I(0));
        case 137:{ WorldPos v=V(0); float len=worldDistance((WorldPos){0},v); if (len>0) { v.x/=len; v.y/=len; v.z/=len; } VEC(v); }
        case 140: RET(o && (o->flags&WF_DEAD));
        case 142: VEC(((WorldPos){F(0),F(1),F(2),0}));
        case 143: if (me) me->pos.yaw=bearing(me->pos,V(0)); break;
        case 144: VEC(((WorldPos){cosf(F(0)*RAD),sinf(F(0)*RAD),0,0}));
        case 145: FLOAT(bearing((WorldPos){0},V(0)));
        case 152: game.showReturn=I(0); game.returnString=I(1); game.returnQuery=I(2); break;
        case 160: case 693:{
            String *s=worldString(S(0),true);
            if (!s) break;
            if (id==693) { s->pos=LOC(1); break; }
            // The Visas interlude saves GetModuleName as a load address.
            // Reused areas share titles and the cantina's title is "module000".
            // Keep GetModuleName intact for conditions, but return to this map.
            const char *value=S(1);
            if (!strcasecmp(s->key,"K_LAST_MODULE") && !strcasecmp(value,world.objects[W_MODULE].name))
                value=world.module;
            COPY(s->text,value);
            break;
        }
        case 162: if (worldGet(O(1))) area.actors[O(1)].noCommand=!I(0); break;
        case 163: RET(state && !state->noCommand);
        case 167: case 730: case 843:
            if ((q=queueCommand(self,id))) {
                q->target=id==167 ? O(0) : id==843 && me && me->owner ? me->owner : worldPC();
                q->range=id==167 ? F(1) : id==843 ? F(0) : 1.5f;
            }
            break;
        case 168: STR(o ? o->tag : "");
        case 172: RET(o && worldGet(O(1)) && faction(O(0))==faction(O(1)));
        case 174: RET(state && state->listen);
        case 175: if (state) state->listen=I(1); break;
        case 176: if (state && (unsigned)I(2)<32) {
            // The PC spawn scripts share one numbered vocabulary. Register
            // each phrase once, and subscribe each actor independently.
            snprintf(buffer,sizeof(buffer),"listen:%s",S(1));
            String *s=worldString(buffer,true);
            if (s) {
                if (!*s->text) snprintf(s->text,sizeof(s->text),"%d",I(2));
                setMask(&state->patterns,I(2),true);
            }
        } break;
        case 194: case 692:{
            String *s=worldString(S(0),false);
            if (id==194) STR(s ? s->text : "");
            RET(s ? worldLocation(s->pos) : 0);
        }
        case 195: RET(worldListenMatch(self));
        case 197: OBJ(worldFind(S(0),0,W_WAYPOINT));
        case 200: OBJ(worldFind(S(0),I(1),0));
        case 202: worldAction(self,id,0,(WorldPos){0},F(0),0); break;
        case 204:
            // Death during a running cutscene must not start the parallel
            // combat-victory conversation. Delayed handoffs still run.
            if (!cinematicDeath && (q=queueCommand(self,id))) {
                q->target=O(0); q->param=I(3); COPY(q->text,S(1));
            }
            break;
        case 208: RET(worldReputation(O(0),O(1)));
        case 209: if (o && worldGet(O(1))) {
            int src=worldGet(O(1))->faction,dst=o->faction;
            if ((unsigned)src<32 && (unsigned)dst<32) game.reputation[src][dst]=fminf(100,fmaxf(0,game.reputation[src][dst]+I(2)));
        } break;
        case 210: STR(world.module);
        case 213: RET(o ? worldLocation(o->pos) : 0);
        case 214: worldAction(self,id,0,LOC(0),0,0); break;
        case 215:{ WorldPos p=V(0); p.yaw=F(1); RET(worldLocation(p)); }
        case 221: worldSpeak(self,S(0),I(1)); break;
        case 223: VEC(LOC(0));
        case 225: FLOAT(LOC(0).yaw);
        case 227: OBJ(nearest(O(1),I(0),NULL,I(2),NULL));
        case 229: OBJ(nearest(O(1),32767,S(0),I(2),NULL));
        case 230: FLOAT(I(0));
        case 231: RET((int)F(0));
        case 232: RET(strtol(S(0),NULL,10));
        case 235: case 236: case 237:{ int r=worldReputation(O(1),O(0)); RET(r>=0 && (id==235 ? r<=10 : id==236 ? r>=90 : r>10 && r<90)); }
        case 238: OBJ(worldPC());
        case 240: case 700:
            if ((q=queueCommand(self,id))) {
                q->param=I(0);
                if (id==240) q->volume=I(1);
            }
            break;
        case 241: if (o) {
            // Keep the caller alive for its other callbacks at this instant.
            // Trigger scripts also remove matching volumes by ordinal.
            if (F(1)>0 || O(0)==self || o->type==W_TRIGGER || o->type==W_ENCOUNTER)
                worldAction(O(0),id,O(0),o->pos,F(1),0);
            else worldDestroy(O(0));
        } break;
        case 242: OBJ(W_MODULE);
        case 243: OBJ(worldSpawn(S(1),I(0),LOC(2),0,1));
        case 244: RET(0x80000000u|((uint32_t)!!I(2)<<30)|((O(0)&4095)<<16)|(I(1)&0xffff));
        case 245: OBJ(game.spellCaster);
        case 247: RET(world.userEvent);
        case 251: RET(world.loading);
        case 253: STR(o ? o->name : "");
        case 254: OBJ(world.lastSpeaker);
        case 255:{
            unsigned before=game.pending;
            worldBegin(self,O(1),S(0),0);
            RET(game.pending>before);
        }
        case 259: RET(me && (me->flags&WF_PERCEIVED));
        case 260: case 330: case 376: OBJ(world.lastUsed);
        case 261: RET(me && !(me->flags&WF_PERCEIVED));
        case 272: snprintf(buffer,sizeof(buffer),"%08X",(unsigned)O(0)); STR(buffer);
        case 277: flag(worldGet(O(1)),WF_USABLE,I(0)); break;
        case 284:{ snprintf(buffer,sizeof(buffer),"CUSTOM%d",(int)I(0)); String *s=worldString(buffer,true); if (s) COPY(s->text,S(1)); break; }
        case 289: RET(o && worldGet(O(1)) && visible(o->pos,position(O(1))));
        case 291: OBJ(world.lastDamaged);
        case 300: if (me) { me->animation=I(0); if (hooks.animate) hooks.animate(self,I(0),F(1),F(2)); } break;
        case 313: if (me && O(0)) me->pos=LOC(0); break;
        case 316: case 721: OBJ(state ? state->attack : W_INVALID);
        case 320: RET(state && world.combat && (state->attack || membersInParty(O(0))) && (!I(1) || !state->fake));
        case 323:
            flag(me,WF_PERSIST_BODY,!I(0));
            flag(me,WF_NO_RAISE,!I(1));
            flag(me,WF_SELECT_DEAD,I(2));
            break;
        case 324: worldLock(O(0),I(1)); break;
        case 325: RET(o && (o->flags&WF_LOCKED));
        case 328: OBJ(world.lastWeapon);
        case 336: case 490: OBJ(state ? state->blocker : W_INVALID);
        case 337: RET(o && (I(1)==0 ? !(o->flags&(WF_LOCKED|WF_OPEN)) : I(1)==1 ? !!(o->flags&WF_LOCKED) : !(o->flags&WF_PLOT)));
        case 338: if (o) {
            if (I(1)==0) worldDoor(O(0),true);
            if (I(1)==1) worldUnlock(O(0),self,6);
            if (I(1)==2) worldAttack(self,O(0));
            if (I(1)==4) worldEvent(O(0),WE_CLICK,self);
        } break;
        case 344: RET((effectsDamageType()&I(0)) ? world.lastDamage : 0);
        case 345: RET(world.lastDamage);
        case 354: case 773:{
            Request r={.kind=REQ_UPGRADE,.actor=id==354 ? O(0) : W_INVALID,.target=id==354 ? O(1) : O(0),.a=id==773};
            if (id==354) { r.b=I(2); r.c=I(3); COPY(r.name,S(4)); }
            worldRequest(r); break;
        }
        case 361: OBJ(me ? area.actors[self].attack : W_INVALID);
        case 364:{ Request r={.kind=REQ_PAZAAK,.actor=self,.target=O(4),.a=I(0),.b=I(2),.c=I(3)}; COPY(r.name,S(1)); worldRequest(r); break; }
        case 365: RET(world.pazaak);
        case 366:{
            const PlotRow *row=plotRow(P_FEEDBACK,I(1));
            if (row && o) worldMessage(worldText(row->value));
            break;
        }
        case 367: worldJournal(S(0),I(1),I(2)); break;
        case 368: worldJournal(S(0),-1,true); break;
        case 369: RET(worldStage(S(0)));
        case 370: case 371: case 508: case 510: case 719: case 720: case 738: case 760: case 769:
            if (hooks.visual) hooks.visual(id,a);
            break;
        case 374: worldMessage(S(1)); break;
        case 378: if (o) worldRequest((Request){.kind=REQ_STORE,.actor=O(0),.target=O(1),.a=I(2),.b=I(3)}); break;
        case 385: if (me && o) me->pos=o->pos; break;
        case 386: flag(o,WF_USABLE,I(1)); break;
        case 409: RET(state && state->encounter);
        case 412: if (o) { o->faction=I(1); flag(o,WF_HOSTILE,worldReputation(O(0),worldPC())<=10); if (!(o->flags&WF_HOSTILE)) state->attack=0; } break;
        case 413: case 414: case 745: if (o) { flag(o,WF_USABLE,id==413); audio(id,o->level,o->talk); } break;
        case 415: if (o) o->level=I(1); break;
        case 416: if (o) o->pos=V(1); break;
        case 421: if (state) state->saber=I(1) && I(2); break;
        case 423: RET(game.spellHarmful);
        case 425: case 426: case 428: case 429: case 430: case 431: case 432: case 433: case 434: audio(id,argc>1 ? I(1) : -1,world.module); break;
        case 443: RET(o && (o->flags&WF_OPEN));
        case 445: RET(world.inDialog && (O(0)==world.speaker || O(0)==world.listener || O(0)==game.scriptObject));
        case 455: RET(o && (o->flags&WF_PLOT));
        case 456: flag(o,WF_PLOT,I(1)); break;
        case 461: worldSetCamera(I(0)); if (hooks.visual) hooks.visual(id,a); break;
        case 476: if (me) { me->faction=9; clearCommands(self,false); me->flags&=~WF_HOSTILE; } break;
        case 489: OBJ(game.interaction);
        case 495: OBJ(nearest(O(0),W_CREATURE,NULL,1,(NcsValue[]){{.i=3},{.i=1},{0},{0},{.i=4},{.i=1},{.i=-1},{0}}));
        case 500: if (o && worldGet(O(1))) o->appearance=worldGet(O(1))->appearance; break;
        case 503: if (me && o) {
            me->pos.yaw=bearing(me->pos,o->pos); area.actors[self].attackResult=I(2);
            worldAction(self,300,O(0),me->pos,0,I(1));
            if (I(3)>0) effectsDamage(self,O(0),I(3),FX_UNIVERSAL,0);
        } break;
        case 505: if (state) state->orientLocked=I(1); break;
        case 506: if (state) state->headLocked=I(1); break;
        case 509: for (unsigned j=2;j<argc;++j) worldMovie(S(j)); worldTransition(S(0),S(1)); break;
        case 512: worldRequest((Request){.kind=REQ_AUTOSAVE}); break;
        case 513: RET(world.difficulty);
        case 514: case 872: for (unsigned i=0;i<commandCount;++i) if (!commands[i].parallel && commands[i].actor==(id==514 ? worldPC() : O(0))) RET(1); RET(0);
        case 515: game.reveal=true; break;
        case 517: worldRequest((Request){.kind=REQ_TUTORIAL,.a=I(0)}); break;
        case 522: RET(currentAction(O(0)));
        case 524: RET(o ? (int)o->appearance : -1);
        case 531: RET(o && (o->flags&WF_TRAP) ? o->trap : -1);
        case 550:
            if (!o || !(o->flags&WF_TRAP) || !worldGet(O(1))) RET(0);
            o->flags|=WF_PERCEIVED;
            RET(1);
        case 551: RET(o && (o->flags&WF_TRAP));
        case 553: if (o) o->pos.yaw=bearing(position(O(1)),o->pos); break;
        case 561: STR(world.objects[W_MODULE].name);
        case 564: worldRequest((Request){.kind=REQ_END,.a=I(0)}); break;
        case 565: RET(runVar);
        case 566: RET(state && state->run ? 2 : state && currentAction(O(0))==0 ? 1 : 0);
        case 578: RET(worldNumber(S(0))!=0);
        case 579: worldSetBoolean(S(0),I(1)); break;
        case 580: RET(worldNumber(S(0)));
        case 581: worldSetNumber(S(0),I(1)); break;
        case 671:
            // A door can reject the weapon with a bark (a_plasmachk).
            // Its message must survive the combat HUD and stop auto-repeat.
            if (me && me->type==W_DOOR && (me->flags&WF_LOCKED) && state && state->attack==self &&
                world.source==O(0) && membersInParty(O(0))) {
                state->attack=0;
                textBox(I(1),"");
            } else worldSpeak(O(0),worldText(I(1)),0);
            break;
        case 679: case 681: RET(worldLocal(O(0),I(1),id==679));
        case 680: case 682: worldSetLocal(O(0),I(1),id==680,I(2)); break;
        case 689: FLOAT(state ? state->soundVariance : 0);
        case 701: RET(world.inDialog);
        case 712:{
            // A dialogue and its OnEndConversation event can both open the
            // same picker before control returns (Zuka's Basilisk). Keep
            // the first request's mandatory companions and run its exit once.
            for (unsigned j=0;j<game.pending;++j) {
                const Request *pending=game.requests+j;
                if (pending->kind==REQ_PARTY && pending->actor==self && !strcasecmp(pending->name,S(0)))
                    return true;
            }
            Request r={.kind=REQ_PARTY,.actor=self,.a=I(1),.b=I(2),.c=I(3)};
            COPY(r.name,S(0)); worldRequest(r); break;
        }
        case 713: {
            int value=o ? faction(O(0)) : 0;
            RET(value ? value : -1);
        }
        case 722: RET(state ? state->action : 65535);
        case 725: RET(state ? state->attackResult : 0);
        case 733: worldMovie(S(0)); break;
        case 739: worldRequest((Request){.kind=REQ_PLANETS,.actor=self,.a=I(0)}); break;
        case 740: setMask(&game.selectable,I(0),I(1)); break;
        case 741: RET(worldSelectable(I(0)));
        case 742: setMask(&game.available,I(0),I(1)); break;
        case 743: RET((unsigned)I(0)<32 && (game.available&(1u<<I(0))));
        case 744: RET(world.planet);
        case 749: game.conversationPaused=false; game.noSwitch=false; world.lastSpeaker=0; break;
        case 757: game.noSwitch=true; break;
        case 759: game.controls=F(0); break;
        case 761: RET(1); // Ship build, not the developers' cheat console.
        case 768: RET(I(0)>=1 && I(0)<=5 ? scriptParams[I(0)-1] : 0);
        case 788:{
            const PlotRow *row=plotRow(P_TRAPS,I(0));
            if (!row || world.count>=W_LIMIT) break;
            WorldObject *mine=world.objects+world.count++;
            *mine=(WorldObject){.type=W_TRIGGER,.owner=O(4),.pos=LOC(1),.trap=I(0),
                .dc=I(3)+row->trap.disarmDC,.level=I(2)+row->trap.detectDC,.flags=WF_TRAP};
            COPY(mine->name,worldText(row->value));
            COPY(mine->scripts[WE_TRAP],row->label);
            break;
        }
        case 791: if (state) state->fake=I(1); break;
        case 793: RET(o && worldGet(o->owner) ? membersSkill(o->owner,1) : 0);
        case 794: if (state) state->noOrient=!I(1); break;
        case 799: case 800: worldSetNumber(S(0),worldNumber(S(0))+(id==799 ? I(1) : -I(1))); break;
        case 806: if (game.movieCount<(int)COUNT(game.movieQueue)) {
            COPY(game.movieQueue[game.movieCount],S(0));
            game.unskippable[game.movieCount++]=!I(1);
        } else worldFault("movie queue full",S(0),0);
        break;
        case 807:
            for (int j=0;j<game.movieCount;++j) {
                unsigned n=game.pending;
                worldMovie(game.movieQueue[j]);
                if (game.pending>n) game.requests[n].a=!I(0) || game.unskippable[j];
            }
            game.movieCount=0;
            break;
        case 808: worldDoor(nearest(O(0),W_DOOR,NULL,1,NULL),false); break;
        case 811: RET(o && (o->animation==12 || o->animation==106));
        case 815:{ WorldPos p=position(O(0)); float theta=worldRandom(360)*RAD,r=worldRandom(I(1)+1); p.x+=r*cosf(theta); p.y+=r*sinf(theta); VEC(p); }
        case 820: RET(visible(V(0),V(1)));
        case 822: worldEvent(O(0),WE_HEARTBEAT,self); break;
        case 824: RET(state && state->run);
        case 826: game.forfeitFlags=I(0); game.lastViolation=0; break;
        case 827: RET(game.lastViolation);
        case 831: STR(scriptString);
        case 832: FLOAT(o ? fmaxf(0.3f,o->size*.15f) : 0);
        case 834: if (o) o->ai=I(1); break;
        case 835: if (o) o->ai=0; break;
        case 847: worldAction(self,300,0,position(self),0,4); break;
        case 850: if (o) o->appearance=I(1); break;
        case 851: RET(0); // PC text and conversation branches, not Xbox.
        case 854: if (o) worldAction(O(0),300,0,o->pos,0,I(1)); break;
        case 855: game.allSongs=true; break;
        case 856: game.disableMap=I(0); break;
        case 857: worldBurn(O(0)); break;
        case 860: game.disableTransit=I(0); break;
        case 861: game.inputClass=I(0); break;
        case 862: if (state) state->always=I(1); break;
        case 864: textBox(I(0),S(1)); break;
        case 865: if (o) worldRequest((Request){.kind=REQ_MESSAGE,.actor=O(0),.a=-1}); break;
        case 866: if (o) o->scripts[WE_HEARTBEAT][0]=0; break;
        case 871: flag(o,WF_HIDDEN,!I(1)); break;
        default:
            if (hooks.minigame && hooks.minigame(id,a,out)) return true;
            worldFault("unhandled action","",id); return false;
    }
    return true;
}
