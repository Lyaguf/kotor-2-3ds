#include "journey.h"
#include "creator.h"
#include "director.h"
#include "engine.h"
#include "battle.h"
#include "sector.h"
#include "skirmish.h"
#include "sheets.h"
#include "logbook.h"
#include "movies.h"
#include "gallery.h"
#include "cinema.h"
#include "cast.h"
#include "soundtrack.h"
#include "language.h"
#include "ui.h"
#include <stdlib.h>

static enum Mode { INACTIVE, ROAM, TALK, FILM, CARDS, RACE, GUNS, SHEET, JOURNAL_PAGE, OPTIONS_PAGE,
    LOAD_PAGE, LOCALE, CHART, GALAXY, MESSAGE, DEFEAT, FAILED, ENDING } mode;
static bool sound,muted,skipMovie,savePending,sheetTabs,combatMusic,talkDirty,narration;
static uint32_t selected,tracked;
static int choice,lineStart,planet,zoom;
static Request current;
static Camera camera;
static const CinemaFrame *shot;
static char caption[8192],title[128];
static const char *more;
static float speechRemainder,rumble,flash;
static uint32_t shake;
// The dialogue frame opens at y=14, has a divider at 44 and ends at 227.
// Keep the HUD footer separate: it spans y=203..235.
enum {
    SPEAKER_Y=22, TEXT_X=30, TEXT_Y=52, TEXT_WIDTH=320-2*TEXT_X,
    REPLY_Y=95, REPLY_STEP=29, REPLY_END=REPLY_Y+4*REPLY_STEP,
    CONTINUE_Y=191, TEXT_ROWS=(CONTINUE_Y-8-TEXT_Y)/14,
    FOOTER_Y=206
};
static Point point(WorldPos p) { return (Point){p.x,p.y,p.z}; }
static Location locate(WorldPos p) { return navLocate(point(p)); }
static bool engaged(void) { return world.combat && skirmishEngaged(); }
static bool audioOn(void) { return sound && !muted; }
static bool touchRow(u32 down,touchPosition t,int y,int h) { return (down&KEY_TOUCH) && t.py>=y && t.py<y+h; }

static void fail(const char *reason,const char *detail) {
    COPY(title,reason); COPY(caption,languageText(detail)); lineStart=0; mode=FAILED;
}
static bool readBank(const char *name,bool (*load)(FILE *,uint32_t)) {
    const PlotResource *r=plotFind(3,"",name);
    FILE *f=plotRead(r);
    return f && load(f,r->size);
}
bool journeyLoad(FILE *f) {
    if (!plotLoad(f)) return false;
    long end=ftell(f);
    const PlotResource *combat=plotFind(3,"","skirmish");
    if (end<0 || !plotRead(combat) || !skirmishLoad(f) || !readBank("logbook",logbookLoad) ||
        !readBank("pazaak",pazaakLoad) || !readBank("cinema",cinemaOpen) || !readBank("cast",castOpen) ||
        !readBank("sheets",sheetsLoad) || fseek(f,end,SEEK_SET)) return false;
    sound=soundtrackInit();
    return true;
}
static void closeArea(void) {
    skirmishExit();
    navClose(); sectorClose();
    if (sound) soundtrackStop(SOUND_ALL);
    combatMusic=false;
    tracked=selected=0;
}
static void finish(void) {
    movieStop(); turretClose(); swoopClose(); directorClose();
    closeArea(); worldExit(); cinemaReset();
    mode=INACTIVE; savePending=false;
}
void journeyExit(void) {
    if (mode!=INACTIVE) finish();
    else movieStop(); // The title gallery shares the film decoder and DSP.
    if (sound) soundtrackShutdown();
    castClose(); cinemaClose(); logbookExit(); sheetsExit(); pazaakFree(); plotFree();
}
bool journeyActive(void) { return mode!=INACTIVE; }

static bool sight(WorldPos a,WorldPos b) {
    if (!sector.count) return false;
    return !worldBlocking(a,b) && navSight(locate(a),locate(b));
}
static bool advance(uint32_t id,WorldPos *at,WorldPos to,float distance) {
    Location here=locate(*at);
    if (!navPursue(&here,locate(to),0,distance)) return false;
    WorldPos next={here.pos.x,here.pos.y,here.pos.z,at->yaw};
    uint32_t door=worldBlocking(*at,next);
    if (door) { area.actors[id].blocker=door; return false; }
    *at=next; return true;
}
static void music(bool combat) {
    combatMusic=combat;
    if (audioOn()) soundtrackArea(world.module,combat,false);
}
static void audio(int id,int row,const char *name) {
    if (!audioOn()) return;
    switch (id) {
        case 46: case 413: soundtrackPlay(name); break;
        case 414: case 434: case 745: soundtrackStop(SOUND_EFFECTS); break;
        case 425: case 431: case 433: music(false); break;
        case 426: soundtrackStop(SOUND_MUSIC); break;
        case 428: case 429: case 432: soundtrackTrack(row); break;
        case 430: music(true); break;
    }
}
static void track(const char *name) {
    if (!audioOn()) return;
    if (name) soundtrackMusic(name); else music(engaged());
}
static void visual(int id,const NcsValue *a) {
    switch (id) {
        case 370: rumble=.4f; break;
        case 371: rumble=0; break;
        case 461: cinemaCamera(a[0].i); break;
        case 508: cinemaVideo(a[0].i); break;
        case 510: cinemaVideo(-1); break;
        case 719: case 720: cinemaFade(id==720,a[0].f,a[1].f,a[2].f,a[3].f,a[4].f); break;
        case 738: {
            uint32_t id=worldFind(a[0].s,0,W_PLACEABLE);
            if (worldGet(id)) castAnimate(id,a[1].i,1,0);
            break;
        }
        case 760: case 769: cinemaHold(id==769); break;
    }
}
static void effect(uint32_t actor,WorldPos at,int id,float duration) {
    if (id==6002) { rumble=duration>0 ? duration : .45f; return; }
    if (worldGet(actor) && actor!=worldPC() && worldGet(worldPC())) {
        castShot(worldPC(),actor,duration>0 && duration<1 ? duration : .33f,0xfffdcc77);
    } else if (actor==worldPC() || worldDistance(at,position(worldPC()))<4) flash=.16f;
}
static uint32_t speak(const TalkInfo *info,const TalkNode *n) {
    choice=lineStart=0; speechRemainder=0; more=NULL;
    talkDirty=true;
    // Unstaged trigger narration has no actor to frame. Keep the walking view
    // rather than aiming a reverse shot at a trigger embedded in a wall.
    WorldObject *speaker=worldGet(world.speaker);
    narration=!info->animated_cut && !info->conversation_type && !n->camera_angle &&
        !*n->speaker && (!speaker || speaker->type==W_TRIGGER || world.speaker==world.listener);
    worldFormat(caption,sizeof(caption),languageText(n->text));
    if (!audioOn()) return 0;
    soundtrackStop(SOUND_VOICE);
    uint32_t duration=*n->voice ? soundtrackVoice(n->voice) : 0;
    if (n->sound_exists && *n->sound) {
        uint32_t ms=soundtrackPlay(n->sound);
        if (!duration) duration=ms;
    }
    int race=n->alien_race>0 ? n->alien_race : info->alien_race;
    if (!duration && *n->text && !n->reply && race>0) duration=soundtrackAlien(race,n->emotion,n->index%3);
    return duration;
}
static void resetCamera(void) {
    tracked=worldPC();
    WorldPos p=position(tracked);
    camera=(Camera){.pos=point(p),.yaw=(90-p.yaw)*RAD,.facing=(90-p.yaw)*RAD,.boom=2.55f,.firstPerson=camera.firstPerson};
}
static bool openGeometry(const char *module) {
    closeArea();
    u32 offset=battleSector(module);
    if (!offset || !sectorOpen(offset) || !navOpen()) { fail("Unable to load area",module); return false; }
    cinemaLoad();
    if (audioOn()) soundtrackArea(module,false,false);
    return true;
}
static void openTurret(void) {
    const PlotResource *r=plotFind(3,"","turret");
    FILE *f=plotRead(r);
    if (!f || !turretOpen(f,r->size,world.module,directorTurret)) fail("Unable to load turret",world.module);
    else mode=GUNS;
}
static void entered(void) {
    resetCamera();
    selected=0; mode=ROAM;
    if (directorRace(world.module)) {
        const PlotResource *r=plotFind(3,"","swoop");
        FILE *f=plotRead(r);
        if (f && swoopOpen(f,r->size,world.module)) mode=RACE;
        else fail("Unable to load race",world.module);
    } else if (directorGuns(world.module)) openTurret();
}
static void newWorld(void) {
    worldInit((WorldHooks){.animate=castAnimate,.audio=audio,.visual=visual,.effect=effect,.move=advance,.sight=sight,
        .kill=skirmishKill,.balance=skirmishBalance,.feat=skirmishFeat,.journalXP=logbookXP},(uint32_t)svcGetSystemTick());
    cinemaReset(); cinemaSight(sight);
    camera=(Camera){0};
    mode=ROAM; flash=rumble=0; savePending=false;
}
static void restore(bool latest) {
    closeArea(); newWorld();
    if (!(latest ? logbookContinue() : logbookRestore())) { fail("Save could not be restored","Select another slot or start a new game."); return; }
    if (openGeometry(world.module)) entered();
}
void journeyStart(enum StartChoice start) {
    if (start==TITLE_CONTINUE) { restore(true); return; }
    if (start==TITLE_SAVES) { mode=LOAD_PAGE; logbookOpen(8); return; }
    newWorld();
    if (!openGeometry("001ebo")) return;
    if (!creatorApply() || !directorStart(start==TITLE_EXILE)) {
        fail("Unable to start campaign",worldError()); return;
    }
    entered();
}
static void book(int page) {
    mode=page==5 ? JOURNAL_PAGE : OPTIONS_PAGE;
    logbookOpen(page);
}
static void tab(int id) {
    if (id<=4) { sheetsOpen(id); mode=SHEET; sheetTabs=true; }
    else if (id==6) { if (!game.disableMap) { mode=CHART; zoom=3; } else worldMessage("Map unavailable"); }
    else book(id);
}
static void info(const char *heading,const char *text) {
    COPY(title,heading); worldFormat(caption,sizeof(caption),languageText(text));
    lineStart=0; more=NULL; mode=MESSAGE;
}
static void request(Request r) {
    current=r;
    switch (r.kind) {
        case REQ_DIALOG:
            caption[0]=0; more=NULL; talkDirty=true;
            if (directorBegin(&r,(Performance){speak,castStunt,track,castPlaying})) mode=TALK;
            else { directorClose(); worldMessage(worldError()); }
            break;
        case REQ_MODULE:
            if (!openGeometry(r.name)) return;
            if (!worldEnter(r.name,r.other,false)) fail("Module entry failed",worldError());
            else entered();
            break;
        case REQ_MOVIE:
            if (movieStart(r.name,audioOn())) {
                galleryUnlock(r.name);
                if (audioOn()) {
                    if (conversation) soundtrackPause(true);
                    else soundtrackStop(SOUND_ALL);
                }
                mode=FILM; skipMovie=false;
            } else {
                char notice[96];
                snprintf(notice,sizeof(notice),"%s %.63s",languageText("Missing SD movie:"),r.name);
                worldMessage(notice);
            }
            break;
        case REQ_PAZAAK:{
            PazaakDeck deck={0};
            memcpy(deck.chosen,game.chosen,sizeof(deck.chosen));
            for (uint32_t i=W_FIRST;i<world.count;++i) {
                WorldObject *it=worldGet(i);
                if (it && it->type==W_ITEM && membersInParty(it->owner)) pazaakAdd(&deck,it->ref,it->stack);
            }
            WorldObject *opponent=worldGet(r.target);
            if (pazaakStart(r.a,r.b,r.c,world.credits,&deck,opponent ? opponent->name : NULL,worldRandom(UINT32_MAX))) mode=CARDS;
            else fail("Unable to start Pazaak",r.name);
            break;
        }
        case REQ_PLANETS: planet=r.a; mode=GALAXY; break;
        case REQ_PARTY: case REQ_UPGRADE: case REQ_STORE: case REQ_CONTAINER: case REQ_UNLOCK:
            sheetTabs=false; sheetsRequest(r); mode=SHEET; break;
        case REQ_MESSAGE: if (r.a>=0) info("Message",worldText(r.a)); else if (worldGet(r.actor)) { sheetsOpen(1); mode=SHEET; sheetTabs=true; } break;
        case REQ_AUTOSAVE: savePending=true; break;
        case REQ_END: mode=ENDING; break;
        case REQ_TUTORIAL:{
            const PlotRow *row=plotRow(P_TUTORIAL,r.a);
            if (row && row->value) info("Tutorial",worldText(row->value));
            break;
        }
        case REQ_COMBAT: skirmishStart(r.actor,r.target); break;
        case REQ_TURRET: openTurret(); break;
        default: break;
    }
}
static void pending(void) {
    Request r;
    while (mode==ROAM && worldPoll(&r)) request(r);
    // Starting a DLG can queue a whole flight on the first silent node.
    // Leave other requests (especially module loads) until the DLG closes.
    while (mode==TALK && directorMovie(&r)) request(r);
    if (mode==ROAM && savePending && !worldBusy() && !world.combat) {
        if (!logbookAutosave()) worldMessage("Autosave failed");
        savePending=false;
    }
}

static void roam(u32 down,u32 held,touchPosition t,float dt) {
    WorldObject *player=worldGet(worldPC());
    if (!player) return;
    if (down&KEY_START) { book(7); return; }
    if (engaged()) { skirmishInput(down,held,t,dt); return; }
    if (world.combat) skirmishStep(dt);
    if (worldFrozen()) { if (world.paused && (down&KEY_A)) world.paused=false; return; }
    if (touchRow(down,t,0,40)) { tab(t.px/40); return; }
    if (down&KEY_X) { tab(5); return; }
    if (down&KEY_Y) { tab(1); return; }
    if (down&KEY_ZL) { tab(6); return; }
    if (down&KEY_ZR) { tab(2); return; }
    if (touchRow(down,t,44,154) && t.px<164 && world.partySize>1 && !world.restricted && !game.noSwitch) {
        world.solo=!world.solo;
        return;
    }
    if (touchRow(down,t,44,154) && t.px>=168) {
        unsigned n=(t.py-44)/51;
        if (n<world.partySize && worldGet(world.party[n])) {
            if (world.party[n]==worldPC()) tab(2);
            else if (!world.restricted && !game.noSwitch) world.leader=world.party[n];
        } else if (n==W_PARTY-1 && directorRepairHint()) {
            mode=JOURNAL_PAGE;
            logbookOpenObjective("tutorial_fix_ebo");
        } else tab(4);
        return;
    }
    if (tracked!=worldPC()) resetCamera();
    if (down&KEY_SELECT) { camera.firstPerson=!camera.firstPerson; camera.pitch=0; camera.steering=false; }
    camera.pos=point(player->pos);
    Vec2 travel=travelInput(&camera,held,dt);
    if (camera.moving && !area.actors[worldPC()].action) {
        float d=dt*((held&KEY_B) ? 5.2f : 2.8f);
        Point before=camera.pos;
        Location at=navLocate(before);
        if (navMove(&at,(Vec2){travel.x*d,travel.y*d})) {
            WorldPos to={at.pos.x,at.pos.y,at.pos.z,player->pos.yaw};
            uint32_t blocker=worldBlocking(player->pos,to);
            if (!blocker) {
                camera.pos=at.pos; player->pos=to;
                if (!camera.firstPerson) followTravel(&camera,before,dt);
                player->pos.yaw=90-(camera.firstPerson ? camera.yaw : camera.facing)/RAD;
            } else selected=blocker;
        }
    }
    for (unsigned j=0;j<world.partySize && !world.solo;++j) {
        uint32_t id=world.party[j]; WorldObject *member=worldGet(id);
        if (!member || id==worldPC() || member->flags&(WF_DEAD|WF_HIDDEN) || area.actors[id].action || area.actors[id].follow) continue;
        if (worldDistance(member->pos,player->pos)>1.65f) worldWalk(id,player->pos,dt*5.5f);
    }
    selected=worldTarget(camera.moving ? 0 : selected,false);
    if (touchRow(down,t,200,40)) down|=t.px<248 ? KEY_A : KEY_DRIGHT;
    if (down&KEY_DRIGHT) selected=worldTarget(selected,true);
    if ((down&KEY_A) && selected) { worldUse(selected); selected=0; }
}
static int leave(int result) { finish(); return result; }
static void dialogue(u32 down,touchPosition t,float dt) {
    const bool choices=talk_state(conversation)==TALK_CHOICES;
    int answer=-1;
    bool skip=(down&KEY_A) || touchRow(down,t,CONTINUE_Y-8,240-(CONTINUE_Y-8));
    if (choices) {
        if (down) talkDirty=true;
        int n=talk_count(conversation);
        if (down&(KEY_DUP|KEY_DDOWN)) choice=(choice+n+(down&KEY_DUP ? -1 : 1))%n;
        if (down&(KEY_L|KEY_R)) choice=(choice+n*4+(down&KEY_L ? -4 : 4))%n;
        if (down&KEY_A) answer=choice;
        if (touchRow(down,t,REPLY_Y,4*REPLY_STEP)) {
            int picked=choice/4*4+(t.py-REPLY_Y)/REPLY_STEP;
            if (picked<n) { if (picked==choice) answer=picked; else choice=picked; }
        }
        if (touchRow(down,t,REPLY_END,240-REPLY_END)) choice=(choice+n+(t.px<160 ? -1 : 1))%n;
    } else if (more && *more) {
        if (skip) { lineStart=more-caption; more=NULL; talkDirty=true; }
        return;
    }
    speechRemainder+=dt*1000;
    unsigned ms=(unsigned)speechRemainder;
    speechRemainder-=ms;
    TalkState state=directorAdvance(ms,skip,answer);
    if (!choices && state==TALK_CHOICES) talkDirty=true;
    if (state==TALK_DONE || state==TALK_ABORTED || state==TALK_ERROR) {
        directorClose(); if (audioOn()) soundtrackStop(SOUND_VOICE);
        mode=ROAM;
        // A speaker turning toward the listener must not turn a first-person
        // player around when a proximity tutorial releases control.
        if (tracked!=worldPC() || (!camera.firstPerson && !narration)) resetCamera();
    }
}
static void galaxy(u32 down,touchPosition t) {
    unsigned n=plotCount(P_PLANETS);
    if (down&KEY_B) { mode=ROAM; return; }
    int dir=(down&(KEY_DUP|KEY_DLEFT)) ? -1 : (down&(KEY_DDOWN|KEY_DRIGHT)) ? 1 : 0;
    for (unsigned j=0;dir && j<n;++j) {
        planet=(planet+dir+(int)n)%(int)n;
        if (worldSelectable(planet)) break;
    }
    if (touchRow(down,t,36,180)) {
        int slot=(t.py-36)/30+6*(t.px>=160);
        for (unsigned j=0;j<n;++j) if (worldSelectable(j) && !slot--) { if (planet==(int)j) down|=KEY_A; planet=j; break; }
    }
    if ((down&KEY_A) && worldSelectable(planet)) { directorPlanet(planet); mode=ROAM; }
}
int journeyInput(u32 down,touchPosition touch,float dt) {
    u32 held=hidKeysHeld();
    if (audioOn()) soundtrackUpdate();
    if (mode==FILM) { skipMovie=!current.a && (down&(KEY_START|KEY_A|KEY_B|KEY_TOUCH)); return JOURNEY_PLAY; }
    if (mode==LOAD_PAGE || mode==OPTIONS_PAGE || mode==JOURNAL_PAGE) {
        int result=logbookInput(down,touch);
        if (result==BOOK_TITLE || (result==BOOK_CLOSE && mode==LOAD_PAGE)) return leave(JOURNEY_TITLE);
        if (result==BOOK_QUIT) return leave(JOURNEY_QUIT);
        if (result==BOOK_CLOSE) mode=ROAM;
        if (result==BOOK_LOAD) restore(false);
        if (result==BOOK_SOUND) { muted=!muted; if (muted) soundtrackStop(SOUND_ALL); else music(engaged()); }
        if (result==BOOK_LANGUAGE) { languageOpen(); mode=LOCALE; }
        return JOURNEY_PLAY;
    }
    if (mode==LOCALE) {
        if (languageInput(down,touch)) { if (audioOn()) soundtrackLanguage(languageCode()); book(7); }
        return JOURNEY_PLAY;
    }
    if (mode==SHEET) {
        if (sheetTabs && touchRow(down,touch,0,40) && touch.px>=200) tab(touch.px/40);
        else if (sheetsInput(down,touch)) mode=ROAM;
    } else if (mode==CHART) {
        if (down&(KEY_B|KEY_A|KEY_ZL) || touchRow(down,touch,200,40)) mode=ROAM;
        else if (touchRow(down,touch,0,40)) tab(touch.px/40);
        else if (down&(KEY_L|KEY_R)) zoom=fminf(12,fmaxf(1,zoom+(down&KEY_L ? -1 : 1)));
    } else if (mode==CARDS) {
        PazaakResult result;
        if (pazaakInput(down,touch.px,touch.py,dt,&result)) { directorPazaak(&current,&result); mode=ROAM; }
    } else if (mode==RACE) {
        if (swoopUpdate(down,held,dt)) {
            SwoopResult r=swoopResult();
            swoopApply(worldSetNumber,worldSetBoolean);
            worldTransition(r.module,r.waypoint);
            swoopClose(); mode=ROAM;
        }
    } else if (mode==GUNS) {
        turretUpdate(down,held,dt);
        if (!turretActive()) { turretClose(); mode=ROAM; }
    } else if (mode==GALAXY) galaxy(down,touch);
    else if (mode==MESSAGE || mode==FAILED || mode==ENDING || mode==DEFEAT) {
        if (mode==DEFEAT && (down&KEY_A) && logbookHasSave()) restore(true);
        else if (down&(KEY_A|KEY_B|KEY_START|KEY_TOUCH)) {
            if (mode==MESSAGE && more && *more) { lineStart=more-caption; more=NULL; }
            else if (mode==MESSAGE) mode=ROAM;
            else return leave(JOURNEY_TITLE);
        }
    } else if (mode==ROAM || mode==TALK) {
        if (mode==TALK) {
            if (world.combat) skirmishStep(dt);
            dialogue(down,touch,dt);
        } else if (!game.pending) roam(down,held,touch,dt);
        if ((mode==TALK || mode==ROAM) && !(engaged() && skirmishPaused())) {
            worldTick(dt);
            shot=cinemaTick(dt);
            rumble=fmaxf(0,rumble-dt); flash=fmaxf(0,flash-dt); ++shake;
        }
        if (mode==ROAM && !worldBusy()) {
            bool alive=false;
            for (unsigned i=0;i<world.partySize;++i) {
                WorldObject *member=worldGet(world.party[i]);
                if (member && !(member->flags&WF_DEAD)) alive=true;
            }
            if (!alive) mode=DEFEAT;
            if (combatMusic!=engaged()) music(engaged());
        }
    }
    pending();
    return JOURNEY_PLAY;
}

static void drawScene(C3D_Tex *shading,int transform) {
    WorldObject *p=worldGet(worldPC());
    if (!p || !sector.count) return;
    WorldPos eye,focus,center=p->pos;
    WorldPoint up={0,0,1}; float fov=58;
    bool hide=false;
    if (shot && shot->active && !(mode==TALK && narration)) {
        eye=shot->pos; focus=shot->focus; up=shot->up; fov=shot->fov; center=eye;
    }
    else if (engaged()) { skirmishCamera(&eye,&focus); }
    else {
        Vec2 forward={sinf(camera.yaw),cosf(camera.yaw)};
        float height=p->member.flags&MF_DROID ? .93f : 1.48f;
        focus=p->pos; focus.z+=height;
        if (camera.firstPerson) {
            eye=focus; focus.x+=forward.x; focus.y+=forward.y; focus.z+=tanf(camera.pitch); hide=true;
        } else {
            float limit=navClearance(locate(center),(Vec2){-forward.x,-forward.y},3.05f);
            float boom=fmaxf(.14f,fminf(2.85f,limit-.14f));
            float pitch=fmaxf(-.25f,fminf(.95f,.27f-camera.pitch));
            eye=focus; eye.x-=boom*cosf(pitch)*forward.x; eye.y-=boom*cosf(pitch)*forward.y;
            eye.z+=boom*sinf(pitch)+fmaxf(0,1.3f-boom)*.52f;
            focus.x+=forward.x*.7f; focus.y+=forward.y*.7f; focus.z-=.18f;
        }
    }
    if (rumble>0) eye.z+=sinf(shake*2.7f)*.03f;
    C3D_Mtx projection,view,vp;
    Mtx_PerspTilt(&projection,C3D_AngleFromDegrees(fov),C3D_AspectRatioTop,.065f,320,false);
    Mtx_LookAt(&view,FVec3_New(eye.x,eye.y,eye.z),FVec3_New(focus.x,focus.y,focus.z),FVec3_New(up.x,up.y,up.z),false);
    Mtx_Multiply(&vp,&projection,&view);
    sectorDraw(&vp,point(eye),point(center),shading,transform);
    uint32_t skip=worldPC();
    castDraw(&vp,point(eye),shading,transform,&skip,hide ? 1 : 0);
    if (flash>0) panelOverlay(transform,(float[]){.44f,.74f,1,flash});
    if (shot) { panelOverlay(transform,shot->tint); panelOverlay(transform,shot->fade); }
}

static void radar(bool full) {
    WorldPos p=position(worldPC());
    int x0=full ? 12 : 13,y0=full ? 30 : 46,w=full ? 376 : 143,h=full ? 190 : 148;
    int cx=x0+w/2,cy=y0+h/2;
    float scale=full ? zoom : 6;
    uiRect(x0,y0,w,h,0x0985);
    Location here=locate(p);
    for (int i=0;i<sector.count;++i) {
        Cell *cell=sector.cells+i;
        if (!navConnected(here,(Location){.cell=i})) continue;
        for (int k=0;k<3;++k) {
            if (cell->next[k]>=0) continue;
            Point a=cell->p[k],b=cell->p[(k+1)%3];
            int x=cx+(a.x-p.x)*scale,y=cy-(a.y-p.y)*scale,ex=cx+(b.x-p.x)*scale,ey=cy-(b.y-p.y)*scale;
            if ((x<x0 && ex<x0) || (x>=x0+w && ex>=x0+w) || (y<y0 && ey<y0) || (y>=y0+h && ey>=y0+h)) continue;
            int dx=abs(ex-x),dy=-abs(ey-y),err=dx+dy;
            for (;;) {
                if (x>=x0 && x<x0+w && y>=y0 && y<y0+h) uiRect(x,y,1,1,0x44f4);
                if (x==ex && y==ey) break;
                int e=err*2;
                if (e>=dy) { err+=dy; x+=x<ex ? 1 : -1; }
                if (e<=dx) { err+=dx; y+=y<ey ? 1 : -1; }
            }
        }
    }
    for (uint32_t i=W_EXILE;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (!o || o->owner || o->flags&(WF_HIDDEN|WF_DEAD) || i==worldPC()) continue;
        int x=cx+(o->pos.x-p.x)*scale,y=cy-(o->pos.y-p.y)*scale;
        if (x<=x0+2 || x>=x0+w-2 || y<=y0+2 || y>=y0+h-2) continue;
        if (o->type==W_CREATURE) uiRect(x-1,y-1,3,3,worldReputation(i,worldPC())<=10 ? 0xf907 : MINT);
        else if (o->type==W_DOOR || (o->type==W_WAYPOINT && o->flags&WF_USABLE)) uiRect(x-1,y-1,3,3,(o->flags&WF_LOCKED) ? 0xfca0 : PALE);
        if (i==selected) uiRect(x-2,y-2,5,5,GOLD);
    }
    uiRect(cx-2,cy-2,5,5,GOLD);
    uiRect(cx+7*sinf(camera.yaw)-1,cy-7*cosf(camera.yaw)-1,3,3,PALE);
}
static void hud(void) {
    uiBegin(false);
    radar(false);
    if (world.solo) uiLabel(19,49,133,"Solo",GOLD);
    for (unsigned j=0;j<W_PARTY;++j) {
        WorldObject *o=j<world.partySize ? worldGet(world.party[j]) : NULL;
        int y=45+j*51;
        if (!o) {
            const char *hint=j==W_PARTY-1 ? directorRepairHint() : NULL;
            if (hint) {
                uiLabel(175,y+1,130,"Medpac used",GOLD);
                uiFitLines(175,y+15,130,languageText(hint),PALE,2);
            } else uiLabel(177,y+13,128,world.members.player==W_EXILE ? "Choose party" : "Empty",DIM);
            continue;
        }
        u16 color=world.party[j]==worldPC() ? GOLD : MINT;
        if (world.party[j]==W_EXILE && strcmp(o->name,"The Exile")) uiLiteral(175,y+2,130,o->name,color);
        else uiLabel(175,y+2,130,o->name,color);
        char hp[64]; snprintf(hp,sizeof(hp),"%s %d/%d   %s %d",languageText("HP"),(int)o->hp,(int)o->maxHP,languageText("FP"),(int)o->fp);
        uiLabel(175,y+18,130,hp,PALE);
        if (o->maxHP>0) uiRect(175,y+36,128*fminf(1,(float)o->hp/o->maxHP),3,MINT);
    }
    WorldObject *o=worldGet(selected);
    const char *prompt=o ? (*o->name ? o->name : *o->tag ? o->tag : o->ref) : *worldNotice() ? worldNotice() : world.objects[W_AREA].name;
    char expanded[128];
    if (strchr(prompt,'<')) {
        if (!strcasecmp(prompt,"<FullName>") && world.objects[W_EXILE].gender &&
            !strcmp(world.objects[W_EXILE].name,"The Exile") && !strcmp(languageCode(),"ru"))
            prompt="The Exile (female)";
        else { worldFormat(expanded,sizeof(expanded),prompt); prompt=expanded; }
    }
    uiButton(17,FOOTER_Y,226,prompt,o!=NULL);
    uiButton(248,FOOTER_Y,55,"Next",false);
    uiPresent();
}
static void drawTalk(void) {
    if (!talkDirty) return;
    talkDirty=false;
    if (!*caption && talk_state(conversation)!=TALK_CHOICES) { uiBlank(); return; }
    uiBegin(true);
    WorldObject *o=worldGet(world.speaker);
    if (o && *caption && !talk_info(conversation)->animated_cut && o->type==W_CREATURE)
        uiCenter(160,SPEAKER_Y,o->name,GOLD);
    if (talk_state(conversation)==TALK_CHOICES) {
        int n=talk_count(conversation);
        char text[4096];
        worldFormat(text,sizeof(text),languageText(talk_choice(conversation,choice)->text));
        uiFitLines(TEXT_X,TEXT_Y,TEXT_WIDTH,text,PALE,3);
        for (int j=0;j<4;++j) {
            int index=choice/4*4+j;
            if (index>=n) break;
            const TalkNode *node=talk_choice(conversation,index);
            worldFormat(text,sizeof(text),languageText(node->text));
            uiReplyButton(TEXT_X,REPLY_Y+j*REPLY_STEP,TEXT_WIDTH,*text ? text : "Continue",index==choice);
        }
        snprintf(text,sizeof(text),"<   %d / %d   >",choice+1,n);
        uiCenter(160,REPLY_END,text,MINT);
    } else {
        more=uiLines(TEXT_X,TEXT_Y,TEXT_WIDTH,caption+lineStart,PALE,TEXT_ROWS);
        if (*more || (talk_info(conversation)->skippable && talk_current(conversation) && !talk_current(conversation)->unskippable))
            uiButton(69,CONTINUE_Y,182,*more ? "More" : "Continue",true);
    }
    uiPresent();
}
void journeyDraw(C3D_Tex *shading,int transform) {
    if (mode==FILM) {
        if (!movieStep(transform,skipMovie)) {
            mode=conversation ? TALK : ROAM;
            Request next;
            while (mode!=FILM && directorMovie(&next)) request(next);
            if (mode!=FILM) {
                if (!conversation) music(engaged());
                else {
                    talkDirty=true;
                    if (audioOn()) soundtrackPause(false);
                }
            }
        }
        return;
    }
    if (mode==GUNS) { turretDraw(shading,transform); uiBegin(true); turretBottom(); uiPresent(); return; }
    if (mode==RACE) { swoopDraw(shading,transform); uiBegin(true); swoopHUD(); uiPresent(); return; }
    if (mode==CARDS) { uiTopBegin(); pazaakTop(); panelDraw(transform,true); pazaakBottom(); return; }
    if (mode==SHEET) { uiTopBegin(); sheetsTop(); panelDraw(transform,true); sheetsBottom(); return; }
    if (mode==LOAD_PAGE || mode==OPTIONS_PAGE || mode==JOURNAL_PAGE) {
        uiTopBegin(); logbookTop(); panelDraw(transform,true); logbookBottom(); return;
    }
    if (mode==LOCALE) { panelDraw(transform,false); languageHud(); return; }
    if (mode==CHART) {
        uiTopBegin(); uiCenter(200,10,world.objects[W_AREA].name,GOLD); radar(true); panelDraw(transform,true);
        uiBegin(false);
        uiRect(4,40,312,160,0x0082);
        uiCenter(160,67,"Area Map",GOLD); uiCenter(160,112,"L / R: Zoom",PALE);
        uiButton(30,FOOTER_Y,260,"Close",true); uiPresent(); return;
    }
    if (mode!=FAILED && mode!=ENDING) drawScene(shading,transform);
    if (mode==ROAM) { if (engaged()) skirmishBottom(); else hud(); return; }
    if (mode==TALK) { drawTalk(); return; }
    uiBegin(true);
    if (mode==GALAXY) {
        uiCenter(160,14,"Galaxy Map",GOLD);
        int n=0;
        for (unsigned i=0;i<plotCount(P_PLANETS);++i) if (worldSelectable(i)) {
            uiButton(14+148*(n/6),36+30*(n%6),144,worldText(plotRow(P_PLANETS,i)->value),planet==(int)i); ++n;
        }
        uiCenter(160,217,"A: Travel     B: Back",MINT);
    } else if (mode==DEFEAT || mode==ENDING) {
        uiCenter(160,71,mode==DEFEAT ? "Game Over" : "The End",GOLD);
        uiCenter(160,135,mode==DEFEAT && logbookHasSave() ? "A: Continue     B: Main Menu" : "Main Menu",PALE);
    } else {
        uiCenter(160,SPEAKER_Y,title,GOLD);
        more=uiLines(TEXT_X,TEXT_Y,TEXT_WIDTH,caption+lineStart,PALE,TEXT_ROWS);
        uiButton(40,CONTINUE_Y,240,mode==FAILED ? "Main Menu" : *more ? "More" : "Close",true);
    }
    uiPresent();
}
