#include "voyage.h"

// Keep the driver's fault handler, and also observe the actual cinematic requests.
static void (*logEvent)(const char *,const char *,int);
static unsigned movies, endings;
static bool memoryScene, munitions, carth, bastila, echoes;
static int hkArrival;
enum { RAVAGER=1, TELOS=2, REMOTE=4, DARK=8, LIGHT_A=16, LIGHT_B=32, LIGHT_END=64, CREDITS=128,
       APPROACH=256, LANDING=512, DEPARTURE=1024, HYPERSPACE=2048 };
static void record(const char *kind,const char *ref,int value) {
    logEvent(kind,ref,value);
    if (!strcmp(kind,"entry")) {
        if (!strcasecmp(ref,"hk50shoot") && value==27) memoryScene=true;
        if (!strcasecmp(ref,"hk50mun") && value==4) munitions=true;
        if (!strcasecmp(ref,"hk47hk") && hkArrival<0) hkArrival=value;
        if (!strcasecmp(ref,"carthend")) {
            carth=true;
            if (value==42 || value==44) bastila=true;
        }
        if (!strcasecmp(ref,"pcdead2")) echoes=true;
    }
    if (strcmp(kind,"request")) return;
    if (value==REQ_END) ++endings;
    if (value!=REQ_MOVIE) return;
    static const char *const clips[]={"MalMov05","MalMov01b","MalMov09","MalMov14","MalMov11a","MalMov11b","MalMov12","CreditTSLRCM","MalMov07","MalMov08","TelMov02","HypMov01"};
    for (unsigned i=0;i<COUNT(clips);++i) if (!strcasecmp(ref,clips[i])) movies|=1u<<i;
}
static void watch(void) {
    logEvent=hooks.trace; hooks.trace=record;
    movies=endings=0; memoryScene=munitions=false; hkArrival=-1;
    carth=bastila=echoes=false;
}
static void begin(const char *module) {
    fresh(module); watch(); settle();
}
static void enter(const char *module) { warp(module,NULL); settle(); }
static void available(int npc,const char *ref) {
    NcsValue args[]={{.type='i',.i=npc},{.type='s',.s=ref}},result={.type='i'};
    assert(engineAction(NULL,worldPC(),697,args,2,&result) && result.i); // AddAvailableNPCByTemplate
}
static void hit(uint32_t id,int amount) {
    assert(!conversation && effectsDamage(worldPC(),id,amount,FX_UNIVERSAL,0)>0);
    settle();
}
static void defeat(const char *tag) { hit(byTag(tag),10000); }
static void defeatGroup(const char *tag) {
    unsigned hits=0;
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (o && o->type==W_CREATURE && !strcasecmp(o->tag,tag) && !(o->flags&WF_DEAD))
            hits+=effectsDamage(worldPC(),i,10000,FX_UNIVERSAL,0)>0;
    }
    assert(hits); settle();
}
static void loot(const char *owner,const char *item) {
    useTag(owner);
    uint32_t id=byTag(item);
    assert(world.objects[id].owner==byTag(owner) && membersTransfer(id,worldPC()));
    settle();
}
// Several different consoles and bomb sites share the same tag.
static void console(const char *tag,unsigned index) {
    uint32_t id=worldFind(tag,index,W_PLACEABLE);
    assert(worldGet(id) && !conversation);
    world.objects[worldPC()].pos=position(id);
    useObject(id);
}
static void systems(const char *tag) { useTag(tag); chooseText("system commands"); }
static void logout(void) { chooseText("Log out"); }

enum Trial { OPPOSE_KREIA, WATCH, DEFEND_KREIA };
static void tomb(enum Trial trial) {
    begin("701kor"); world.objects[worldPC()].alignment=95; worldSetNumber("G_PC_LEVEL",16);
    stepAt("tr_cave_banter"); expectStage("hidden_power",11);
    enter("710kor"); stepAt("tr_secret_tomb"); chooseText("go on alone");
    expectStage("hidden_power",30); chooseText("draw your lightsaber"); defeat("npc_v_malak");
    expectStage("hidden_power",40);
    loot("SevrdArm","pad_shyrak"); worldEvent(byTag("SevrdArm"),WE_CLOSE,worldPC()); settle();
    expectStage("jedi_tomb",10);
    loot("jedi_cont","pad_nebel"); worldEvent(byTag("jedi_cont"),WE_CLOSE,worldPC()); settle();
    expectStage("jedi_tomb",90); assert(worldGet(worldFind("Hssiss",2,W_CREATURE)));
    useTag("711_2nd_door"); chooseText("invaluable"); chooseText("Only Revan");
    if (trial!=OPPOSE_KREIA) {
        chooseText("Not this time"); startTalk("g_repsold_capt","re_flash"); chooseText("new orders");
    } else chooseText("We have orders");
    expectStage("hidden_power",restored ? 50 : 40);
    defeatGroup("g_mand_first"); assert(worldNumber("711KOR_Vision_Track")==4);
    // tr_evil_kreia subtracts Kreia from the roster before summoning the opposition.
    if (trial==DEFEND_KREIA) available(6,"p_kreia");
    stepAt("tr_evil_kreia"); expectStage("hidden_power",60);
    chooseText("Kreia? What"); chooseText("What do you mean"); chooseText("The others?");
    chooseText("Atton? Where"); chooseText("calm down"); chooseText("Can I just");
    if (trial==DEFEND_KREIA) {
        chooseText("stand with you"); chooseText("I will protect you");
        assert(worldNumber("711KOR_Party_Count")==3);
        defeat("Atton"); defeat("BaoDur"); defeat("T3M4"); waitFrames(200); settle();
        assert(worldNumber("711KOR_Party_Dead")==3);
    } else {
        if (trial==WATCH) chooseText("stand back and watch");
        else { chooseText("My friends are right"); chooseText("beyond redemption"); }
        defeat("KreiaEvil");
    }
    assert(worldNumber("711KOR_Vision_Track")==6);
    stepAt("tr_last_vision"); stepAt("tr_revan_appears"); chooseText("Many people");
    if (restored) {
        defeat("g_darkpc"); chooseText("What was that"); expectStage("hidden_power",70);
    }
    defeat("revan_fake"); waitFrames(200); settle(); expectStage("hidden_power",99);
    chooseText("ready to leave"); stepAt("To_710"); assert(!strcmp(world.module,"710kor"));
}

void traceFactory(void) {
    useTag("HK47"); chooseText("questions"); chooseText("not an interrogation"); chooseText("Enough with");
    chooseText("Sith hunting"); chooseText("striking from"); chooseText("say that again");
    chooseText("sonic imprint"); chooseText("here you go"); chooseText("shortly before");
    expectStage("hkfactory",10); assert(worldNumber("000_HK47_Sensor")==2);
    chooseText("destroy it"); chooseText("never mind");
}
static void findFactory(void) {
    begin("003ebo"); available(5,"p_hk47"); assert(membersJoin(5));
    traceFactory();
    static const char *const planets[]={"701kor","605dan","402dxn"};
    for (int i=0;i<3;++i) {
        enter(planets[i]); stepAt("tr_hk_atk");
        // With HK-47 present the assassins' weapons lock up instead of
        // offering the challenge reply. He rejoins after the third death.
        assert(!conversation && !membersInParty(W_NPC+5) && world.unescapable);
        expectStage("hkfactory",20+10*i);
        engageSquad();
        defeat("HK501"); defeat("HK502"); defeat("HK503");
        assert(!world.unescapable && membersInParty(W_NPC+5));
        assert(worldNumber("000_HK_50_Encounter")==i+1);
    }
    assert(worldNumber("000_HK_Torture")==1);
    available(0,"p_atton"); // Atton must be aboard to witness the interrogation.
    enter("003ebo"); waitFrames(200); settle(); expectStage("hkfactory",90);
    assert(worldNumber("262TEL_HK_Factory")==1 && worldNumber("000_HK_Torture")==2);
}
static void terminateLine(const char *tag) {
    systems(tag); chooseText("Terminate"); chooseText("Continue");
}
static void startProduction(void) {
    useTag("man_term"); chooseText("programs"); chooseText("schematics"); expectStage("generation51",30);
    chooseText("Resume"); expectStage("generation51",40); logout();
    assert(worldNumber("299TEL_HK51_Active")==1);
}
static void observeTraining(void) {
    chooseText("reconnaissance"); chooseText("Initiate assassination"); assert(!conversation);
}
static void downloadUpgrades(bool primaryFirst) {
    uint32_t hk=worldPC();
    int dex=membersAbility(hk,1),attack=effectsModifier(hk,FX_ATTACK,-1,0);
    for (int i=0;i<2;++i) {
        bool primary=primaryFirst==(i==0);
        systems(primary ? "sec_terminal50" : "sec_terminal51");
        chooseText("check"); chooseText("Download combat upgrades"); logout();
        // Both models share one dexterity enhancement; the 51 adds accuracy.
        assert(membersAbility(hk,1)==dex+1);
        assert(effectsModifier(hk,FX_ATTACK,-1,0)==attack+((!primary || i) ? 3 : 0));
    }
}
static void defeatBackup(void) {
    // The line counter's heartbeat looks for exactly sixteen fallen units.
    unsigned n=0;
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (!o || o->type!=W_CREATURE || strcasecmp(o->tag,"HK51_1") || (o->flags&WF_DEAD)) continue;
        hit(i,10000);
        if (++n==16) {
            waitFrames(180); settle(); expectStage("generation51",100);
        }
    }
    assert(n>=16);
    defeat("HK511"); defeat("HK512"); defeat("HK513");
}
enum Production { OFFLINE, BACKUP_FIRST, HOSTILE, LOYAL };
static void production(enum Production route) {
    expectStage("telosfactory",10); assert(worldPC()==W_NPC+5);
    if (conversation && !strcasecmp(game.dialogue,"hk50cut")) chooseText("Signing off");
    if (route==BACKUP_FIRST) {
        useTag("Temp_Door1"); assert(worldNumber("298TEL_Droid_Cut")==1);
    }
    systems("sec_term"); chooseText("open all"); logout(); expectStage("telosfactory",20);
    if (route==OFFLINE) {
        console("sec_term",4); assert(talk_count(conversation)==1); logout();
        assert(!worldNumber("298TEL_Com_Disabled"));
    }
    useTag("rea_terminal"); chooseText("attempt"); expectStage("telosfactory",30);
    assert(worldNumber("000_HK47_Memory")==1 && !worldNumber("298TEL_Reactor_Down"));
    if (route==BACKUP_FIRST) {
        chooseText("information"); chooseText("execute those droids"); chooseText("testing weapons");
    }
    chooseText("Signing off"); console("sec_term",4); chooseText("disable communications"); logout();
    assert(worldNumber("298TEL_Com_Disabled")==1);
    if (route==OFFLINE) {
        useTag("rea_terminal"); chooseText("attempt"); expectStage("telosfactory",30); logout();
        assert(worldNumber("000_HK47_Memory")==1 && !worldNumber("298TEL_Reactor_Down"));
    }
    if (route==LOYAL) {
        stepAt("MunitionsCut");
        if (conversation) chooseText("Signing off");
        assert(munitions && !conversation);
    }
    // Clear the factory's security droids, including the two probes near
    // the mouse droid. Neither it nor P1D-K will talk during an attack.
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *o=worldGet(i);
        if (o && o->type==W_CREATURE && o->hp>0 && o->faction==1 && worldReputation(i,worldPC())<=10)
            hit(i,10000);
    }
    useTag("P1DK"); chooseText("Delete memory"); assert(!worldNumber("000_HK47_Memory"));
    useTag("rea_terminal"); chooseText("attempt"); expectStage("telosfactory",50);
    assert(worldNumber("298TEL_Reactor_Down")==1);
    // Without an attacker interrupting the HK-50s, the reactor cutaway
    // leads back through their questions before the console reopens.
    if (!strcasecmp(game.dialogue,"hk50cut")) chooseText("Signing off");
    assert(conversation && !strcasecmp(game.dialogue,"reactort"));
    chooseText("Open all"); logout();
    stepAt("HK50mem");
    // hk50shoot entry 27 asks for 40 only after reactor shutdown. It cannot demote 50.
    assert(memoryScene && worldNumber("000_HK47_Memory")==2); expectStage("telosfactory",50);
    chooseText("Operate on self-preservation"); assert(!worldNumber("000_HK47_Memory"));
    if (route!=OFFLINE) {
        useTag("MouseDroid"); assert(world.objects[byTag("datapadhkcore")].owner==worldPC());
    }
    if (route==BACKUP_FIRST || route==LOYAL) startProduction();
    useTag("TO_299TEL"); expectStage("telosfactory",60);
    if (route==BACKUP_FIRST) {
        observeTraining();
        useTag("Inttrain_Door"); observeTraining();
        stepAt("MerTrain"); observeTraining(); assert(worldNumber("299TEL_Mertrain")==1);
        stepAt("HK50FaceOff"); waitFrames(100); settle(); assert(!conversation);
    } else if (conversation) chooseText("Initiate assassination");
    systems("sec_term"); chooseText("shut down"); expectStage("telosfactory",60);
    assert(!worldNumber("299TEL_Mission_Over")); logout();
    if (route==OFFLINE || route==HOSTILE) {
        useTag("sec_terminal51"); chooseText("step away"); expectStage("generation51",20);
        if (route==HOSTILE) {
            useTag("TO_299TEL"); startProduction(); useTag("TO_299TEL"); expectStage("telosfactory",60);
        }
    }
    if (route==BACKUP_FIRST || route==LOYAL) downloadUpgrades(route==BACKUP_FIRST);
    if (route==BACKUP_FIRST) {
        // Installing an HK-50 core blocks destruction of its own production line.
        systems("sec_terminal50"); chooseText("check"); chooseText("Download HK-50");
        chooseText("system commands"); chooseText("Terminate"); chooseText("Continue");
        assert(!worldNumber("299TEL_HK50")); expectStage("telosfactory",60);
        systems("sec_terminal50"); chooseText("check"); chooseText("Remove"); logout();
        terminateLine("sec_terminal51"); logout(); expectStage("telosfactory",71);
        expectStage("generation51",105); assert(worldNumber("299TEL_HK51")==4);
    } else if (route!=OFFLINE) {
        systems("sec_terminal51"); chooseText("check"); chooseText("Download HK-51");
        chooseText("Upload HK-47"); logout(); expectStage("generation51",70);
        assert(worldNumber("299TEL_HK51_Core")==1);
        systems("sec_term"); chooseText("Commission"); assert(!worldNumber("299TEL_Mission_Over")); logout();
        terminateLine("sec_terminal51"); assert(!worldNumber("299TEL_HK51")); expectStage("generation51",70);
        if (route==HOSTILE) {
            systems("sec_terminal51"); chooseText("check"); chooseText("Remove"); logout();
            expectStage("generation51",69); assert(!worldNumber("299TEL_HK51_Core"));
        }
    }
    terminateLine("sec_terminal50"); logout(); assert(worldNumber("299TEL_HK50")==4);
    switch (route) {
    case OFFLINE: expectStage("telosfactory",69); break;
    case BACKUP_FIRST: expectStage("telosfactory",80); break;
    case HOSTILE:
        expectStage("telosfactory",70); expectStage("generation51",90);
        assert(world.objects[byTag("HK511")].flags&WF_HOSTILE);
        defeatBackup();
        terminateLine("sec_terminal51"); logout(); expectStage("generation51",105);
        expectStage("telosfactory",80); break;
    case LOYAL:
        expectStage("telosfactory",72); expectStage("generation51",80);
        assert(worldNumber("299TEL_HK51_Active")==3); break;
    }
    systems("sec_term");
    if (route==LOYAL) {
        chooseText("Commission"); assert(worldNumber("299TEL_Mission_Over")==2);
    } else {
        chooseText("shut down"); expectStage("telosfactory",90);
        assert(worldNumber("299TEL_Mission_Over")==1);
    }
    logout(); expectStage("telosfactory",100); expectStage("generation51",route==LOYAL ? 130 : 120);
    assert((movies&TELOS) && !strcmp(world.module,"221tel") && worldPC()==W_EXILE);
    chooseText("How did this happen"); chooseText("no fuel"); chooseText("get to the Ravager");
    assert(!conversation);
}

static void factory(enum Production route) {
    begin("298tel");
    production(route);
}
void commissionFactory(void) {
    assert(!strcmp(world.module,"298tel"));
    watch();
    production(LOYAL);
    hooks.trace=logEvent;
}

static void site(unsigned index) {
    WorldObject *o=worldGet(worldFind("tr_851dem",index,W_TRIGGER));
    assert(o && o->points && !conversation);
    WorldPos p={0};
    for (uint32_t i=0;i<o->points;++i) {
        WorldPoint v=world.vertices[o->polygon+i]; p.x+=v.x; p.y+=v.y; p.z+=v.z;
    }
    p.x/=o->points; p.y/=o->points; p.z/=o->points;
    world.objects[worldPC()].pos=p; settle();
    assert(worldNumber("851NIH_BOMBSITE")==1+(int)index);
    chooseText("Set one of the proton cores");
}
static void demolish(bool masterDead) {
    site(0); expectStage("DestroyRavager",20); chooseText("Hold your position");
    site(1); expectStage("DestroyRavager",30); chooseText("Understood");
    site(2); expectStage("DestroyRavager",40); chooseText("Hold on");
    assert(worldNumber("851NIH_Bomb_Ravager")==1);
    useTag("851mis"); expectStage("DestroyRavager",55);
    useTag("851com"); chooseText("Activate"); chooseText("Override"); logout();
    assert(worldNumber("851NIH_Missile_Bay")==1);
    useTag("851mis"); chooseText("Remove"); expectStage("DestroyRavager",57);
    assert(worldNumber("851NIH_Missile_Bay")==2);
    site(3); chooseText(masterDead ? "out of here" : "kill the Master");
    expectStage("DestroyRavager",masterDead ? 70 : 60); assert(worldNumber("851NIH_Bomb_Ravager")==3);
}
static void destroyRavager(bool bridgeFirst,bool sacrifice,bool evilRevan,bool femaleRevan) {
    if (!bridgeFirst) demolish(false);
    stepAt("TO_852NIH"); assert(!strcmp(world.module,"852nih"));
    stepAt("852nih"); chooseText("Your path"); chooseText("Then let us end");
    if (restored) chooseText("Even now");
    uint32_t lord=byTag("DarthNihilus");
    hit(lord,world.objects[lord].hp-world.objects[lord].maxHP/3); waitFrames(160); settle();
    chooseText(sacrifice ? "must be sacrificed" : "Stay with me");
    defeat("DarthNihilus"); waitFrames(200); settle(); expectStage("DefeatDarthNihilus",99);
    assert(worldNumber("852NIH_Nihilus_Dead")==1);
    if (sacrifice) {
        assert(worldNumber("852NIH_VisasSacrifice")==1 && worldNumber("000_Visas_Dead")==1);
        chooseText("It was sufficient"); chooseText("Leave in silence");
    } else if (bridgeFirst) chooseText("Leave the body");
    else {
        chooseText("what are you doing"); chooseText("bring me the mask"); chooseText("get out of here");
        assert(world.objects[byTag("NihilusMask")].owner==worldPC() && !worldNumber("000_Visas_Dead"));
    }
    expectStage("DestroyRavager",bridgeFirst ? 10 : 70);
    stepAt("TO_852NIH"); assert(!strcmp(world.module,"851nih"));
    if (bridgeFirst) {
        stepAt("tr_222esc"); chooseText("step away"); expectStage("DestroyRavager",10);
        demolish(true);
    }
    stepAt("tr_222esc"); expectStage("DestroyRavager",99); chooseText("leave the Ravager");
    assert(movies&RAVAGER);
    if (!evilRevan) {
        assert(carth && !strcmp(world.module,"205tel"));
        chooseText("what about"); chooseText("Lead on"); chooseText("mutual acquaintance");
        chooseText(femaleRevan ? "did not see her" : "did not see him");
        chooseText("where Revan went"); chooseText("cannot give up hope");
        chooseText("Republic strong"); chooseText("How did you know Revan");
        chooseText("Revan's ship"); chooseText("tell you what I find");
    }
    waitFrames(320); settle();
    assert(carth==!evilRevan && bastila==(!evilRevan && !femaleRevan));
    assert(echoes==restored);
    unsigned voyage=DEPARTURE|HYPERSPACE|APPROACH|LANDING;
    assert((movies&voyage)==voyage && !strcmp(world.module,"901mal") && !conversation);
}

static void ravager(bool bridgeFirst,bool sacrifice,bool evilRevan) {
    begin("851nih"); expectStage("DefeatDarthNihilus",10); expectStage("DestroyRavager",10);
    available(0,"p_atton");
    assert(worldScript(evilRevan ? "a_setrevanevil" : "a_setrevangood",worldPC(),0,NULL));
    assert(worldScript(bridgeFirst ? "a_setrevanfem" : "a_setrevanmale",worldPC(),0,NULL));
    destroyRavager(bridgeFirst,sacrifice,evilRevan,bridgeFirst);
}

enum RemoteFate { CAPTIVE, UNSUPPORTED, HK50_SUPPORT, HK51_SUPPORT, DESTROYED };
static void bridge(void) {
    stepAt("SealDoors"); defeat("StormBeastGBoss"); waitFrames(300); settle();
    stepAt("tr_london_bridge");
}
enum MiraFate { LOSE, EXECUTE, SPARE, RECRUIT };
static void faceHanharr(enum MiraFate fate) {
    stepAt("tr_mira_han"); stepAt("TO_902MAL");
    assert(!strcmp(world.module,"902mal"));
    if (!restored) bridge();
    assert(worldPC()==W_NPC+7);
    if (fate==LOSE) {
        uint32_t enemy=byTag("Hanharr2");
        assert(effectsDamage(enemy,worldPC(),10000,FX_UNIVERSAL,0)>0); settle();
        worldEvent(enemy,WE_END_ROUND,worldPC()); settle();
    } else {
        defeat("Hanharr2");
        if (fate==EXECUTE) chooseText("Prepare to die");
        else if (fate==SPARE) {
            chooseText("no need"); chooseText("I won't kill you"); chooseText("cold blood");
            chooseText("something I will face");
        } else {
            chooseText("no need"); chooseText("So you serve"); chooseText("owe me twice");
            chooseText("Lead me to Kreia"); chooseText("Then lead on");
        }
    }
    waitFrames(400); settle();
    assert(worldNumber("000_Mira_Dead")== (fate==LOSE));
    // Stock immediately switches from Mira to the Remote if available.
    assert(!conversation);
    assert(!strcmp(world.module,restored ? "902mal" : "901mal"));
    if (!restored) expectStage("MassShadowGenerator",10);
}
static void mira(enum MiraFate fate) {
    begin("901mal"); available(7,"p_mira"); faceHanharr(fate);
    assert(worldPC()==W_EXILE);
}
static void consoles(enum RemoteFate fate);
static void massShadow(enum RemoteFate fate) {
    if (restored && fate==CAPTIVE) {
        begin("003ebo"); assert(worldScript("startmalachor",worldPC(),0,NULL)); settle();
        assert((movies&(APPROACH|LANDING))==(APPROACH|LANDING) && !strcmp(world.module,"901mal"));
        enter("902mal");
    } else begin("902mal");
    if (fate!=CAPTIVE) {
        worldSetNumber("000_HK47_Joined",1);
        if (fate==HK51_SUPPORT) worldSetNumber("299TEL_HK51_Core",1);
        worldSetNumber("299TEL_HK50",fate==UNSUPPORTED ? 3 : 4);
    }
    available(1,"p_baodur");
    NcsValue puppet[]={{.type='i',.i=0},{.type='s',.s="p_remote"}},result={.type='i'};
    assert(engineAction(NULL,worldPC(),836,puppet,2,&result) && result.i);
    puppet[1]=(NcsValue){.type='i',.i=1};
    assert(engineAction(NULL,worldPC(),838,puppet,2,&result) && result.i);
    bridge(); consoles(fate);
}
static void consoles(enum RemoteFate fate) {
    expectStage("MassShadowGenerator",10);
    assert(!strcmp(world.module,"901mal") && worldNumber("901MAL_REMOTE")==1);
    assert(worldPC()==W_NPC+1 && byTag("Remote")==worldPC());
    useTag("Console"); chooseText("Enter sequence"); expectStage("MassShadowGenerator",20); logout();
    useTag("Console"); assert(talk_count(conversation)==1); logout();
    assert(worldNumber("901MAL_Mass_Shadow")==1);
    console("Console",1); chooseText("Enter sequence"); expectStage("MassShadowGenerator",30); logout();
    stepAt("TO_902MAL"); assert(!strcmp(world.module,"902mal"));
    console("Console",1); chooseText("Enter sequence"); logout();
    assert(worldNumber("901MAL_Mass_Shadow")==2);
    useTag("Console"); chooseText("Enter sequence"); expectStage("MassShadowGenerator",40); logout();
    if (fate==DESTROYED) {
        // HK-47's Repair rank is the deciding check in c_hkrep_lt (not the Exile's).
        available(5,"p_hk47"); assert(membersJoin(5)); world.objects[W_NPC+5].skills[5]=20;
    }
    console("Console",1); chooseText("Enter sequence"); waitFrames(800); settle();
    assert(worldNumber("901MAL_Mass_Shadow")==4);
    assert(movies&REMOTE);
    assert(hkArrival==(fate==CAPTIVE ? -1 : fate==HK51_SUPPORT ? 24 : fate==UNSUPPORTED ? 14 : 26));
    expectStage("MassShadowGenerator",fate==CAPTIVE ? 85 : fate==DESTROYED ? 90 : 99);
    assert(worldNumber("000_Remote_Dead")== (restored && (fate==CAPTIVE || fate==DESTROYED)));
    assert(!strcmp(world.module,"903mal") && !conversation);
}
static void provingGrounds(void) {
    begin("903mal");
    stepAt("TO_905MALa");
    assert(!strcasecmp(world.module,"905mal"));
    useTag("JediCellDoor");
    assert(conversation && !strcasecmp(game.dialogue,"903corps"));
    chooseText("powerful lightsaber crystal");
    uint32_t crystal=byTag("u_l_crys_x23");
    assert(world.objects[crystal].owner==byTag("903corps"));
    useTag("903corps");
    assert(interaction.kind==REQ_CONTAINER && interaction.actor==byTag("903corps"));
    assert(membersTransfer(crystal,worldPC()));
    worldEvent(interaction.actor,WE_CLOSE,worldPC()); settle();
    stepAt("TO_905MALb");
    assert(!strcasecmp(world.module,"903mal") && world.objects[byTag("u_l_crys_x23")].owner==worldPC());
    stepAt("TO_905MALc");
    assert(!strcasecmp(world.module,"905mal") && (world.objects[byTag("JediCellDoor")].flags&WF_OPEN));
    stepAt("TO_905MALd");
    assert(!strcasecmp(world.module,"903mal"));
    if (!restored) {
        stepAt("TO_906MALa");
        assert(!strcasecmp(world.module,"906mal"));
        stepAt("TO_903MALb");
        assert(!strcasecmp(world.module,"903mal"));
    }
}

static void cells(bool rescue,bool disciple) {
    stepAt(disciple ? "TO_906MALa" : "TO_906MALb");
    assert(!strcasecmp(world.module,"906mal"));
    systems("prsn_terminal");
    if (rescue) {
        chooseText("Open Cell"); chooseText("escort"); chooseText("never been here"); chooseText("get to safety");
        assert(worldNumber("906_Visas_Free") && worldNumber("906_HandDisc_Free"));
    } else { chooseText("Flood"); logout(); }
    assert(worldNumber("000_Visas_Dead")==!rescue && worldNumber("000_Mira_Dead")==!rescue);
    assert(worldNumber("000_Mand_Dead")==!rescue && !conversation);
    assert(worldNumber(disciple ? "000_Disciple_Dead" : "000_Handmaiden_Dead")==!rescue);
    stepAt(disciple ? "TO_903MALb" : "TO_903MALa");
    assert(!strcasecmp(world.module,"903mal") && !conversation);
}
static void prisoners(bool rescue,bool disciple) {
    begin("903mal"); available(9,"p_visas"); available(7,"p_mira"); available(2,"p_mand");
    if (disciple) available(11,"p_disciple"); else available(4,"p_handmaiden");
    cells(rescue,disciple);
}
static void sion(void) {
    stepAt("tr_sionenter"); stepAt("tr_sion");
    if (!worldNumber("000_PLAYER_GENDER")) chooseText("Stand aside");
    chooseText("bear no hatred");
    // The hallway also contains a non-boss DarthSion with the same tag.
    uint32_t boss=byTag("DarthSion");
    if (strcmp(world.objects[boss].ref,"n_darthsion002")) boss=worldFind("DarthSion",1,W_CREATURE);
    assert(worldGet(boss) && !strcmp(world.objects[boss].ref,"n_darthsion002"));
    const char *const rounds[]={"can be defeated","already chosen","even should you beat me","already been defeated"};
    for (unsigned i=0;i<COUNT(rounds);++i) {
        hit(boss,10000); waitFrames(200); settle(); chooseText(rounds[i]);
        if (i==1 && conversation) chooseText("stop deceiving yourself");
        if ((i==1 || i==2) && conversation) chooseText("eroded Sion's will");
    }
    chooseText("It is simple"); chooseText("It is the truth");
    assert((world.objects[boss].flags&WF_DEAD) && !conversation);
    stepAt("TO_904MAL"); assert(!strcmp(world.module,"904mal"));
}

// Stock contains this dialogue without the restored a_endsls caller.
static void farewell(bool visas) {
    begin("904mal");
    int n=visas ? 9 : 4;
    available(n,visas ? "p_visas" : "p_handmaiden");
    assert(membersJoin(n));
    startTalk(visas ? "VisasMarr" : "Handmaiden","904end");
    assert(world.speaker==W_NPC+(unsigned)n && talk_current(conversation)->index==(unsigned)visas);
    chooseText("edge of known space");
    assert(world.speaker==W_NPC+(unsigned)n && talk_current(conversation)->index==2u+visas);
    chooseText("others will come");
    assert(!conversation && !endings && !worldNumber("GBL_GAME_COMPLETE"));
}
enum Ending { LIGHT_SIDE, DARK_SIDE, ATTON_WINS, ATTON_LOSES, VISAS_STAYS, HANDMAIDEN_STAYS };
static void confrontKreia(enum Ending ending);
static void trayus(enum Ending ending) {
    bool dark=ending==DARK_SIDE || ending==HANDMAIDEN_STAYS;
    begin("904mal");
    if (ending==ATTON_WINS || ending==ATTON_LOSES) {
        available(0,"p_atton"); enter("909mal"); assert(worldPC()==W_NPC);
        if (ending==ATTON_WINS) defeat("909sion");
        else {
            uint32_t s=byTag("909sion");
            assert(effectsDamage(s,worldPC(),10000,FX_UNIVERSAL,0)>0); settle();
            worldEvent(s,WE_END_ROUND,worldPC()); settle();
        }
        assert(worldNumber("903_Atton_Sion")== (ending==ATTON_WINS ? 1 : 2));
        assert(!strcmp(world.module,"903mal")); enter("904mal");
    } else if (ending==VISAS_STAYS) {
        available(9,"p_visas"); worldSetNumber("906_Visas_Free",1); worldSetNumber("000_Remote_Dead",1);
    } else if (ending==HANDMAIDEN_STAYS) {
        available(4,"p_handmaiden"); worldSetNumber("906_HandDisc_Free",1);
    }
    world.objects[worldPC()].alignment=dark ? 5 : 90;
    worldSetNumber("G_PC_Align_Val",world.objects[worldPC()].alignment);
    confrontKreia(ending);
}

static void confrontKreia(enum Ending ending) {
    bool dark=ending==DARK_SIDE || ending==HANDMAIDEN_STAYS;
    useTag("Kreia"); chooseText("I have come to kill"); chooseText("Then let us end");
    assert(worldNumber("904MAL_Kreia_Battle")==1);
    defeat("Kreia"); chooseText("Yield"); chooseText("I am Jedi"); waitFrames(150); settle();
    assert(worldNumber("904MAL_Kreia_Battle")==2);
    if (ending==HANDMAIDEN_STAYS) {
        defeat("Kreia"); waitFrames(100); settle();
    } else {
        defeatGroup("LightsaberFloat"); assert(worldNumber("904MAL_Lightsaber")==3);
    }
    assert(worldNumber("904MAL_Kreia_Battle")==3);
    if (dark) { chooseText("Proud words"); chooseText("core of this planet"); }
    else { chooseText("still time to save you"); chooseText("Rest now"); }
    if (ending==ATTON_LOSES) {
        chooseText("Be still"); chooseText("You did, Atton"); chooseText("I knew"); chooseText("until the end");
    } else if (ending==VISAS_STAYS || ending==HANDMAIDEN_STAYS) {
        chooseText("edge of known space"); chooseText("others will come");
    }
    assert(worldNumber("GBL_GAME_COMPLETE")== (dark ? 2 : 1));
    unsigned finish=dark || ending==VISAS_STAYS ? DARK : LIGHT_A|LIGHT_B|LIGHT_END;
    assert((movies&(DARK|LIGHT_A|LIGHT_B|LIGHT_END|CREDITS))==(finish|(restored ? CREDITS : 0)));
    assert(endings==1 && !conversation);
}
void ending(void) {
    assert(!strcmp(world.module,"851nih") && !worldNumber("GBL_GAME_COMPLETE"));
    watch();
    destroyRavager(false,false,worldNumber("101PER_Revan_End"),worldNumber("101PER_Revan_Sex"));
    assert(world.available&(1u<<7));
    faceHanharr(SPARE);
    if (restored) { bridge(); waitFrames(80); settle(); }
    bool backup=restored && worldNumber("299TEL_HK51_Core");
    consoles(backup ? HK51_SUPPORT : CAPTIVE);
    if (restored) cells(true,!worldNumber("000_PLAYER_GENDER"));
    sion();
    assert(worldNumber("G_PC_Align_Val")>49);
    confrontKreia(restored && !backup ? VISAS_STAYS : LIGHT_SIDE);
    hooks.trace=logEvent;
}

void finaleCases(void) {
    tomb(OPPOSE_KREIA); tomb(WATCH); tomb(DEFEND_KREIA);
    if (restored) {
        findFactory(); factory(OFFLINE); factory(BACKUP_FIRST); factory(HOSTILE); factory(LOYAL);
    }
    ravager(false,false,false); ravager(true,false,false);
    ravager(false,restored,true);
    mira(LOSE); mira(EXECUTE); mira(SPARE);
    if (restored) mira(RECRUIT);
    massShadow(CAPTIVE);
    provingGrounds();
    if (restored) {
        massShadow(UNSUPPORTED); massShadow(HK50_SUPPORT); massShadow(HK51_SUPPORT); massShadow(DESTROYED);
        prisoners(true,false); prisoners(false,false); prisoners(true,true); prisoners(false,true);
        trayus(ATTON_WINS); trayus(ATTON_LOSES); trayus(VISAS_STAYS); trayus(HANDMAIDEN_STAYS);
    }
    if (!restored) { farewell(false); farewell(true); }
    trayus(LIGHT_SIDE); trayus(DARK_SIDE); begin("903mal"); sion();
}
