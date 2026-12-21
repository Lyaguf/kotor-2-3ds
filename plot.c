#include "plot.h"
#include "creation.h"
#include "members.h"
#include "effects.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static struct {
    FILE *file;
    uint32_t base, count, rows[P_TABLES], factions;
    PlotResource *entries;
    PlotRow *tables[P_TABLES];
    char signatures[877][20];
    uint8_t *rep;
    uint32_t tlk,countTLK,strings,endTLK;
} archive;

void plotFree(void) {
    for (int i=0;i<P_TABLES;++i) free(archive.tables[i]);
    free(archive.rep);
    free(archive.entries);
    memset(&archive,0,sizeof(archive));
}

static int compare(const void *p, const void *q) {
    const PlotResource *a=p, *b=q;
    if (a->type != b->type) return a->type < b->type ? -1 : 1;
    int cmp=strcasecmp(a->module,b->module);
    return cmp ? cmp : strcasecmp(a->name,b->name);
}

const PlotResource *plotDirectory(uint32_t *count) {
    *count=archive.count;
    return archive.entries;
}

const PlotResource *plotFind(uint32_t type,const char *module,const char *name) {
    PlotResource key={.type=type};
    if (!name || !*name || strlen(name)>=sizeof(key.name) || strlen(module)>=sizeof(key.module)) return NULL;
    strcpy(key.module,module);
    strcpy(key.name,name);
    const PlotResource *r=bsearch(&key,archive.entries,archive.count,sizeof(key),compare);
    if (r || !*module) return r;
    key.module[0]=0;
    return bsearch(&key,archive.entries,archive.count,sizeof(key),compare);
}

FILE *plotRead(const PlotResource *entry) {
    return entry && !fseek(archive.file,archive.base+entry->offset,SEEK_SET) ? archive.file : NULL;
}

bool plotLoad(FILE *file) {
    struct { char magic[4]; uint32_t bytes,index,count; } h;
    long pos=ftell(file);
    if (pos<0 || pos>INT32_MAX || !fread(&h,sizeof(h),1,file) || memcmp(h.magic,"PLT2",4) || h.bytes>INT32_MAX-(uint32_t)pos ||
        !h.count || h.count>65536 || h.index>=h.bytes || h.bytes-h.index!=h.count*sizeof(PlotResource)) return false;
    archive.base=pos;
    archive.count=h.count;
    archive.file=file;
    if (!fread(archive.signatures,sizeof(archive.signatures),1,file)) goto fail;
    for (int i=0;i<877;++i) if (!archive.signatures[i][0] || archive.signatures[i][19]) goto fail;
    for (int i=0;i<P_TABLES;++i) {
        if (!fread(archive.rows+i,4,1,file) || !archive.rows[i] || archive.rows[i]>4096) goto fail;
        PlotRow *rows=archive.tables[i]=malloc(sizeof(PlotRow)*archive.rows[i]);
        if (!rows || fread(rows,sizeof(*rows),archive.rows[i],file)!=archive.rows[i]) goto fail;
        for (uint32_t j=0;j<archive.rows[i];++j)
            if (rows[j].label[59] || (i==P_TRAPS && (rows[j].trap.script[19] || rows[j].trap.kit[19]))) goto fail;
    }
    if (!fread(&archive.factions,4,1,file) || archive.factions<2 || archive.factions>256) goto fail;
    size_t n=archive.factions*(archive.factions-1);
    archive.rep=malloc(n);
    archive.entries=malloc(h.count*sizeof(PlotResource));
    if (!archive.rep || !fread(archive.rep,n,1,file) || !archive.entries || fseek(file,pos+h.index,SEEK_SET) ||
        fread(archive.entries,sizeof(PlotResource),h.count,file)!=h.count) goto fail;
    for (uint32_t i=0;i<h.count;++i) {
        const PlotResource *r=archive.entries+i;
        if (r->module[11] || r->name[31] || !r->size || r->offset>=h.index || r->size>h.index-r->offset ||
            (i && compare(r-1,r)>=0)) goto fail;
    }
    const PlotResource *creation=plotFind(1,"","creation");
    if (!plotRead(creation) || !creationLoad(file,creation->size)) goto fail;
    if (!plotRead(plotFind(1,"","effects")) || !effectsLoad(file)) goto fail;
    const PlotResource *rules=plotFind(1,"","members");
    if (!plotRead(rules) || rules->size>2*1024*1024) goto fail;
    void *data=malloc(rules->size);
    bool loaded=data && fread(data,rules->size,1,file) && membersLoad(data,rules->size);
    free(data);
    if (!loaded) goto fail;
    const PlotResource *entry=plotFind(1,"","dialog");
    uint32_t header[5];
    if (!plotRead(entry) || !fread(header,sizeof(header),1,file) || header[4]>entry->size ||
        header[4]<20 || header[3]>(header[4]-20)/40) goto fail;
    archive.tlk=pos+entry->offset;
    archive.countTLK=header[3];
    archive.strings=archive.tlk+header[4];
    archive.endTLK=archive.tlk+entry->size;
    if (!fseek(file,pos+h.bytes,SEEK_SET)) return true;
fail:
    plotFree();
    return false;
}

const char *plotSignature(void *ctx,uint16_t id) {
    (void)ctx;
    return id<877 ? archive.signatures[id] : NULL;
}

const PlotRow *plotRow(enum PlotTable table,unsigned id) {
    return id<archive.rows[table] ? &archive.tables[table][id] : NULL;
}
unsigned plotCount(enum PlotTable table) { return archive.rows[table]; }

void plotExile(WorldObject *actor) {
    *actor=(WorldObject){.ref="exile",.tag="Player",.name="The Exile",.type=W_CREATURE,
        .level=1,.alignment=50,.race=6,.appearance=136,.npc=-1,.slot=-1,
        .classes={-1,-1,-1},.levels={1},.member.flags=MF_HUMAN};
    Creation preset;
    creationQuick(&preset,1);
    creationApply(&preset,actor);
}

int plotReputation(int a,int b) {
    if ((unsigned)a>=archive.factions || (unsigned)b>=archive.factions) return 50;
    if (!b) { b=a; a=0; }
    return b ? archive.rep[a*(archive.factions-1)+b-1] : 100;
}

int worldPlotXP(const char *plot) {
    for (unsigned j=0;j<archive.rows[P_XP];++j) {
        const PlotRow *p=plotRow(P_XP,j);
        if (!strcasecmp(p->label,plot)) return p->value;
    }
    return 0;
}

int worldSpellCost(uint32_t caster,int spell) {
    (void)caster;
    const PlotRow *r=plotRow(P_SPELLS,spell);
    return r ? (int)r->value : 0;
}

const char *worldText(uint32_t ref) {
    static char lines[4][4096];
    static unsigned cursor;
    uint32_t pair[2];
    if (ref>=archive.countTLK || fseek(archive.file,archive.tlk+48+ref*40,SEEK_SET) ||
        !fread(pair,sizeof(pair),1,archive.file) || pair[0]>archive.endTLK-archive.strings ||
        pair[1]>archive.endTLK-archive.strings-pair[0] || fseek(archive.file,archive.strings+pair[0],SEEK_SET)) return "";
    char *text=lines[cursor++%4];
    size_t len=pair[1]<sizeof(lines[0]) ? pair[1] : sizeof(lines[0])-1;
    if (fread(text,1,len,archive.file)!=len) return "";
    text[len]=0;
    for (size_t j=0;j<len;++j) {
        unsigned char c=text[j];
        if (c>=128) text[j]=c==0x92 ? '\'' : c==0x96 || c==0x97 ? '-' : ' ';
    }
    return text;
}
