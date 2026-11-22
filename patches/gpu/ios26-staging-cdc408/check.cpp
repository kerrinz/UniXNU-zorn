#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "ZornSustainedScanout400.h"
#include "ZornScaledStageTrace408.h"
#include "ZornQueueAdmission397.h"

using Stage = ZornScaledStageTrace408::Summary;
using Session = ZornSustainedScanout400::Summary;
static Stage stage;
static Session session;
static bool zorn26_sustained_scanout_snapshot400(Session &out) {out=session;return true;}
static bool zorn26_scaled_stage_snapshot408(Stage &out) {out=stage;return true;}
static unsigned append(char *line,unsigned cap,unsigned size)
{
#include "append.inc"
    return size;
}

int main(int argc,char **argv)
{
    assert(argc==2);
    const auto begin=std::strtoul(argv[1],nullptr,10);
    session.startUs=begin;
    session.stopUs=begin+12000000;
    session.attempts=1450;
    session.completed=1400;
    session.refused=50;
    session.result=11;
    stage.startUs=begin;
    stage.requested=1;
    stage.capacity=ZornScaledStageTrace408::Capacity;
    for (unsigned i=0;i<1000;++i) {
        stage.noteCopy(11225088,200+i%3);
        if(i<980) stage.noteCompletion(true,1830);
    }
    for(unsigned i=0;i<420;++i) stage.noteCompletion(false,1690);
    assert(stage.copied==1000 && stage.stagedCompleted==980 && stage.bytes==11225088000ull);
    assert(stage.copyUs==200999 && stage.maxCopyUs==202 && stage.stagedDrawUs==1793400 && stage.directDrawUs==709800);
    char line[256]="progress\r\n";
    const unsigned size=strlen(line);
    const unsigned full=append(line,sizeof(line),size);
    const char *first=strstr(line,",ls400="), *second=strstr(line,",st408=");
    assert(first && second && second>first && full==strlen(line));
    const unsigned firstOnly=unsigned(second-line)+2;
    char limited[256]="progress\r\n";
    assert(append(limited,firstOnly+1,size)==firstOnly && strstr(limited,",ls400=") && !strstr(limited,",st408="));
    char noSpace[256]="progress\r\n";
    assert(append(noSpace,size+1,size)==size && !strstr(noSpace,",ls400=") && !strstr(noSpace,",st408="));
    char mismatch[256]="progress\r\n";
    ++stage.startUs;
    assert(append(mismatch,sizeof(mismatch),size)==firstOnly && !strstr(mismatch,",st408="));
    std::fwrite(second,1,full-(second-line)-2,stdout);
}
