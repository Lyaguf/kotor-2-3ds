#include "matches.h"
#include "../src/pazaak.c"

// Close the conversation, but stop the world clock at the minigame request.
Request matchRequest(int reply) {
    TalkState state=directorAdvance(0,false,reply);
    for (int i=0;i<600 && state!=TALK_DONE;i++) {
        assert(state!=TALK_ERROR && state!=TALK_ABORTED && state!=TALK_CHOICES);
        worldTick(.05f); cinemaTick(.05f); state=directorAdvance(50,true,-1);
    }
    assert(state==TALK_DONE); directorClose();
    for (int i=0;i<120;i++) {
        worldTick(.05f); cinemaTick(.05f);
        Request req;
        while (worldPoll(&req)) if (req.kind==REQ_PAZAAK) return req;
    }
    fprintf(stderr,"%s: missing Pazaak request\n",world.module); abort();
}

// Use only the visible side hand and scores. Spend a card to make 20,
// otherwise stand on 17 or better unless the opponent has already beaten it.
static uint32_t move(void) {
    const Field *us=&g.field[HUMAN],*them=&g.field[CPU];
    if (g.turn==CPU || automatic(us)) return 0;
    if (!g.played) for (int i=0;i<HAND;i++) {
        int id=g.hand[HUMAN][i];
        if (id && effect(us,id,g.mode[i],NULL)==LIMIT)
            return g.cursor==i ? KEY_A : KEY_DRIGHT;
    }
    return us->total>=17 && (!them->standing || us->total>=them->total) ? KEY_L : KEY_R;
}

static PazaakResult board(void) {
    PazaakResult out={0};
    if (g.phase==BET) {
        assert(!pazaakInput(KEY_L,0,0,0,&out) && g.wager==1);
        assert(!pazaakInput(KEY_R,0,0,0,&out) && g.wager==g.maximum);
        assert(!pazaakInput(KEY_A,0,0,0,&out));
    }
    assert(g.phase==BUILD && g.lesson==g.tutorial);
    if (g.tutorial) assert(!pazaakInput(KEY_A,0,0,0,&out));
    assert(!pazaakInput(KEY_START,0,0,0,&out) && g.prompt==DEAL);
    assert(!pazaakInput(KEY_A,0,0,0,&out) && g.phase==TURN);
    if (g.tutorial) for (int page=2;page<=(NAME-LESSON)/2;page++) {
        assert(g.lesson==page);
        assert(!pazaakInput(KEY_A,0,0,0,&out));
    }
    assert(!g.lesson);
    int cards=0;
    for (int i=0;i<512 && g.phase!=MATCH_OVER;i++) {
        assert(g.phase==TURN || g.phase==SET_OVER);
        uint32_t button=g.phase==SET_OVER ? KEY_A : move();
        bool play=g.phase==TURN && button==KEY_A;
        assert(!pazaakInput(button,0,0,1,&out));
        if (play) { assert(g.played && !g.hand[HUMAN][g.cursor]); ++cards; }
    }
    assert(g.phase==MATCH_OVER && cards && g.won[g.winner]==MATCH);
    assert(pazaakInput(KEY_A,0,0,0,&out) && !out.forfeited);
    assert(out.result==(g.winner==HUMAN));
    return out;
}

void playMatch(const Request *req,uint32_t seed,bool win) {
    if (!art) {
        uint32_t size;
        FILE *f=fixture(".cards",&size);
        assert(pazaakLoad(f,size));
        fclose(f);
        assert(!atexit(pazaakFree));
    }
    PazaakDeck deck={0};
    memcpy(deck.chosen,game.chosen,sizeof(deck.chosen));
    for (uint32_t i=W_FIRST;i<world.count;i++) {
        WorldObject *it=worldGet(i);
        if (it && it->type==W_ITEM && membersInParty(it->owner)) pazaakAdd(&deck,it->ref,it->stack);
    }
    WorldObject *opponent=worldGet(req->target);
    int credits=world.credits;
    assert(pazaakStart(req->a,req->b,req->c,credits,&deck,opponent ? opponent->name : NULL,seed));
    PazaakResult result=board();
    printf("Pazaak %s deck %d seed %u: %d-%d, wager %d\n",g.opponent,req->a,(unsigned)seed,
           g.won[HUMAN],g.won[CPU],result.wager);
    int wager=req->c ? 0 : req->b<credits ? req->b : credits;
    assert(result.result==win && result.wager==wager && result.creditDelta==(win ? wager : -wager));
    directorPazaak(req,&result);
    assert(world.pazaak==win && !memcmp(game.chosen,result.chosen,sizeof(game.chosen)));
    settle();
}
