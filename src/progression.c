#include "engine.h"
#include <stdlib.h>
#include <stddef.h>

// A visited area retains instance identities, locals, spawned encounters, doors,
// inventories and corpses. Portable objects contain no pointers; zero runs keep
// sparse script slots inexpensive without needing a second copy of the world.
typedef struct { char module[12]; uint32_t length; uint8_t *bytes; } Snapshot;
static Snapshot visited[128];
static unsigned visits;
static const size_t worldStart=offsetof(World,count);

typedef struct { uint8_t *data; size_t len,capacity; } Buffer;
static bool append(Buffer *b,const void *bytes,size_t n) {
    if (b->len+n>b->capacity) {
        size_t next=(b->len+n)*3/2+512;
        void *larger=realloc(b->data,next);
        if (!larger) return false;
        b->data=larger; b->capacity=next;
    }
    memcpy(b->data+b->len,bytes,n); b->len+=n;
    return true;
}
static bool compressZeros(Buffer *b,const void *data,size_t size) {
    const uint8_t *p=data;
    while (size) {
        size_t n=1;
        bool zeros=!*p;
        if (zeros) while (n<size && n<128 && !p[n]) ++n;
        else while (n<size && n<128 && (p[n] || n+1>=size || p[n+1])) ++n;
        uint8_t tag=(zeros ? 128 : 0)|(n-1);
        if (!append(b,&tag,1) || (!zeros && !append(b,p,n))) return false;
        p+=n; size-=n;
    }
    return true;
}
static bool expand(Buffer *b,void *data,size_t size) {
    uint8_t *p=data;
    while (size) {
        if (b->len>=b->capacity) return false;
        uint8_t tag=b->data[b->len++];
        size_t n=(tag&127)+1;
        if (n>size) return false;
        if (tag&128) memset(p,0,n);
        else {
            if (n>b->capacity-b->len) return false;
            memcpy(p,b->data+b->len,n); b->len+=n;
        }
        p+=n; size-=n;
    }
    return true;
}
static bool validObject(WorldObject *o) {
    if (o->ref[19] || o->tag[63] || o->talk[19] || o->name[95] || o->key[39] || o->destination[11] || o->waypoint[63]) return false;
    for (unsigned j=0;j<W_EVENTS;++j) if (o->scripts[j][19]) return false;
    if (o->points && (o->polygon>world.vertexCount || o->points>world.vertexCount-o->polygon)) return false;
    if ((o->type==W_ENCOUNTER || o->type==W_SOUND) && (o->contents>world.contentCount || o->items>world.contentCount-o->contents)) return false;
    return isfinite(o->pos.x) && isfinite(o->pos.y) && isfinite(o->pos.z);
}
static void freeMap(void) {
    free(world.vertices); free(world.cameras); free(world.contents);
    world.vertices=NULL; world.cameras=NULL; world.contents=NULL;
}
static bool allocMap(void) {
    if (world.count<W_FIRST || world.count>W_LIMIT || world.vertexCount>65536 || world.cameraCount>4096 || world.contentCount>65536) return false;
    freeMap();
    if (world.vertexCount && !(world.vertices=malloc(world.vertexCount*sizeof(WorldPoint)))) return false;
    if (world.cameraCount && !(world.cameras=malloc(world.cameraCount*sizeof(WorldCamera)))) return false;
    if (world.contentCount && !(world.contents=malloc(world.contentCount*sizeof(WorldItem)))) return false;
    return true;
}
static bool readMap(const PlotResource *r) {
    uint32_t sizes[4];
    FILE *f=plotRead(r);
    if (!f || !fread(sizes,sizeof(sizes),1,f) || sizes[0]>W_LIMIT-W_FIRST) return false;
    world.count=W_FIRST+sizes[0]; world.vertexCount=sizes[1]; world.cameraCount=sizes[2]; world.contentCount=sizes[3];
    if (!allocMap() || r->size!=sizeof(sizes)+(sizes[0]+2)*sizeof(WorldObject)+sizes[1]*sizeof(WorldPoint)+sizes[2]*sizeof(WorldCamera)+sizes[3]*sizeof(WorldItem)) return false;
    if (fread(world.objects+W_MODULE,sizeof(WorldObject),2,f)!=2 || fread(world.objects+W_FIRST,sizeof(WorldObject),sizes[0],f)!=sizes[0] ||
        (sizes[1] && fread(world.vertices,sizeof(WorldPoint),sizes[1],f)!=sizes[1]) ||
        (sizes[2] && fread(world.cameras,sizeof(WorldCamera),sizes[2],f)!=sizes[2]) ||
        (sizes[3] && fread(world.contents,sizeof(WorldItem),sizes[3],f)!=sizes[3])) return false;
    for (uint32_t i=1;i<world.count;++i) if (!validObject(world.objects+i)) return false;
    return true;
}
static bool packMap(Buffer *b) {
    uint32_t sizes[]={world.count,world.vertexCount,world.cameraCount,world.contentCount};
    return compressZeros(b,sizes,sizeof(sizes)) && compressZeros(b,world.objects,world.count*sizeof(WorldObject)) &&
        compressZeros(b,world.vertices,world.vertexCount*sizeof(WorldPoint)) && compressZeros(b,world.cameras,world.cameraCount*sizeof(WorldCamera)) &&
        compressZeros(b,world.contents,world.contentCount*sizeof(WorldItem)) && compressZeros(b,&area,sizeof(area));
}
static bool unpackMap(Buffer *b) {
    uint32_t sizes[4];
    if (!expand(b,sizes,sizeof(sizes))) return false;
    world.count=sizes[0]; world.vertexCount=sizes[1]; world.cameraCount=sizes[2]; world.contentCount=sizes[3];
    if (!allocMap() || !expand(b,world.objects,world.count*sizeof(WorldObject)) || !expand(b,world.vertices,world.vertexCount*sizeof(WorldPoint)) ||
        !expand(b,world.cameras,world.cameraCount*sizeof(WorldCamera)) || !expand(b,world.contents,world.contentCount*sizeof(WorldItem)) ||
        !expand(b,&area,sizeof(area)) || (unsigned)area.localCount>COUNT(area.locals)) return false;
    for (uint32_t i=1;i<world.count;++i) {
        if (!validObject(world.objects+i)) return false;
        // A saved area has no live combat tracks to finish a stale round.
        clearRoundAction(&area.actors[i]);
    }
    for (uint32_t i=0;i<world.contentCount;++i) if (world.contents[i].ref[19]) return false;
    // Older saves turned unconscious actors to face whoever examined them.
    // Recover the authored facing only at an exact spawn marker match.
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *o=world.objects+i;
        if (!worldProne(o)) continue;
        for (uint32_t j=W_FIRST;j<world.count;++j) {
            const WorldObject *marker=worldGet(j);
            if (marker && marker->type==W_PLACEABLE && marker->pos.x==o->pos.x && marker->pos.y==o->pos.y &&
                marker->pos.z==o->pos.z && !strcasecmp(marker->tag,"InvisibleLocationMarker")) {
                o->pos.yaw=marker->pos.yaw;
                break;
            }
        }
    }
    return true;
}

static bool keep(uint32_t id) {
    WorldObject *o=worldGet(id);
    return id>=W_EXILE && (id<W_FIRST || (o && o->type==W_ITEM && o->owner>=W_EXILE && o->owner<W_FIRST));
}
static bool leaveMap(void) {
    if (visits>=COUNT(visited)) return false;
    Buffer b={0};
    if (!packMap(&b)) { free(b.data); return false; }
    Snapshot *s=visited+visits++;
    COPY(s->module,world.module); s->length=b.len;
    s->bytes=realloc(b.data,b.len);
    if (!s->bytes) s->bytes=b.data;
    return true;
}
static int snapshot(const char *module) {
    for (unsigned j=0;j<visits;++j) if (!strcasecmp(visited[j].module,module)) return j;
    return -1;
}
void engineFree(void) {
    for (unsigned i=0;i<visits;++i) free(visited[i].bytes);
    visits=0;
}

typedef struct { WorldObject record; uint32_t old; } Portable;
static bool enterMap(const PlotResource *r,bool *revisit) {
    if (*world.module) {
        worldEvent(W_AREA,WE_EXIT,worldPC()); worldEvent(W_MODULE,WE_EXIT,worldPC());
        bool same=!strcasecmp(world.module,r->module);
        if (!same && !leaveMap()) return false;
        effectsModule();
        clearCommands(0,true);
        COPY(world.previous,world.module);
        if (same) {
            *revisit=true;
            return true;
        }
    }
    int index=snapshot(r->module);
    *revisit=index>=0;
    unsigned n=0;
    for (uint32_t i=W_EXILE;i<world.count;++i) if (keep(i)) ++n;
    Portable *carry=malloc(n*sizeof(*carry));
    Local *locals=area.localCount ? malloc(area.localCount*sizeof(Local)) : NULL;
    if (!carry || (area.localCount && !locals)) { free(carry); free(locals); return false; }
    n=0;
    for (uint32_t i=W_EXILE;i<world.count;++i) if (keep(i)) {
        carry[n].old=i; carry[n++].record=world.objects[i];
    }
    unsigned count=0;
    for (int j=0;j<area.localCount;++j) if (keep(area.locals[j].owner)) locals[count++]=area.locals[j];
    COPY(world.module,r->module);
    memset(&area,0,sizeof(area));
    memset(world.members.source,0,sizeof(world.members.source));
    bool loaded;
    if (index>=0) {
        Snapshot s=visited[index]; visited[index]=visited[--visits];
        Buffer b={s.bytes,0,s.length};
        loaded=unpackMap(&b) && b.len==b.capacity; free(s.bytes);
        if (loaded) {
            for (int i=area.localCount-1;i>=0;--i) if (keep(area.locals[i].owner)) area.locals[i]=area.locals[--area.localCount];
            for (uint32_t i=W_FIRST;i<world.count;++i) if (keep(i)) world.objects[i]=(WorldObject){0};
            while (world.count>W_FIRST && !world.objects[world.count-1].type) --world.count;
        }
    } else loaded=readMap(r);
    if (loaded) {
        uint32_t next=W_FIRST;
        for (unsigned i=0;i<n;++i) {
            uint32_t id=carry[i].old;
            if (id>=W_FIRST) {
                while (next<world.count && world.objects[next].type) ++next;
                if (next>=W_LIMIT) { loaded=false; break; }
                id=next++;
                if (id>=world.count) world.count=id+1;
            }
            world.objects[id]=carry[i].record;
            world.objects[id].items=world.objects[id].contents=0;
            area.actors[id]=(ActorState){0};
            for (unsigned j=0;j<count;++j) if (locals[j].owner==carry[i].old && area.localCount<(int)COUNT(area.locals)) {
                Local l=locals[j]; l.owner=id; area.locals[area.localCount++]=l;
            }
        }
    }
    free(carry); free(locals);
    return loaded;
}

bool worldEnter(const char *module,const char *waypoint,bool restoring) {
    const PlotResource *r=plotFind(2,module,"objects");
    if (!r || !world.objects) { worldFault("missing module",module,0); return false; }
    bool revisit=false;
    if (!enterMap(r,&revisit)) { worldFault("unreadable module",module,0); return false; }
    world.combat=world.paused=world.restricted=world.inDialog=world.unescapable=false;
    world.loading=restoring;
    world.source=world.target=world.speaker=world.listener=0;
    game.camera=-1; game.scriptObject=game.interaction=0; game.controls=0;
    game.disableMap=game.reveal=game.conversationPaused=false;
    area.heartbeat=6;
    if (hooks.trace) hooks.trace("module",module,revisit);
    uint32_t start=worldFind(waypoint,0,0);
    WorldPos p=position(start==W_INVALID ? W_MODULE : start);
    for (uint32_t i=W_EXILE;i<W_FIRST;++i) {
        WorldObject *o=worldGet(i);
        if (!o) continue;
        bool active=membersInParty(i);
        flag(o,WF_HIDDEN,!active);
        if (active) o->pos=p;
    }
    if (!revisit) {
        unsigned n=world.count;
        for (uint32_t i=W_FIRST;i<n;++i) {
            WorldObject *o=world.objects+i;
            if (!o->items || o->type==W_SOUND || o->type==W_ENCOUNTER || o->type==W_ITEM) continue;
            if (o->contents>world.contentCount || o->items>world.contentCount-o->contents) return false;
            worldLoadInventory(i,world.contents+o->contents,o->items);
        }
    }
    if (revisit && !restoring) {
        // The player left every trigger on departure, including the race
        // return pad when another race was accepted without moving away.
        for (uint32_t i=W_FIRST;i<world.count;++i)
            if (world.objects[i].type&(W_TRIGGER|W_ENCOUNTER)) world.objects[i].flags&=~WF_INSIDE;
    }
    worldEvent(W_MODULE,WE_LOAD,worldPC());
    if (!revisit) {
        worldEvent(W_MODULE,WE_START,worldPC());
        uint32_t n=world.count;
        for (uint32_t i=W_FIRST;i<n;++i) if (world.objects[i].type==W_CREATURE) worldEvent(i,WE_SPAWN,worldPC());
    }
    worldEvent(W_MODULE,WE_ENTER,worldPC());
    worldEvent(W_AREA,WE_ENTER,worldPC());
    world.loading=false;
    return true;
}

// No raw pointers in a save. Queued VM actions include their own bounded bytecode
// snapshots because the issuing script may no longer be resident at load time.
static bool writeBlock(FILE *f,const void *p,uint32_t n) { return fwrite(&n,4,1,f) && fwrite(p,n,1,f); }
static bool readBlock(FILE *f,Buffer *b) {
    uint32_t n;
    if (!fread(&n,4,1,f) || !n || n>16*1024*1024) return false;
    *b=(Buffer){malloc(n),0,n};
    if (b->data && fread(b->data,n,1,f)) return true;
    free(b->data); return false;
}
bool worldSave(FILE *f) {
    if (!world.objects || world.inDialog || !*world.module) return false;
    uint32_t head[]={0x31574344,sizeof(WorldObject),sizeof(Campaign),sizeof(AreaState),sizeof(Command),visits,commandCount};
    Buffer b={0};
    bool ok=fwrite(head,sizeof(head),1,f) && compressZeros(&b,(uint8_t*)&world+worldStart,sizeof(world)-worldStart) &&
        compressZeros(&b,&game,sizeof(game)) && packMap(&b) && writeBlock(f,b.data,b.len);
    free(b.data);
    if (!ok) return false;
    for (unsigned i=0;i<visits;++i) {
        Snapshot *s=visited+i;
        if (!fwrite(s->module,12,1,f) || !writeBlock(f,s->bytes,s->length)) return false;
    }
    for (unsigned i=0;i<commandCount;++i) {
        Command *q=commands+i;
        if (!fwrite(q,offsetof(Command,closure),1,f) || fputc(q->closure!=NULL,f)==EOF || (q->closure && !ncs_save(f,q->closure))) return false;
    }
    return effectsSave(f);
}
bool worldRestore(FILE *f) {
    uint32_t h[7];
    if (!world.objects || !fread(h,sizeof(h),1,f) || h[0]!=0x31574344 || h[1]!=sizeof(WorldObject) || h[2]!=sizeof(Campaign) ||
        h[3]!=sizeof(AreaState) || h[4]!=sizeof(Command) || h[5]>COUNT(visited) || h[6]>COUNT(commands)) return false;
    Buffer b;
    if (!readBlock(f,&b)) return false;
    bool ok=expand(&b,(uint8_t*)&world+worldStart,sizeof(world)-worldStart) && expand(&b,&game,sizeof(game)) && unpackMap(&b) && b.len==b.capacity;
    free(b.data);
    if (!ok || world.module[11] || world.previous[11] || !plotFind(2,world.module,"objects") || !worldGet(worldPC()) || world.inDialog ||
        !world.partySize || world.partySize>W_PARTY || (unsigned)game.numberCount>COUNT(game.numbers) || (unsigned)game.stringCount>COUNT(game.strings) ||
        (unsigned)game.questCount>COUNT(game.quests) || game.pending>COUNT(game.requests) || (unsigned)game.movieCount>COUNT(game.movieQueue)) return false;
    for (unsigned i=0;i<world.partySize;++i) if (!worldGet(world.party[i])) return false;
    for (int i=0;i<game.numberCount;++i) if (game.numbers[i].key[63]) return false;
    for (int i=0;i<game.stringCount;++i) if (game.strings[i].key[63] || game.strings[i].text[255]) return false;
    for (int i=0;i<game.questCount;++i) if (game.quests[i].tag[63]) return false;
    for (unsigned i=0;i<game.pending;++i) if (game.requests[i].name[63] || game.requests[i].other[63]) return false;
    engineFree();
    for (unsigned i=0;i<h[5];++i) {
        Snapshot *s=visited+i;
        if (!fread(s->module,12,1,f) || s->module[11] || !plotFind(2,s->module,"objects") || !readBlock(f,&b)) return false;
        s->bytes=b.data; s->length=b.capacity; ++visits;
    }
    clearCommands(0,true);
    for (unsigned i=0;i<h[6];++i) {
        Command *q=commands+i;
        if (!fread(q,offsetof(Command,closure),1,f) || !q->actor || q->actor>=world.count || q->text[63]) return false;
        int closure=fgetc(f);
        if (closure<0 || closure>1) return false;
        q->closure=closure ? ncs_load(f) : NULL;
        if (closure && !q->closure) return false;
        ++commandCount;
    }
    if (!effectsRestore(f)) return false;
    world.loading=true;
    worldPlayerGlobals();
    worldEvent(W_MODULE,WE_LOAD,worldPC());
    worldEvent(W_AREA,WE_ENTER,worldPC());
    world.loading=false;
    return true;
}
