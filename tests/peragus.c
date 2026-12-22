#include "peragus.h"
#include "sheets.h"
#include "telos_course.h"
#include "turret_battle.h"

void winOrbit(void) { fight(true,VICTORY); }

static void arrive(const char *module) {
    assert(!strcasecmp(world.module,module));
    assert(worldGet(worldPC()) && worldGet(worldPC())->hp>0);
}

static void first(unsigned count) {
    while (count--) choose(0);
}

static void opened(const char *tag) {
    assert(worldGet(byTag(tag))->flags & WF_OPEN);
}

// Several corpses and lockers share a tag. Find the container holding the
// original quest item, then perform the inventory transfer and OnClosed event.
static void loot(const char *itemTag) {
    assert(!conversation);
    uint32_t item=byTag(itemTag),id=worldGet(item)->owner;
    WorldObject *box=worldGet(id);
    assert(box && box->type==W_PLACEABLE && !(box->flags & WF_LOCKED));
    WorldPos p=position(id); p.x-=.6f;
    worldGet(worldPC())->pos=p;
    useObject(id);
    assert(!conversation);
    for (uint32_t j=W_FIRST;j<world.count;++j) {
        WorldObject *o=worldGet(j);
        if (o && o->type==W_ITEM && o->owner==id) assert(membersTransfer(j,worldPC()));
    }
    assert(worldGet(item)->owner==worldPC());
    worldEvent(id,WE_CLOSE,worldPC()); settle();
}

static void supplies(const char *ref,int count) {
    assert(worldGet(worldSpawn(ref,W_ITEM,position(worldPC()),worldPC(),count)));
}

static void administration(Route route) {
    assert(!strcmp(world.module,"101per") && worldPC()==W_EXILE);
    // Character and ordinary consumables are the only starting checkpoints.
    WorldObject *pc=worldGet(W_EXILE);
    pc->stats[3]=16;
    pc->skills[0]=pc->skills[3]=pc->skills[4]=pc->skills[5]=pc->skills[7]=4;
    supplies("g_i_progspike01",7);
    settle();
    arrive("101per");
    expectStage("RecentHistory",10);
    useTag("MedCom");
    chooseText("patient treatment"); chooseText("Treat Injury");
    expectStage("MedBayMur",10);
    assert(worldNumber("101PER_Know_Sedatives"));
    if (route==RECORDINGS) {
        chooseText("track the treatment");
        expectStage("MedBayMur",20);
        assert(worldNumber("101PER_XP_Sedatives"));
    }
    chooseText("medical bay functions"); chooseText("unlock door to morgue"); chooseText("log out");
    assert(!(worldGet(byTag("MorgueDoor"))->flags & WF_LOCKED));
    loot("PlasmaTorch");
    first(3); chooseText("Harbinger");
    expectStage("RecentHistory",20);
    first(6); // Jedi past, the missing ship, and why we have to leave.
    expectStage("RecoverEbonHawk",10);
    chooseText("return soon");
    assert(!conversation && worldNumber("101PER_Talk_Kreia"));
    stepAt("KreiaGrdRmWarn"); first(2);
    useTag("Adm_Console"); chooseText("Activate the switch"); chooseText("Log out");
    assert(!(worldGet(byTag("PrisonRoomDr"))->flags & WF_LOCKED));
    stepAt("KreiaPrisonWarn"); waitFrames(50);
    useTag("PrisonRoomDr"); waitFrames(80);
    first(6); // Ask about the prison, Peragus II and the explosion.
    first(6); // Jedi bounty, Civil War and Revan's fate.
    first(3); chooseText("I trust you");
    first(6); // Move to the console and restore communications.
    assert(!conversation && worldNumber("101PER_Know_Adm_Code"));
    useTag("Adm_Console"); chooseText("comm system"); chooseText("Hangar Bay 25");
    first(5); // Call T3 and order him to find an emergency exit.
    waitFrames(100);
    arrive("106per");
    assert(worldPC()==W_NPC+8);
    expectStage("RescuePC",10);
}

static void takeSupplies(const char *ref) {
    // Identical tags occur on other containers and in the Exile's inventory.
    for (uint32_t i=W_FIRST;i<world.count;++i) {
        WorldObject *it=worldGet(i);
        if (!it || it->type!=W_ITEM || strcasecmp(it->ref,ref)) continue;
        uint32_t id=it->owner;
        WorldObject *box=worldGet(id);
        if (!box || box->type!=W_PLACEABLE) continue;
        worldGet(worldPC())->pos=position(id);
        worldUse(id);
        Request r;
        assert(worldPoll(&r) && r.actor==id);
        if (r.kind==REQ_UNLOCK) {
            sheetsRequest(r);
            assert(sheetsInput(1,(touchPosition){0})); // A: Security
            assert(worldPoll(&r) && r.actor==id);
        }
        assert(r.kind==REQ_CONTAINER);
        sheetsRequest(r);
        assert(sheetsInput(1024,(touchPosition){0})); // X: Take All
        settle();
        return;
    }
    fprintf(stderr,"No container holding %s in %s\n",ref,world.module);
    abort();
}

static void emergencyHatch(void) {
    stepAt("EbonHawkCam");
    expectStage("RecoverEbonHawk",15);
    uint32_t size;
    FILE *sheet=fixture(".sheets",&size);
    assert(sheetsLoad(sheet,size));
    useTag("Door_to_103PER2"); waitFrames(80); arrive("103per");
    takeSupplies("g_i_parts01");
    takeSupplies("g_i_trapkit015");
    useTag("DOOR_103PER2"); waitFrames(80); arrive("106per");
    WorldObject *mine=worldGet(byTag("G_I_TRAPKIT015"));
    assert(mine->owner==worldPC() && mine->stack==3);
    assert(!worldExplosive(worldGet(byTag("TrafficWestDoor")),mine));
    useTag("BlastDoor");
    assert(interaction.kind==REQ_UNLOCK && interaction.actor==byTag("BlastDoor"));
    sheetsRequest(interaction);
    assert(sheetsInput(1,(touchPosition){0})); // A: Blast with the recovered sonic mine
    settle();
    opened("BlastDoor");
    assert(mine->stack==2 && !(worldGet(byTag("BlastDoor"))->flags&WF_LOCKED));
    takeSupplies("g_i_progspike01");
    sheetsExit(); fclose(sheet);
    useTag("HangarTer"); chooseText("Replace the missing parts");
    chooseText("emergency control"); chooseText("Run diagnostic");
    expectStage("RescuePC",20);
    chooseText("Check status"); chooseText("door to the fuel depot"); chooseText("Log out");
    opened("TrafficWestDoor");
    useTag("Door_to_103PER"); waitFrames(80);
    arrive("103per");
    assert(worldPC()==W_NPC+8);
    useTag("ComputerPanel"); chooseText("emergency system schematics"); chooseText("Open emergency hatch");
    expectStage("RescuePC",99);
    chooseText("Log out"); waitFrames(100);
    arrive("101per");
    assert(worldPC()==W_EXILE && worldNumber("103PER_T3_Ambush")==2);
    chooseText(world.objects[W_EXILE].gender ? "I don't really want to talk" : "Give him a little more time");
    expectStage("RecoverEbonHawk",17);
    expectStage("RescueT3",10);
    first(5); // Tell Atton to stay behind and accept the comlink.
    assert(!conversation && worldNumber("101PER_Open_Hatch"));
    stepAt("To_102PER"); arrive("102per");
    stepAt("AttonCom"); first(2);
    useTag("Shftcom"); chooseText("fuel containment"); chooseText("Shut down containment"); chooseText("Log out");
    useTag("Door_To_103PER"); waitFrames(120);
    arrive("103per");
}

static void fuelDepot(Route route) {
    chooseText("How do you know me"); chooseText("How did you get here");
    first(2); chooseText("from the Harbinger to here");
    expectStage("RecentHistory",30);
    chooseText("attacked the small freighter");
    expectStage("RecentHistory",40);
    chooseText("other questions"); chooseText("into the Peragus hangar bay");
    first(3);
    expectStage("RecoverEbonHawk",20);
    first(4);
    expectStage("VoiceprintProtocol",10);
    chooseText("already have the code"); chooseText("bypass the voiceprint"); chooseText("I'll be going");
    assert(!conversation && worldNumber("103PER_HK50_Code"));
    if (route==RECORDINGS) {
        useTag("DroCon"); chooseText("system ID signature");
        expectStage("MedBayMur",30);
        chooseText("Log out");
        useTag("Door_to101PER"); arrive("101per");
        useTag("Atton"); chooseText("sealed with a voiceprint"); chooseText("It looks that way");
        expectStage("VoiceprintProtocol",15);
        chooseText("return if I find anything");
        useTag("PERDoor103"); arrive("103per");
    }
    loot("SonicImprintSensor");
    expectStage("VoiceprintProtocol",20);
    if (route==SABOTAGE) {
        useTag("DroCon"); chooseText("Destroy the console"); waitFrames(100);
        expectStage("VoiceprintProtocol",90);
    } else {
        useTag("HK50"); chooseText("body there"); chooseText("Screams?");
        if (route==RECORDINGS) {
            chooseText("Can you repeat that");
            expectStage("VoiceprintProtocol",30);
            chooseText("heard enough");
            useTag("DroCon"); chooseText("maintenance logs"); chooseText("Voiceprint ID");
            expectStage("VoiceprintProtocol",40);
            chooseText("Log out");
            useTag("Door_to101PER"); arrive("101per");
            useTag("SecTer"); chooseText("Check security records"); chooseText("Mining droid maintenance logs");
            expectStage("VoiceprintProtocol",50);
            assert(worldNumber("103PER_Voice_Frag_1") && worldNumber("103PER_Voice_Frag_2") && worldNumber("103PER_Voice_Frag_3"));
            chooseText("Log out"); useTag("PERDoor103"); arrive("103per");
        } else {
            chooseText("speak the voice code"); chooseText("mimic voices");
            expectStage("VoiceprintProtocol",98);
            chooseText("heard enough");
        }
        useTag("DroCon"); chooseText("Enter voiceprint code");
        expectStage("VoiceprintProtocol",99);
        if (route==RECORDINGS) {
            // Vanilla requires checking the signature again after the voice log.
            chooseText("system ID signature"); expectStage("MedBayMur",40);
            chooseText("Return to main"); chooseText("Access cameras"); chooseText("Fuel line sensors");
            expectStage("RescueT3",20);
            assert(worldNumber("103PER_T3_Spotted"));
            chooseText("Return to main");
        }
        chooseText("Open door to airlock"); chooseText("Log out");
    }
    opened("SecurityDoor104PER");
    loot("spacesuit");
    worldDoor(byTag("AirlockInnerDoor_103PER"),true); settle();
    opened("AirlockInnerDoor_103PER");
    worldDoor(byTag("AirlockOuterDoor_103PER"),true); settle();
    opened("AirlockOuterDoor_103PER");
    assert(!(worldGet(byTag("AirlockInnerDoor_103PER"))->flags & WF_OPEN));
    useTag("AirlockOuterDoor_103PER"); arrive("104per");
    assert(world.restricted && !worldFrozen());
    stepAt("SionArrives"); first(4);
    expectStage("RecoverEbonHawk",23);
    arrive("104per");
    // Vanilla plays harbcs here; the restored cut visits 154HAR and returns.
    assert(!conversation && !strcasecmp(world.previous,restored ? "154har" : "103per"));
    assert(worldNumber("101PER_Sion_Arrives"));
    assert(world.restricted && !worldFrozen());
    stepAt("To_105PER"); arrive("105per");
}

static void dormitory(Route route) {
    useTag("ShiftConsole"); chooseText("Slice the system"); chooseText("End dormitory");
    chooseText("Return to main"); chooseText("camera controls"); chooseText("Dormitory West");
    chooseText("Shut down the dormitory"); chooseText("Log out");
    assert(worldNumber("105PER_Dorm_Door") && worldNumber("105PER_Poison_Gas"));
    useTag("TurboConsole");
    if (route==RECORDINGS) {
        chooseText("Open turbolift"); expectStage("TurboliftLockdown",10);
    } else {
        chooseText("camera logs"); expectStage("TurboliftLockdown",15);
    }
    chooseText("Log out");
    useTag("MinCon"); chooseText("Check the transmission");
    expectStage("TurboliftLockdown",route!=RECORDINGS && restored ? 25 : 20);
    chooseText("Log out");
    if (route!=RECORDINGS && !restored) {
        useTag("TurboConsole"); chooseText("camera logs"); expectStage("TurboliftLockdown",25); chooseText("Log out");
    }
    loot("DatapadMineAdm"); expectStage("RecoverEbonHawk",25);
    useTag("MinCon"); chooseText("administrator hololog"); chooseText("Emergency Status");
    expectStage("RecoverEbonHawk",30);
    expectStage("TurboliftLockdown",30);
    chooseText("Return to main"); chooseText("Check the transmission");
    expectStage("TurboliftLockdown",40);
    if (route==SABOTAGE) {
        chooseText("Log out"); useTag("TurboConsole"); chooseText("camera logs");
        expectStage("TurboliftLockdown",45);
        chooseText("Destroy the console"); expectStage("TurboliftLockdown",98);
    } else {
        chooseText("Intelligence"); expectStage("TurboliftLockdown",50);
        chooseText("Log out"); useTag("TurboConsole");
        if (route==RECORDINGS) {
            chooseText("Open turbolift"); chooseText("Enter 3-17-13-5-7");
            expectStage("TurboliftLockdown",60);
            chooseText("Return to main"); chooseText("camera logs"); expectStage("TurboliftLockdown",65);
            chooseText("Open turbolift"); chooseText("Enter code in reverse");
        } else {
            chooseText("camera logs"); expectStage("TurboliftLockdown",restored ? 55 : 65);
            chooseText("Open turbolift"); chooseText("Enter code manually");
            const int reversed[]={7,5,13,17,3};
            for (unsigned j=0;j<COUNT(reversed);++j) choose(reversed[j]-1);
        }
        expectStage("TurboliftLockdown",99); chooseText("Log out");
    }
    opened("Door_To_101PER"); useTag("Door_To_101PER"); arrive("101per");
}

void recoverPart(const char *tag) {
    // Kodin carries a second processor. Only loot a defeated droid or
    // the remains bag created by the area heartbeat after its death.
    for (unsigned n=0;;++n) {
        uint32_t item=worldFind(tag,n,W_ITEM);
        assert(worldGet(item));
        uint32_t owner=world.objects[item].owner;
        WorldObject *source=worldGet(owner);
        if (!source || (!(source->flags&WF_DEAD) && strcasecmp(source->ref,"plc_bag01"))) continue;
        assert(!world.objects[item].combat.noDrop);
        if ((source->flags&WF_DEAD) && !(source->flags&(WF_USABLE|WF_SELECT_DEAD))) {
            for (int j=0;j<130 && world.objects[item].owner==owner;++j) waitFrames(1);
            owner=world.objects[item].owner;
            source=worldGet(owner);
            assert(source && !strcasecmp(source->ref,"plc_bag01"));
        }
        world.objects[worldPC()].pos=source->pos;
        useObject(owner);
        assert(interaction.kind==REQ_CONTAINER && interaction.actor==owner);
        assert(membersTransfer(item,worldPC()));
        worldEvent(owner,WE_CLOSE,worldPC()); settle();
        assert(world.objects[item].owner==worldPC());
        return;
    }
}

static void showdown(Route route) {
    stepAt("Kreia_Spawn2"); waitFrames(100);
    useTag("Kreia"); chooseText("Then let's go"); chooseText("Kreia has joined");
    assert(membersInParty(byTag("Kreia")));
    stepAt("sithspawn"); stepAt("HK50_Spawn");
    first(3); // Regroup with Atton, then ask what the droid wants.
    assert(membersInParty(byTag("Atton")));
    if (route==RECORDINGS) chooseText("mimicked the maintenance officer");
    if (route==IMITATION) chooseText("killed all the miners");
    chooseText("Enough of this");
    expectStage("MedBayMur",route==RECORDINGS ? 99 : route==IMITATION ? 95 : 90);
    assert(!conversation && (worldGet(byTag("151HARDoor"))->flags & WF_LOCKED));
    uint32_t hk=byTag("HK50");
    worldAttack(worldPC(),hk);
    assert(effectsDamage(worldPC(),hk,12,FX_ION,0)>0);
    waitFrames(180);
    assert(worldGet(hk)->flags & WF_DEAD);
    if (route==RECORDINGS) recoverPart("hkpart04");
    opened("151HARDoor"); useTag("151HARDoor"); waitFrames(120); arrive("151har");
}

static void harbinger(Route route) {
    expectStage("OrbitalDriftCharts",10);
    first(5); // Propose crossing the fuel line, then plan the visit to the bridge.
    useTag("NavcomI"); chooseText("Slice the navicomputer"); chooseText("Download the orbital drift charts");
    expectStage("OrbitalDriftCharts",99); assert(worldNumber("151HAR_Asteroid_Chart"));
    chooseText("Check Harbinger logs"); chooseText("Emergency Broadcast");
    expectStage("RecentHistory",43); chooseText("Log out");
    useTag("BrfRoomCon"); chooseText("Check briefing logs"); chooseText("Priority Override");
    expectStage("RecentHistory",45); chooseText("Log out");
    useTag("To_152HAR"); waitFrames(100); arrive("152har");
    stepAt("PlayerRoom"); first(2);
    loot("MedPCDatapad"); useTag("MedCon");
    if (route==RECORDINGS) {
        // Sion's escape takes over the camera, then hands control back to
        // the medical console. The actors mustn't survive into free play.
        chooseText("Check camera recordings");
        assert(conversation && !strcasecmp(game.dialogue,"medcon"));
        assert(!worldGet(worldFind("DarthSion",0,W_CREATURE)));
        assert(!worldGet(worldFind("doc",0,W_CREATURE)));
    }
    chooseText("Check treatment request");
    expectStage("RecentHistory",50); chooseText("Log out");
    if (route==RECORDINGS) {
        useTag("DrdProt"); expectStage("RecentHistory",60);
    }
    useTag("Door_To_153HAR"); waitFrames(120); arrive("153har");
    first(4); // Atton's premonition.
    stepAt("Sion_Spawn");
    assert(!conversation && world.partySize==2 && membersInParty(byTag("Atton")));
    useTag("MainCon"); chooseText("Slice"); chooseText("Open maintenance doors"); chooseText("Log out");
    useTag("EngCom"); chooseText("Activate Engine Maintenance"); chooseText("Log out");
    stepAt("AttonFuelBanter"); first(2);
    assert(!conversation && worldNumber("152HAR_Engine_Door") && worldNumber("152HAR_Atton_Fuel"));
    stepAt("TO_103PER"); waitFrames(120); arrive("103per");
    stepAt("103pipeenter"); expectStage("RescueT3",99);
    first(6); chooseText("T3 has joined");
    assert(membersInParty(W_NPC+8) && world.partySize==3);
    loot("Hangar25Control");
    useTag("DOOR_103PER2"); waitFrames(80); arrive("106per");
    useTag("HangarTer"); chooseText("emergency control"); chooseText("Check status");
    chooseText("door to Hangar 25"); chooseText("Replace hangar control"); chooseText("Log out");
    opened("TrafficEastDoor"); assert(worldNumber("106PER_Hangar_Door"));
    useTag("DecCon"); chooseText("Destroy the console"); opened("106DeconDoor");
    stepAt("TO_107PERm"); chooseText("Enter the Ebon Hawk"); arrive("107per");
}

static void security(void) {
    uint32_t door=byTag("SealedDoor");
    worldUse(door);
    for (int i=0;i<20 && !conversation;i++) waitFrames(1);
    assert(conversation && !strcasecmp(game.dialogue,"sealdoor"));
    assert(strstr(talk_current(conversation)->text,"will not open"));
    settle();
    assert(!conversation && (world.objects[door].flags&WF_LOCKED));
    if (!restored) return;
    useTag("sec_system");
    // The two dormitory cameras are not in numerical order.
    static const unsigned cameras[]={1,2,3,4,5,6,7,8,9,11,10};
    for (unsigned i=0;i<COUNT(cameras);++i) {
        assert(conversation && !strcasecmp(game.dialogue,"secsys") && talk_count(conversation)==12);
        assert(directorAdvance(0,false,i)==TALK_PLAYING);
        if (talk_current(conversation)->reply) directorAdvance(50,true,-1);
        const TalkNode *n=talk_current(conversation);
        assert(n && !n->reply && n->camera_id==(int)cameras[i]);
        const CinemaFrame *frame=cinemaTick(.05f);
        unsigned j=0;
        while (j<world.cameraCount && world.cameras[j].id!=cameras[i]) ++j;
        assert(frame->active && j<world.cameraCount && worldDistance(frame->pos,world.cameras[j].pos)<.01f);
        settle();
    }
    chooseText("Log out");
    assert(!conversation && !cinemaTick(.05f)->active);
}

static void defendShip(bool boarders) {
    uint32_t size;
    FILE *f=fixture(".turret",&size);
    assert(turretOpen(f,size,world.module,directorTurret));
    fclose(f);
    // Cover the shared approach. Stopping before the last wave lets Sith aboard.
    for (int j=0;j<90*60 && turretActive();++j) {
        float x=remainderf(-1.54f-gunner.yaw,6.28318530718f),y=-.015f-gunner.pitch;
        turretStep(1/60.f,clamp(x*18/gunner.map.speed,-1,1),clamp(y*18/gunner.map.speed,-1,1),!boarders || j<47*60,true);
    }
    assert(!turretActive() && worldNumber("107PER_MG_FINISHED"));
    turretClose(); settle();
    int aboard=worldNumber("107PER_MG_EBON");
    assert(aboard+worldNumber("107PER_MG_DEAD")==25 && (aboard>0)==boarders);
    if (boarders) {
        chooseText("repel the boarders"); waitFrames(80); arrive("005ebo");
        security();
        int fought=0;
        for (uint32_t j=W_FIRST;j<world.count;++j) {
            WorldObject *o=worldGet(j);
            if (!o || strcasecmp(o->tag,"sith_boarder")) continue;
            worldAttack(worldPC(),j);
            assert(effectsDamage(worldPC(),j,12,FX_ENERGY,0)>0 && (o->flags & WF_DEAD));
            ++fought;
        }
        assert(fought==aboard);
        waitFrames(180); settle(); arrive("107per");
        assert(!worldNumber("107PER_MG_EBON") && worldNumber("107PER_MG_DEAD")==25);
    }
    chooseText("Your hand"); waitFrames(120); arrive("003ebo");
}

static void escape(Route route) {
    defendShip(route==SABOTAGE);
    chooseText("Fire on the asteroids");
    chooseText(route==RECORDINGS ? "might still be alive" : "don't have any choice");
    first(7); // Kreia and T3 explain the rescue from the Harbinger.
    first(5); // Fate of the remaining Jedi.
    first(4); // Ask how to stop the Sith and what the price will be.
    expectStage("RecoverEbonHawk",99);
    expectStage("RecentHistory",route==RECORDINGS ? 99 : 90);
    first(5); // Atton's private warning about Kreia's injury.
    assert(!conversation && !worldNumber("003_cutscene_mode"));
    assert(worldNumber("106PER_Peragus_End")== (route!=RECORDINGS));
    assert(worldNumber("003EBO_Atton_Talk")==3 && worldNumber("CUT_SECOND_ATTON"));
    arrive("003ebo");
}

static void citadel(Route route) {
    // Restore on the ship, not at an isolated Telos starting checkpoint.
    // The party, history and fate of Peragus must reach Grenn intact.
    FILE *save=tmpfile();
    assert(save && worldSave(save)); rewind(save);
    assert(worldRestore(save)); fclose(save);
    const unsigned survivors=(1u<<0)|(1u<<6)|(1u<<8); // Atton, Kreia, T3
    assert((world.available & survivors)==survivors && membersFeat(W_EXILE,205));
    setTelosCourse(route!=SABOTAGE);
    // Launch from the map Atton opens. Also test cancelling and reopening.
    assert(interaction.kind==REQ_PLANETS && worldSelectable(10));
    if (route==SABOTAGE) {
        useTag("Galaxymap");
        assert(interaction.kind==REQ_PLANETS && worldSelectable(10));
    }
    assert(!worldSelectable(1) && !worldSelectable(3) && !worldSelectable(6));
    directorPlanet(10); waitFrames(180); settle();
    arrive("201tel");
    assert(conversation && !strcasecmp(game.dialogue,"201bay"));
    expectStage("ehind",10);
    first(3);
    arrive("202tel");
    expectStage("arrested",10);
    assert(worldNumber("106PER_Peragus_End")== (route!=RECORDINGS));
    assert(world.objects[W_EXILE].gender==(route==IMITATION));
    expectStage("RecoverEbonHawk",99);
    expectStage("GalacticHistory",90);
}

void peragusArrival(Route route) {
    prologue(route==IMITATION); settle(); chooseText("Skip the Prologue");
    continuePeragus(route);
}

void continuePeragus(Route route) {
    administration(route);
    emergencyHatch();
    fuelDepot(route);
    dormitory(route);
    showdown(route);
    harbinger(route);
    escape(route);
    citadel(route);
}
