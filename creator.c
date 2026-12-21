#include "creator.h"
#include "creation.h"
#include "sheets.h"
#include "language.h"
#include "ui.h"
#include <string.h>

// Keep the draft separate from the running world. Backing out of New Game
// must not touch the loaded party, autosave, or campaign random stream.
enum Step { IDENTITY, ATTRIBUTES, SKILLS, FEAT, NAME, REVIEW };
enum { PAGE_ROWS=4, MAX_NAME=18, KEY_COLS=11 };
static const char *const jobs[]={"Jedi Guardian","Jedi Sentinel","Jedi Consular"};
static const char *const traits[]={"Strength","Dexterity","Constitution","Intelligence","Wisdom","Charisma"};
static const char *const skills[]={"Computer Use","Demolitions","Stealth","Awareness","Persuade","Repair","Security","Treat Injury"};
static const char *const starts[]={"Play prologue as T3-M4","Start on Peragus"};
static struct {
    enum Step step;
    int row,face,count,feats[384],descriptionPage;
    bool female,custom,hasBuild,upper,replace;
    int alphabet,key,letters;
    char name[MAX_NAME*2+1];
    Creation build;
    const char *notice;
} draft;

static void randomName(void) {
    static const char *const first[2][8]={
        {"Taren","Orin","Kell","Venn","Jarek","Calo","Arlen","Tor"},
        {"Vera","Nara","Tessa","Ryn","Eliya","Maren","Kirra","Ari"}
    };
    static const char *const last[]={"Sol","Kerr","Vara","Dane","Voss","Ren","Kest","Ral"};
    unsigned seed=(unsigned)(svcGetSystemTick()>>8);
    draft.letters=snprintf(draft.name,sizeof(draft.name),"%s %s",first[draft.female][seed%8],last[seed/8%8]);
    draft.replace=draft.upper=true;
}

void creatorOpen(void) {
    memset(&draft,0,sizeof(draft));
    draft.row=3;
    draft.alphabet=!strcmp(languageCode(),"ru");
    creationQuick(&draft.build,1);
    randomName();
}

bool creatorApply(void) {
    WorldObject *pc=worldGet(W_EXILE);
    if (!pc || !creationApply(&draft.build,pc)) return false;
    pc->gender=draft.female;
    pc->appearance=sheetsFaceAppearance(draft.female,draft.face);
    strcpy(pc->name,draft.name);
    return true;
}

static bool hit(int x,int y,int w,int h,touchPosition t) {
    return t.px>=x && t.px<x+w && t.py>=y && t.py<y+h;
}
static int moveRow(int row,u32 down,int count) {
    return (row+count+!!(down&KEY_DDOWN)-!!(down&KEY_DUP))%count;
}
static void openStep(enum Step step) {
    draft.step=step;
    draft.row=0;
    draft.descriptionPage=0;
    if (step==IDENTITY) draft.row=draft.custom ? 4 : 3;
    if (step==FEAT) {
        draft.count=creationFeats(&draft.build,draft.feats);
        for (int i=0;i<draft.count;++i) if (draft.feats[i]==draft.build.feat) draft.row=i;
    }
}
static void choosePath(bool custom) {
    if (!draft.hasBuild || draft.custom!=custom) {
        creationQuick(&draft.build,draft.build.job);
        if (custom) {
            for (int i=0;i<6;++i) draft.build.stats[i]=8;
            memset(draft.build.skills,0,sizeof(draft.build.skills));
        }
        draft.hasBuild=true;
    }
    draft.custom=custom;
    openStep(custom ? ATTRIBUTES : NAME);
}
static void identityInput(u32 down,touchPosition t) {
    int faces=sheetsFaceCount(draft.female);
    int job=draft.build.job;
    bool female=draft.female;
    int delta=!!(down&KEY_DRIGHT)-!!(down&KEY_DLEFT);
    draft.row=moveRow(draft.row,down,5);
    if (down&KEY_TOUCH) {
        if (hit(27,37,266,27,t)) female=t.px>=160;
        else if (hit(27,69,266,27,t)) job=(t.px-27)/90;
        else if (hit(27,101,266,27,t)) draft.face=(draft.face+faces+(t.px<160 ? -1 : 1))%faces;
        else if (hit(27,137,266,27,t)) choosePath(false);
        else if (hit(27,168,266,27,t)) choosePath(true);
    } else if (down&KEY_START) { choosePath(draft.row==4); return; }
    else if (draft.row>=3 && (down&KEY_A)) { choosePath(draft.row==4); return; }
    else {
        if (down&KEY_A) delta=1;
        if (draft.row==0 && delta) female=!female;
        if (draft.row==1) job=(job+3+delta)%3;
        int turn=(draft.row==2 ? delta : 0)+!!(down&KEY_R)-!!(down&KEY_L);
        draft.face=(draft.face+faces+turn)%faces;
    }
    if (female!=draft.female) {
        draft.female=female;
        draft.face=0;
        if (draft.replace) randomName();
    }
    if (job!=draft.build.job) {
        creationQuick(&draft.build,job);
        draft.hasBuild=false;
    }
}

static void allocationInput(u32 down,touchPosition t) {
    bool feat=draft.step==FEAT, skill=draft.step==SKILLS;
    int n=feat ? draft.count : skill ? 8 : 6;
    int row=moveRow(draft.row,down,n);
    int delta=!!(down&KEY_DRIGHT)-!!(down&KEY_DLEFT);
    bool proceed=down&(KEY_START|KEY_A);
    if (down&KEY_TOUCH) {
        if (hit(27,38,266,124,t)) {
            int tapped=(t.py-38)/31+draft.row/PAGE_ROWS*PAGE_ROWS;
            if (tapped>=n || (t.py-38)%31>=27) return;
            row=tapped;
            if (!feat) delta=t.px<68 ? -1 : t.px>=252;
        } else if (hit(27,163,50,27,t)) down|=KEY_L;
        else if (hit(243,163,50,27,t)) down|=KEY_R;
        else if (hit(80,163,160,27,t) && feat) down|=KEY_Y;
        else if (hit(100,195,118,27,t)) down|=KEY_X;
        else if (hit(221,195,72,27,t)) proceed=true;
    }
    if ((down&(KEY_L|KEY_R)) || (feat && delta)) {
        int pages=(n+PAGE_ROWS-1)/PAGE_ROWS;
        int step=(down&KEY_L) || delta<0 ? -1 : 1;
        row=(row/PAGE_ROWS+pages+step)%pages*PAGE_ROWS;
    }
    if (draft.row!=row) draft.descriptionPage=0;
    draft.row=row;
    Creation *c=&draft.build;
    if (down&KEY_X) {
        if (skill) creationRecommendSkills(c);
        else if (feat) {
            Creation preset;
            creationQuick(&preset,c->job);
            c->feat=preset.feat;
            openStep(FEAT);
        } else {
            creationQuick(c,c->job);
            memset(c->skills,0,sizeof(c->skills));
        }
        return;
    }
    if (feat) {
        if (down&KEY_Y) ++draft.descriptionPage;
        c->feat=draft.feats[row];
    } else if (delta && !creationChange(c,skill,row,delta)) {
        draft.notice="Check the point cost and rank limit.";
    }
    if (!proceed) return;
    if (draft.step==ATTRIBUTES && creationAttributes(c)) {
        draft.notice="Spend all 30 attribute points first.";
        return;
    }
    openStep(draft.step+1);
}

// One- and two-byte UTF-8 letters match the font bank. A suggested name is
// replaced by the first typed key, not appended to. Backspace edits it instead.
static void keyLabel(int i,char out[3]) {
    static const char *const keyboards[][2]={
        {"qwertyuiop-asdfghjkl.'zxcvbnm!?()","QWERTYUIOP-ASDFGHJKL.'ZXCVBNM!?()"},
        {"йцукенгшщзхфывапролджэячсмитьбюёъ","ЙЦУКЕНГШЩЗХФЫВАПРОЛДЖЭЯЧСМИТЬБЮЁЪ"},
        {"1234567890-+.,'!?#@%&*()[]{}:;=^~","1234567890-+.,'!?#@%&*()[]{}:;=^~"}
    };
    int bytes=draft.alphabet==1 ? 2 : 1;
    memcpy(out,keyboards[draft.alphabet][draft.upper]+i*bytes,bytes);
    out[bytes]=0;
}
static void typeKey(const char *text) {
    if (draft.replace) { draft.letters=0; draft.name[0]=0; draft.replace=false; }
    if (draft.letters==MAX_NAME) { draft.notice="Maximum 18 characters."; return; }
    bool space=*text==' ';
    if (space && (!draft.letters || draft.name[strlen(draft.name)-1]==' ')) return;
    strcat(draft.name,text);
    ++draft.letters;
    draft.upper=space;
}
static void nameInput(u32 down,touchPosition t) {
    int k=draft.key;
    int col=(k%KEY_COLS+KEY_COLS+!!(down&KEY_DRIGHT)-!!(down&KEY_DLEFT))%KEY_COLS;
    draft.key=moveRow(k/KEY_COLS,down,3)*KEY_COLS+col;
    if (down&KEY_TOUCH) {
        if (hit(17,42,286,90,t)) {
            draft.key=(t.py-42)/30*KEY_COLS+(t.px-17)/26;
            down|=KEY_A;
        } else if (hit(19,134,282,27,t)) {
            if (t.px<79) down|=KEY_L;
            else if (t.px<139) down|=KEY_R;
            else if (t.px<231) typeKey(" ");
            else down|=KEY_X;
        } else if (hit(27,165,266,27,t)) down|=KEY_Y;
        else if (hit(164,196,129,27,t)) down|=KEY_START;
    }
    if (down&KEY_START) {
        size_t bytes=strlen(draft.name);
        if (bytes && draft.name[bytes-1]==' ') { draft.name[--bytes]=0; --draft.letters; }
        if (!bytes) { draft.notice="Enter a name."; return; }
        openStep(REVIEW);
    } else if (down&KEY_Y) randomName();
    else if (down&KEY_X) {
        if (draft.letters) {
            char *p=draft.name+strlen(draft.name)-1;
            while (((unsigned char)*p&0xc0)==0x80) --p;
            *p=0; --draft.letters;
            draft.replace=false;
            draft.upper=p==draft.name || p[-1]==' ';
        }
    } else if (down&KEY_L) draft.upper=!draft.upper;
    else if (down&KEY_R) draft.alphabet=(draft.alphabet+1)%3;
    else if (down&KEY_SELECT) typeKey(" ");
    else if (down&KEY_A) { char text[3]; keyLabel(draft.key,text); typeKey(text); }
}

enum StartChoice creatorInput(u32 down,touchPosition t) {
    draft.notice=NULL;
    bool tapped=down&KEY_TOUCH;
    if ((down&KEY_B) || (tapped && hit(27,195,draft.step==NAME ? 129 : draft.step==IDENTITY || draft.step==REVIEW ? 266 : 70,28,t))) {
        if (draft.step==IDENTITY) return TITLE_BACK;
        openStep(draft.step==NAME && !draft.custom ? IDENTITY : draft.step-1);
    } else if (draft.step==IDENTITY) identityInput(down,t);
    else if (draft.step==NAME) nameInput(down,t);
    else if (draft.step==REVIEW) {
        draft.row=moveRow(draft.row,down,2);
        if (tapped && hit(27,122,266,27,t)) return TITLE_DROID;
        if (tapped && hit(27,155,266,27,t)) return TITLE_EXILE;
        if (down&(KEY_A|KEY_START)) return draft.row ? TITLE_EXILE : TITLE_DROID;
    } else allocationInput(down,t);
    return TITLE_STAY;
}

static void summary(void) {
    const Creation *c=&draft.build;
    uiRect(17,43,100,100,0x23ed);
    sheetsDrawFace(19,45,draft.female,draft.face);
    uiLiteral(130,44,250,draft.name,GOLD);
    uiLabel(130,64,250,jobs[c->job],MINT);
    for (int i=0;i<6;++i) {
        int x=130+i/3*131,y=88+i%3*19;
        char amount[8]; snprintf(amount,sizeof(amount),"%d",c->stats[i]);
        uiLabel(x,y,94,traits[i],DIM);
        uiLabel(x+98,y,25,amount,PALE);
    }
}
static void pointsTop(bool skill) {
    const Creation *c=&draft.build;
    for (int i=0;i<(skill ? 8 : 6);++i) {
        int x=17+(i%2)*187,y=49+i/2*26;
        char value[24];
        if (skill) snprintf(value,sizeof(value),"%d / %d",c->skills[i],4/creationSkillCost(c,i));
        else snprintf(value,sizeof(value),"%d (%+d)",c->stats[i],c->stats[i]/2-5);
        uiLabel(x,y,119,skill ? skills[i] : traits[i],i==draft.row ? GOLD : MINT);
        uiLabel(x+124,y,52,value,PALE);
    }
    uiRect(16,150,368,1,0x23ed);
    if (skill) {
        uiLabel(17,162,362,creationSkillCost(c,draft.row)==1 ? "Class skill: 1 point per rank." : "Cross-class skill: 2 points per rank.",GOLD);
        uiParagraph(17,185,362,"Unused skill points carry over to level up.",PALE);
    } else {
        uiLabel(17,162,362,"9-14: 1   /   15-16: 2   /   17-18: 3",GOLD);
        uiParagraph(17,185,362,"Intelligence affects how many skill points you receive.",PALE);
    }
}
void creatorTop(void) {
    static const char *const titles[]={"Choose your Exile","Attributes","Skills","Choose a feat","Character name","Review character"};
    static const char *const focus[]={"Lightsaber combat and high vitality.","Balanced combat and the most skill points.","Force powers and a larger Force pool."};
    uiTopBegin();
    uiCenter(200,15,titles[draft.step],GOLD);
    uiRect(16,34,368,1,0x23ed);
    if (draft.step==FEAT) {
        int id=draft.feats[draft.row];
        uiLabel(17,44,366,creationFeatName(id),MINT);
        const char *text=languageText(creationFeatDescription(id)),*page=text;
        for (int i=0;i<draft.descriptionPage;++i) {
            page=uiLines(0,0,366,page,0,10);
            if (!*page) { page=text; draft.descriptionPage=0; break; }
        }
        const char *end=uiLines(17,68,366,page,PALE,10);
        if (*end || draft.descriptionPage) uiCenter(200,214,"Y: More",GOLD);
    } else if (draft.step==ATTRIBUTES || draft.step==SKILLS) pointsTop(draft.step==SKILLS);
    else {
        summary();
        uiRect(16,151,368,1,0x23ed);
        if (draft.step==IDENTITY) {
            uiLabel(17,164,366,focus[draft.build.job],PALE);
            uiParagraph(17,186,366,"Quick uses recommended choices. Custom lets you assign attributes, skills and a feat.",MINT);
        } else {
            uiLabel(17,162,366,creationFeatName(draft.build.feat),GOLD);
            if (draft.step==NAME) uiParagraph(17,186,366,"Type to replace the suggested name. START: Review",PALE);
            else {
                char line[96];
                for (int i=0;i<8;++i) {
                    snprintf(line,sizeof(line),"%s: %d",languageText(skills[i]),draft.build.skills[i]);
                    uiLabel(17+i%4*93,185+i/4*19,89,line,PALE);
                }
            }
        }
    }
    if (draft.notice) { uiRect(12,207,376,24,0x0082); uiCenter(200,212,draft.notice,GOLD); }
}

static void identityBottom(void) {
    static const char *const shortJobs[]={"Guardian","Sentinel","Consular"};
    char face[80];
    snprintf(face,sizeof(face),"%s   %d / %d",languageText("Portrait"),draft.face+1,sheetsFaceCount(draft.female));
    uiCenter(160,17,"Choose your Exile",GOLD);
    uiButton(27,37,130,"Male",!draft.female);
    uiButton(163,37,130,"Female",draft.female);
    for (int i=0;i<3;++i) uiButton(27+90*i,69,86,shortJobs[i],i==draft.build.job);
    uiButton(27,101,49,"<",false); uiCenter(160,107,face,MINT); uiButton(244,101,49,">",false);
    if (draft.row<3) uiRect(21,41+draft.row*32,3,19,GOLD);
    uiButton(27,137,266,"Quick Character",draft.row==3);
    uiButton(27,168,266,"Custom Character",draft.row==4);
    uiButton(27,199,266,"Back",false);
}
static void allocationBottom(void) {
    bool skill=draft.step==SKILLS, feat=draft.step==FEAT;
    int n=feat ? draft.count : skill ? 8 : 6;
    char line[96];
    if (feat) snprintf(line,sizeof(line),"%s    %d / %d",languageText("Feats"),draft.row+1,n);
    else snprintf(line,sizeof(line),"%s: %d",languageText("Points left"),skill ? creationSkills(&draft.build) : creationAttributes(&draft.build));
    uiCenter(160,17,line,GOLD);
    int first=draft.row/PAGE_ROWS*PAGE_ROWS;
    for (int i=first;i<first+PAGE_ROWS && i<n;++i) {
        int y=38+(i-first)*31;
        if (feat) uiButton(27,y,266,creationFeatName(draft.feats[i]),draft.row==i);
        else {
            snprintf(line,sizeof(line),"%s     %d",languageText(skill ? skills[i] : traits[i]),skill ? draft.build.skills[i] : draft.build.stats[i]);
            uiButton(27,y,38,"-",false);
            uiButton(68,y,184,line,draft.row==i);
            uiButton(255,y,38,"+",false);
        }
    }
    uiButton(27,163,50,"<",false); uiButton(243,163,50,">",false);
    if (feat) uiButton(80,163,160,"Y: More",false);
    else { snprintf(line,sizeof(line),"%d / %d",1+first/PAGE_ROWS,(n+PAGE_ROWS-1)/PAGE_ROWS); uiCenter(160,169,line,MINT); }
    uiButton(27,195,70,"Back",false); uiButton(100,195,118,"X: Recommended",false); uiButton(221,195,72,"Next",true);
}
static void nameBottom(void) {
    static const char *const next[]={"RU","123","ABC"};
    uiLiteral(26,19,213,*draft.name ? draft.name : languageText("Character name"),draft.replace ? DIM : GOLD);
    char count[16]; snprintf(count,sizeof(count),"%d / 18",draft.letters);
    uiLabel(245,19,54,count,MINT);
    for (int i=0;i<3*KEY_COLS;++i) {
        char key[3]; keyLabel(i,key);
        uiKey(17+i%KEY_COLS*26,42+i/KEY_COLS*30,key,draft.key==i);
    }
    uiButton(19,134,57,"Aa",draft.upper); uiButton(79,134,57,next[draft.alphabet],false);
    uiButton(139,134,89,"Space",false); uiButton(231,134,70,"X: Del",false);
    uiButton(27,165,266,"Y: Random name",false);
    uiButton(27,196,129,"Back",false); uiButton(164,196,129,"Review",true);
}
void creatorBottom(void) {
    uiBegin(true);
    if (draft.step==IDENTITY) identityBottom();
    else if (draft.step==NAME) nameBottom();
    else if (draft.step==REVIEW) {
        uiCenter(160,24,"Start game",GOLD);
        uiParagraph(30,53,260,draft.row ? "Skip the prologue and wake up on Peragus." : "Rescue the Exile aboard the Ebon Hawk.",PALE);
        for (int i=0;i<2;++i) uiButton(27,122+i*33,266,starts[i],draft.row==i);
        uiButton(27,195,266,"Back",false);
    } else allocationBottom();
    uiPresent();
}
