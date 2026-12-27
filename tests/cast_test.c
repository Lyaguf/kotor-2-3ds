#undef NDEBUG
#include <assert.h>
#include "../src/cast.c"

World world;
static WorldObject object[W_FIRST+5];

static Rig model(Playback *p) {
    uint32_t suit=p->stunt ? p->stunt : p->suit;
    assert(suit && suit<=bank.h.suits);
    Rig rig;
    assert(meshRig(bank.suits[suit-1].piece[0].mesh,&rig));
    return rig;
}

static void matchVertices(FILE *file, const Rig *r) {
    uint32_t count;
    assert(fread(&count,4,1,file) && count==r->mesh->vertices);
    for (unsigned i=0; i<count; ++i) {
        float expected[3], xyz[3];
        assert(fread(expected,sizeof(expected),1,file));
        skinPoint(r->skin+i,xyz);
        for (int j=0; j<3; ++j) {
            if (!(fabsf(xyz[j]-expected[j])<.003f)) {
                fprintf(stderr,"Vertex %u axis %d: GPU stream %.6g, PC %.6g\n",i,j,xyz[j],expected[j]);
                abort();
            }
        }
    }
}

static void walking(FILE *file) {
    WorldObject *o=object+W_EXILE;
    *o=(WorldObject){.type=W_CREATURE,.appearance=136};
    Playback *p=state(W_EXILE,o);
    Rig body=model(p), head;
    const Suit *s=bank.suits+p->suit-1;
    assert(s->piece[1].mesh && meshRig(s->piece[1].mesh,&head));
    world.clock+=.5f;
    o->pos.y=1.49f*5/12;
    advance(p,o);
    Sample anim=sample(&body,p,o,W_EXILE);
    assert(anim.clip && anim.clip->action==WALK && tracks(&body,&head,anim.clip));
    pose(&body,anim,NULL,NULL);
    matchVertices(file,&body);
    Matrix hook=bank.pose[body.mesh->hook[0]];
    pose(&head,anim,&hook,NULL);
    matchVertices(file,&head);
    world.clock+=.1f;
    o->pos.y+=.5f;
    advance(p,o);
    assert(sample(&body,p,o,W_EXILE).clip->action==RUN);
    world.clock+=.1f;
    advance(p,o);
    world.inDialog=true;
    world.speaker=W_EXILE;
    assert(sample(&body,p,o,W_EXILE).clip->action==5);
    castAnimate(W_EXILE,10407,2,.75f);
    world.clock+=.15f;
    anim=sample(&body,p,o,W_EXILE);
    assert(anim.clip->action==10407 && fabsf(anim.time-.3f)<.0001f);
    world.clock+=1;
    assert(sample(&body,p,o,W_EXILE).clip->action==5);
    world.inDialog=false;
    castAnimate(W_EXILE,1412,1,1);
    assert(sample(&body,p,o,W_EXILE).clip->action==1412);
    castStunt(W_EXILE,"P_KREIASTUNT");
    assert(p->stunt);
    Rig stunt=model(p);
    castAnimate(W_EXILE,1201,1,0);
    assert(sample(&stunt,p,o,W_EXILE).clip->action==1201);
    castStunt(W_EXILE,NULL);
    assert(!p->stunt);
    WorldObject saber={.ref="g_w_lghtsbr05",.type=W_ITEM,.baseItem=8};
    WorldObject armor={.ref="a_heavy_01",.type=W_ITEM,.baseItem=42};
    Suit equipped=dress(p,&armor,&saber,NULL);
    assert(equipped.piece[0].mesh!=s->piece[0].mesh && equipped.piece[2].mesh && p->style==2);
    castAnimate(W_EXILE,CAST_SWING,1,0);
    assert(sample(&body,p,o,W_EXILE).clip->action==620);
    equipped=dress(p,NULL,NULL,NULL);
    assert(!equipped.piece[2].mesh && equipped.piece[0].mesh==s->piece[0].mesh);
    castAnimate(W_EXILE,-1,1,0);
    o->flags|=WF_DEAD;
    advance(p,o);
    assert(sample(&body,p,o,W_EXILE).clip->action==DIE);
    world.clock+=10;
    assert(sample(&body,p,o,W_EXILE).clip->action==26);
    o->flags=0;
}

static void opening(uint32_t type, uint32_t appearance, int animation) {
    WorldObject *o=object+W_FIRST;
    *o=(WorldObject){.type=type,.appearance=appearance,.animation=animation};
    Playback *p=state(W_FIRST,o);
    Rig r=model(p);
    Sample closed=sample(&r,p,o,W_FIRST);
    assert(closed.clip && closed.clip->action==CLOSED && tracks(&r,NULL,closed.clip));
    pose(&r,closed,NULL,NULL);
    float (*rest)[3]=malloc(r.mesh->vertices*sizeof(*rest));
    assert(rest);
    for (uint32_t i=0; i<r.mesh->vertices; ++i) skinPoint(r.skin+i,rest[i]);
    o->flags|=WF_OPEN;
    assert(castDoorOpening(W_FIRST)==(type==W_DOOR));
    advance(p,o);
    Sample opening=sample(&r,p,o,W_FIRST);
    assert(opening.clip && opening.clip->action==202 && opening.time==0);
    world.clock+=opening.clip->seconds*.5f;
    assert(castDoorOpening(W_FIRST)==(type==W_DOOR));
    world.clock+=10;
    assert(!castDoorOpening(W_FIRST));
    Sample opened=sample(&r,p,o,W_FIRST);
    assert(opened.clip && opened.clip->action==OPENED && tracks(&r,NULL,opened.clip));
    pose(&r,opened,NULL,NULL);
    float movement=0;
    for (uint32_t i=0; i<r.mesh->vertices; ++i) {
        float pos[3];
        skinPoint(r.skin+i,pos);
        for (int j=0; j<3; ++j) movement=fmaxf(movement,fabsf(pos[j]-rest[i][j]));
    }
    assert(movement>.1f);
    free(rest);
    o->flags=0;
    advance(p,o);
    assert(sample(&r,p,o,W_FIRST).clip->action==203);
    if (type==W_PLACEABLE) {
        o->flags=WF_DEAD|WF_INVENTORY;
        advance(p,o);
        assert(sample(&r,p,o,W_FIRST).clip==opened.clip);
    } else {
        o->flags=WF_DEAD|WF_OPEN;
        advance(p,o);
        assert(sample(&r,p,o,W_FIRST).clip==opening.clip);
        world.clock+=10;
        assert(sample(&r,p,o,W_FIRST).clip==opened.clip);
    }
}

static float headHeight(const Rig *body,Sample s) {
    assert(s.clip && tracks(body,NULL,s.clip));
    pose(body,s,NULL,NULL);
    assert(body->mesh->hook[0]<body->mesh->bones);
    return bank.pose[body->mesh->hook[0]].m[2][3];
}

static void channel(unsigned appearance) {
    WorldObject *o=object+W_EXILE;
    *o=(WorldObject){.type=W_CREATURE,.appearance=appearance};
    Playback *p=state(W_EXILE,o);
    Rig body=model(p);
    world.combat=true;
    castAnimate(W_EXILE,121,1,1.33f);
    float start=world.clock;
    unsigned head=body.mesh->hook[0],left=body.mesh->hook[2];
    assert(head<body.mesh->bones && left<body.mesh->bones);
    for (int frame=0;frame<80;frame++) {
        world.clock=start+frame/60.f;
        if (frame==27) castAnimate(W_EXILE,CAST_DODGE,1,0);
        if (frame==42) castAnimate(W_EXILE,CAST_HIT,1,0);
        Sample s=sample(&body,p,o,W_EXILE);
        assert(s.clip && s.clip->action==121);
        assert(bodyPose(&body,NULL,&s,p,W_EXILE));
        // At both old loop seams the hand must remain forward, with the
        // head at fighting height even when the caster is attacked.
        if (frame>=21 && frame<=65) {
            assert(bank.pose[left].m[1][3]>.55f);
            assert(bank.pose[head].m[2][3]>1.20f);
        }
    }
    world.clock=start+1.34f;
    assert(sample(&body,p,o,W_EXILE).clip->action==19);
    castAnimate(W_EXILE,121,1,1.33f);
    castAnimate(W_EXILE,23,1,1);
    assert(sample(&body,p,o,W_EXILE).clip->action==23);
    castAnimate(W_EXILE,-1,1,0);
    world.combat=false;
}

static void staged(unsigned appearance) {
    WorldObject *pc=object+W_EXILE, *anchor=object+W_FIRST+1, *patient=object+W_FIRST+2;
    *pc=(WorldObject){.type=W_CREATURE,.appearance=appearance,.flags=WF_HIDDEN};
    *anchor=(WorldObject){.ref="invisiblelocatio",.type=W_PLACEABLE,.pos={44.058f,37.622f,2.408f,89.291f}};
    *patient=(WorldObject){.ref="c_medbaypc",.type=W_CREATURE,.appearance=appearance,.pos=anchor->pos};
    // a_bet3m4 creates MEDBAY_PC, copies appearance and orders DEAD_PRONE.
    assert(!placement(W_EXILE,NULL,0));
    uint32_t id=W_FIRST+2;
    assert(placement(id,NULL,0)==&patient->pos && !placement(id,&id,1));
    castAnimate(id,30,1,-1);
    Playback *p=state(id,patient);
    Rig body=model(p);
    world.clock+=55;
    advance(p,patient);
    assert(headHeight(&body,sample(&body,p,patient,id))<.4f);
    // Reloading retains only the WorldObject, not castAnimate's playback.
    patient->animation=30;
    *p=(Playback){0};
    p=state(id,patient);
    world.inDialog=true; world.speaker=id;
    assert(headHeight(&body,sample(&body,p,patient,id))<.4f);
    world.inDialog=false;
    patient->flags=WF_DESTROYED;
    assert(!placement(id,NULL,0));

    strcpy(world.module,"101per");
    pc->flags=0;
    world.inDialog=true;
    world.listener=W_EXILE;
    p=state(W_EXILE,pc);
    body=model(p);
    castAnimate(W_EXILE,1409,1,0);
    world.clock+=3;
    Sample s=sample(&body,p,pc,W_EXILE);
    assert(s.clip->action==1409 && s.time>1);
    castAnimate(W_EXILE,1409,1,0);
    assert(sample(&body,p,pc,W_EXILE).time==s.time);
    castAnimate(W_EXILE,1011,1,0);
    assert(castPlaying(W_EXILE,1011));
    world.clock+=4;
    s=sample(&body,p,pc,W_EXILE);
    assert(!castPlaying(W_EXILE,1011) && s.clip->action==1011 && s.time==s.clip->seconds);
    assert(headHeight(&body,s)<.9f);
    pc->pos=(WorldPos){-1.288f,19.926f,9.025f,-125.86f};
    castAnimate(W_EXILE,1412,1,0);
    world.clock+=3;
    advance(p,pc);
    s=sample(&body,p,pc,W_EXILE);
    assert(!castPlaying(W_EXILE,1412) && !worldTake(s.clip) && headHeight(&body,s)<.5f);
    castAnimate(W_EXILE,1013,1,0);
    assert(headHeight(&body,sample(&body,p,pc,W_EXILE))<.5f);
    world.clock+=8;
    assert(headHeight(&body,sample(&body,p,pc,W_EXILE))>1.3f);
    // 003EBO attpazzak: the seated loop must also survive the choice list.
    castAnimate(W_EXILE,10424,1,0);
    world.clock+=10;
    assert(headHeight(&body,sample(&body,p,pc,W_EXILE))<1.3f);
    castAnimate(W_EXILE,-1,1,0);
    assert(headHeight(&body,sample(&body,p,pc,W_EXILE))>1.3f);
    world.inDialog=false;
    strcpy(world.module,"001ebo");
}

static void stunts(void) {
    strcpy(world.module,"152har");
    world.inDialog=true;
    WorldObject *o=object+W_FIRST;
    *o=(WorldObject){.type=W_CREATURE,.pos={24.18f,-27.19f,.31f,35}};
    castStunt(W_FIRST,"n_darthsion02");
    Playback *p=state(W_FIRST,o);
    Rig body=model(p);
    castAnimate(W_FIRST,1600,1,0);
    world.clock+=4;
    castAnimate(W_FIRST,1600,1,0);
    Sample s=sample(&body,p,o,W_FIRST);
    assert(worldTake(s.clip) && fabsf(s.time-4)<.001f);
    world.clock+=8;
    assert(!castPlaying(W_FIRST,1600));
    castAnimate(W_FIRST,1201,1,0);
    assert(castPlaying(W_FIRST,1201));
    s=sample(&body,p,o,W_FIRST);
    assert(worldTake(s.clip) && tracks(&body,NULL,s.clip));
    pose(&body,s,NULL,NULL);
    float start[3],end[3];
    skinPoint(body.skin,start);
    assert(fabsf(start[0]-24.54f)<2 && fabsf(start[1]+27.32f)<2);
    world.clock+=12;
    s=sample(&body,p,o,W_FIRST);
    assert(!castPlaying(W_FIRST,1201) && worldTake(s.clip));
    pose(&body,s,NULL,NULL);
    skinPoint(body.skin,end);
    assert(hypotf(end[0]-start[0],end[1]-start[1])>1);
    castStunt(W_FIRST,NULL);
    world.inDialog=false;
    strcpy(world.module,"001ebo");
}

static void droids(void) {
    WorldObject *o=object+W_FIRST;
    *o=(WorldObject){.ref="p_hk048",.type=W_CREATURE,.appearance=538,.pos={2,0,0,0}};
    Playback *p=state(W_FIRST,o);
    uint32_t hk50=p->suit;
    Rig droid=model(p);
    assert(droid.mesh->vertices && findClip(&droid,0));
    o->appearance=539;
    p=state(W_FIRST,o);
    assert(hk50!=p->suit);
    Piece a=bank.suits[hk50-1].piece[0], b=bank.suits[p->suit-1].piece[0];
    assert(a.mesh==b.mesh && a.texture && b.texture && a.texture!=b.texture);
    castShot(W_EXILE,W_FIRST,.4f,0xff88aaff);
    assert(bank.nextShot==1 && bank.shots[0].end.x==2 && bank.shots[0].end.z>.25f);
    o->flags=WF_HIDDEN;
    castShot(W_EXILE,W_FIRST,.4f,0xff88aaff);
    assert(bank.nextShot==1);
    o->flags=WF_DESTROYED;
    castShot(W_EXILE,W_FIRST,.4f,0xff88aaff);
    assert(bank.nextShot==1);
    strcpy(world.module,"101per");
    assert(!state(W_EXILE,object+W_EXILE)->stunt && bank.shots[0].seconds==0);
}

static void forceCage(void) {
    WorldObject *o=object+W_FIRST;
    *o=(WorldObject){.type=W_PLACEABLE,.appearance=173};
    Rig rig=model(state(W_FIRST,o));
    for (int open=0;open<=1;open++) {
        const Clip *clip=findClip(&rig,open ? OPENED : CLOSED);
        assert(clip && tracks(&rig,NULL,clip));
        pose(&rig,(Sample){clip,0},NULL,NULL);
        int frame=0,glow=0,field=0;
        for (unsigned i=0;i<rig.mesh->parts;i++) {
            const Part *p=rig.parts+i;
            float a=bank.alpha[p->node];
            if (!additivePart(o,p,p->texture)) {
                assert(a==1.f);
                ++frame;
            } else if (rig.bones[p->node].alpha<1) {
                ++field;
                assert(fabsf(a-(open ? 0.f : .35f))<.01f);
            } else {
                ++glow;
                assert(a==(open ? 0.f : 1.f));
            }
        }
        assert(frame && field==4 && glow==4);
    }
}
static void forceField(unsigned appearance) {
    WorldObject *o=object+W_FIRST;
    *o=(WorldObject){.type=W_DOOR,.appearance=appearance};
    Rig rig=model(state(W_FIRST,o));
    for (unsigned i=0;i<rig.mesh->parts;i++) {
        const Part *part=rig.parts+i;
        uint16_t image=part->texture;
        assert(image && additivePart(o,part,image));
        ImageEntry *t=bank.images+image-1;
        unsigned frames=t->additive;
        assert(frames==4 || frames==16);
        float fps=frames==4 ? 16 : 12;
        assert(fieldFrame(image,1.1f/fps)==image+1);
        assert(fieldFrame(image,(frames+.1f)/fps)==image);
        assert(t->offset!=t[1].offset);
        t->additive=0; // Installed bank without TXI or additional frames.
        assert(additivePart(o,part,image) && fieldFrame(image,.5f)==image);
        WorldObject door={.type=W_DOOR,.appearance=64};
        assert(!additivePart(&door,part,image));
        t->additive=frames;
    }
}
static void residency(void) {
    for (uint32_t i=1; i<=bank.h.meshes; ++i) {
        ++bank.frame;
        Rig r;
        if (!meshRig(i,&r)) {
            fprintf(stderr,"Rejected mesh %u\n",i);
            abort();
        }
        for (uint32_t k=0; k<r.mesh->clips; ++k) assert(tracks(&r,NULL,r.clips+k));
        assert(bank.meshBytes<=MESH_LIMIT && bank.takeBytes<=TAKE_LIMIT);
    }
    ++bank.frame;
    Rig first;
    assert(meshRig(1,&first));
    const Mesh *pinned=first.mesh;
    uint32_t count=0;
    for (uint32_t i=2; i<=bank.h.meshes; ++i) {
        Rig r;
        if (!meshRig(i,&r)) break;
        ++count;
    }
    assert(count && count<bank.h.meshes-1 && meshRig(1,&first) && first.mesh==pinned);
}

int main(int argc, char **argv) {
    assert(argc==3);
    FILE *f=fopen(argv[1],"rb"), *reference=fopen(argv[2],"rb");
    assert(f && reference && !fseek(f,0,SEEK_END));
    uint32_t bytes=(uint32_t)ftell(f)-10;
    assert(!fseek(f,7,SEEK_SET) && !castOpen(f,bytes-1));
    assert(!fseek(f,7,SEEK_SET) && castOpen(f,bytes));
    assert(ftell(f)==7+(long)bytes);
    world=(World){.objects=object,.count=W_FIRST+5,.module="001ebo",.leader=W_EXILE};
    walking(reference);
    channel(136); channel(91);
    opening(W_DOOR,71,0);
    opening(W_DOOR,77,0);
    opening(W_PLACEABLE,39,2);
    staged(136); staged(91); stunts();
    droids();
    forceCage();
    forceField(74); forceField(88);
    residency();
    printf("CAST: %u rigs, %u costumes, %u textures, %u bytes\n",bank.h.meshes,bank.h.suits,bank.h.images,bytes);
    castClose();
    assert(!fseek(f,7+bytes,SEEK_SET) && fgetc(f)=='e');
    fclose(f);
    fclose(reference);
    return 0;
}
