#include <new>
#include <stdlib.h>
#include "CCore_Shared.h"
#include <stdint.h>
#include <limits.h>
#include <string.h>

namespace NaturalAssimilation {
static const int MAX_POP=2000000;
static void* g_monthlySkip=0; static void* g_monthlyContinue=0;
static void* g_religionSkip=0; static void* g_religionContinue=0;
static void* g_qSkip[4]={}; static void* g_qContinue[4]={};
static void* g_assimContinue=0; static void* g_batchContinue=0;
struct Birth { void* pop; unsigned id; };
static SRWLOCK g_birthLock=SRWLOCK_INIT;
static Birth* g_births=0; static unsigned g_birthCapacity=0;
static volatile LONG g_birthCount=0; static void* g_birthWorld=0; static int g_birthDay=0;
static unsigned Hash(void* p,unsigned id) { unsigned v=(unsigned)p; v^=v>>13; v^=id*2654435761u; v^=v>>16; return v; }
static bool Clock(void** world,int* day) {
    __try { *world=*(void**)(g_base+0xE588E8); if(!*world) return false; *day=*(int*)((char*)*world+0xB0C); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void ResetBirthsIfChanged(void* world,int day) {
    if(g_birthWorld!=world || g_birthDay!=day) {
        if(g_births) memset(g_births,0,g_birthCapacity*sizeof(Birth));
        g_birthWorld=world; g_birthDay=day; InterlockedExchange(&g_birthCount,0);
    }
}
static bool RegisterBirth(void* pop) {
    void* world=0; int day=0; if(!Clock(&world,&day)) return false;
    unsigned id=0; __try { id=*(unsigned*)((char*)pop+0x0C); } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    bool ok=false; AcquireSRWLockExclusive(&g_birthLock); ResetBirthsIfChanged(world,day);
    unsigned count=(unsigned)g_birthCount;
    if(!g_birthCapacity || (count+1)*2>=g_birthCapacity) {
        unsigned cap=g_birthCapacity ? g_birthCapacity*2 : 256;
        if(cap>=g_birthCapacity && cap<=1048576) {
            Birth* next=(Birth*)HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,cap*sizeof(Birth));
            if(next) {
                for(unsigned j=0;j<g_birthCapacity;++j) if(g_births[j].pop) {
                    unsigned k=Hash(g_births[j].pop,g_births[j].id)&(cap-1);
                    while(next[k].pop) k=(k+1)&(cap-1);
                    next[k]=g_births[j];
                }
                if(g_births) HeapFree(GetProcessHeap(),0,g_births);
                g_births=next;g_birthCapacity=cap;
            }
        }
    }
    if(g_birthCapacity && (count+1)*2<g_birthCapacity) {
        unsigned k=Hash(pop,id)&(g_birthCapacity-1);
        while(g_births[k].pop && !(g_births[k].pop==pop && g_births[k].id==id)) k=(k+1)&(g_birthCapacity-1);
        if(!g_births[k].pop) {g_births[k].pop=pop;g_births[k].id=id;InterlockedIncrement(&g_birthCount);}
        ok=true;
    }
    ReleaseSRWLockExclusive(&g_birthLock);return ok;
}
static bool BornToday(void* pop) {
    if(InterlockedCompareExchange(&g_birthCount,0,0)==0) return false;
    void* world=0;int day=0;if(!Clock(&world,&day)) return false;
    unsigned id=0;__try {id=*(unsigned*)((char*)pop+0x0C);} __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    bool found=false;AcquireSRWLockExclusive(&g_birthLock);ResetBirthsIfChanged(world,day);
    if(g_birthCapacity) {unsigned k=Hash(pop,id)&(g_birthCapacity-1),start=k;
        while(g_births[k].pop) {if(g_births[k].pop==pop && g_births[k].id==id){found=true;break;} k=(k+1)&(g_birthCapacity-1);if(k==start)break;}}
    ReleaseSRWLockExclusive(&g_birthLock);return found;
}
static void __cdecl ClearBirths() {
    AcquireSRWLockExclusive(&g_birthLock);
    if(g_births) memset(g_births,0,g_birthCapacity*sizeof(Birth));
    g_birthWorld=0;g_birthDay=0;InterlockedExchange(&g_birthCount,0);
    ReleaseSRWLockExclusive(&g_birthLock);
}
__declspec(naked) static void BatchStartHook() { __asm {
    pushfd
    pushad
    mov ebx,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    call ClearBirths
    fxrstor [esp]
    mov esp,ebx
    popad
    popfd
    mov dword ptr [ebp-4],-1
    jmp dword ptr [g_batchContinue]
} }
typedef void (__thiscall* PopUpdate)(void*,void*,void*);
static void __fastcall UpdateGate(void* pop,void*,void* context,void* rng) {
    if(!BornToday(pop)) ((PopUpdate)(g_base+0x557EA0))(pop,context,rng);
}
static unsigned __int64 Portion(unsigned __int64 value,unsigned n,unsigned total) {
    return (value/total)*n+((value%total)*n)/total;
}
static unsigned __int64 Mean(unsigned __int64 a,unsigned an,unsigned __int64 b,unsigned bn) {
    unsigned total=an+bn; if(a==b) return a;
    unsigned __int64 lo=a<b?a:b, diff=a<b?b-a:a-b;
    unsigned weight=a<b?bn:an;
    return lo+(diff/total)*weight+((diff%total)*weight+total/2)/total;
}
static void SetSize(void* popPtr,int newSize) {
    DWORD fn=g_base+0x555FD0;
    __asm {
        push esi
        mov esi,popPtr
        mov eax,newSize
        call fn
        pop esi
    }
}
static void CopyAttributes(void* dest,void* source) {
    DWORD fn=g_base+0x555A00;
    __asm {
        push esi
        push edi
        mov esi,dest
        mov edi,source
        call fn
        pop edi
        pop esi
    }
}
static void Refresh(void* popPtr) {
    DWORD fn=g_base+0x557AF0;
    __asm {
        push esi
        mov esi,popPtr
        call fn
        pop esi
    }
}
static void SetType(void* popPtr,void* popType) {
    DWORD fn=g_base+0x555D90;
    __asm {
        push edi
        mov edi,popPtr
        push popType
        call fn
        pop edi
    }
}
static bool IsReal(void* pop) {return pop && ((char(__thiscall*)(void*))(*(void***)pop)[8])(pop)!=0;}
static bool ReadValues(char* p,unsigned __int64* cash,unsigned __int64* bank,unsigned __int64 stats[3]) {
    __int64 c=*(__int64*)(p+0x180),b=*(__int64*)(p+0x250);
    if(c<0 || b<0) return false;*cash=(unsigned __int64)c;*bank=(unsigned __int64)b;
    const int offsets[3]={0x118,0x120,0x128};
    for(int i=0;i<3;++i){__int64 x=*(__int64*)(p+offsets[i]);if(x<0)return false;stats[i]=(unsigned __int64)x;}
    return true;
}

enum Policy { Exclusive, Only, Priority, Both };
enum Mode { Vanilla, First, Equal, Proportional };
static Policy policy=Both;
static Mode mode=Equal;
static int weights[5]={}, weightStatus=0;
static bool enabled=false;
static int ParseWeights(const char* s) {
    if(!_stricmp(s,"none")) return 0;
    int total=0;
    for(int i=0;i<5;++i) {
        while(*s==' '||*s=='\t') ++s;
        if(*s<'0'||*s>'9') return -1;
        int n=0;
        do {
            n=n*10+(*s++-'0');
            if(n>100) return -1;
        } while(*s>='0'&&*s<='9');
        weights[i]=n; total+=n;
        while(*s==' '||*s=='\t') ++s;
        if(i<4 && *s++!=',') return -1;
    }
    if(*s || total>100) return -1;
    weights[0]+=100-total;
    return 1;
}
}
bool ReadAssimilationDefine(const char* k,const char* v) {
    using namespace NaturalAssimilation;
    if(!_stricmp(k,"assimilation_culture_policy"))
        policy=!_stricmp(v,"exclusively_primary")?Exclusive:!_stricmp(v,"only_primary")?Only:
               !_stricmp(v,"primary_priority")?Priority:Both;
    else if(!_stricmp(k,"assimilation_distribution"))
        mode=!_stricmp(v,"first")?First:!_stricmp(v,"vanilla")?Vanilla:
             !_stricmp(v,"proportional")?Proportional:Equal;
    else if(!_stricmp(k,"propotional_assimilation_percentage")) weightStatus=ParseWeights(v);
    else return false;
    return true;
}
void ConfigureMultipleAssimilation(bool active) {
    using namespace NaturalAssimilation;
    if(mode==Proportional && weightStatus!=1) {
        mode=weightStatus==0?Vanilla:Equal;
        Log("MultipleAssimilation: percentages %s",weightStatus==0?"none -> vanilla":"invalid -> equal");
    }
    enabled=active && mode!=Vanilla;
}
namespace NaturalAssimilation {
static volatile LONG g_failures=0;
static void Report(const char* reason) {
    if(InterlockedIncrement(&g_failures)<=32)Log("NaturalAssimilation: %s",reason);
}
const int Limit=256+4096;
struct Plan {
    void* culture[Limit];
    int people[Limit];
    int count;
};
static void Divide(int* out,int n,int people,bool weighted) {
    if(!n) return;
    int left=people;
    for(int i=1;i<n;++i) {
        int amount=weighted ? (i<4 ? people*weights[i]/100 : people*weights[4]/(100*(n-4))) : people/n;
        out[i]=amount; left-=amount;
    }
    out[0]=left;
}
static void Allocate(Plan& plan,int np,int na,bool p,bool a,bool p0,bool a0,int people) {
    plan.count=0;
    if(!p && !a) return;
    if(mode==First) {p=p0; a=a0;}
    if(policy==Exclusive) p=np>0;
    if(policy==Only || policy==Exclusive || (policy==Priority && p)) a=false;
    int primary=p?(mode==First?1:np):0;
    int accepted=a?(mode==First?1:na):0;
    if(accepted && primary!=np)
        memmove(plan.culture+primary,plan.culture+np,accepted*sizeof(void*));
    plan.count=primary+accepted;
    if(mode==Proportional) {
        int toA=accepted?(primary?people/2:people):0;
        Divide(plan.people,primary,people-toA,true);
        Divide(plan.people+primary,accepted,toA,true);
    } else Divide(plan.people,plan.count,people,false);
}
struct Context {
    char *src,*province,*type,*lists;
    void* religion;
    char** types;
    int ntypes,index,size,moved;
    bool Init(char* sourcePop,int requested) {
        src=sourcePop; size=*(int*)(src+0x58);
        if(size<=1 || size>MAX_POP || requested<=0) return false;
        moved=requested<size?requested:size;
        province=*(char**)(src+0x64);type=*(char**)(src+0x68); religion=*(void**)(src+0x70);
        char* db=*(char**)(g_base+0xF1BB34);
        if(!province || !type || !religion || !db) return false;
        lists=*(char**)(province+0x194);types=*(char***)(db+12);
        char** end=*(char***)(db+16);
        if(!lists || !types || !end || end<types || end-types>4096) return false;
        ntypes=(int)(end-types);index=*(int*)(type+0x28);
        return index>=0 && index<ntypes && types[index]==type;
    }
};
static bool BuildPlan(Context& x,Plan& plan) {
    plan.count=0;
    if(!enabled) {
        void* chosen=((void*(__stdcall*)(void*))(g_base+0x55F3D0))(x.src);
        if(IsReal(chosen) && (plan.culture[0]=*(void**)((char*)chosen+0x6C))) {
            plan.people[0]=x.moved; plan.count=1;
        }
        return true;
    }
    if(x.src[0x4C] || x.type[0x3D9]) return true;
    int np=0,n=0;
    if(!ReadAssimilationCultures(x.province,plan.culture,Limit,np,n)) return false;
    if(!n) return true;
    for(int i=0;i<n;++i) if(plan.culture[i]==*(void**)(x.src+0x6C)) return true;
    bool p=false,a=false,p0=false,a0=false;
    int layer=*(int*)(x.type+0x3C);
    for(int i=0;i<x.ntypes;++i) {
        char* t=x.types[i];
        if(!t || t[0x3D9] || *(int*)(t+0x3C)!=layer) continue;
        int guard=0;
        for(char* q=*(char**)(x.lists+16*i);q;q=*(char**)(q+0x27C)) {
            if(++guard>1000000) return false;
            if(q==x.src || q[0x280] || *(int*)(q+0x58)<=0 || *(char**)(q+0x68)!=t) continue;
            for(int j=0;j<n;++j) if(plan.culture[j]==*(void**)(q+0x6C)) {
                if(j<np){p=true;p0|=j==0;}else{a=true;a0|=j==np;}
                break;
            }
        }
    }
    Allocate(plan,np,n-np,p,a,p0,a0,x.moved);
    return true;
}
static int PreviewAmount(char* sourcePop) {
    __declspec(align(16)) unsigned char scope[256]={};
    DWORD ctor=g_base+0x4A8800;
    __asm {
        push esi
        lea esi,scope
        push sourcePop
        call ctor
        pop esi
    }
    return ((int(__stdcall*)(void*,void*))(g_base+0x55AD40))(sourcePop,scope);
}
struct String24 { union {char buf[16];char* data;}; unsigned len,cap; };
static void* __stdcall Preview(char* sourcePop,String24* output) {
    if(!enabled || sourcePop[0x4C] || (*(char**)(sourcePop+0x68))[0x3D9])
        return ((void*(__stdcall*)(void*,void*))(g_base+0x55EFD0))(sourcePop,output);
    memset(output,0,sizeof(*output)); output->cap=15;
    int amount=PreviewAmount(sourcePop);
    Plan plan; Context x;
    if(amount<=0 || !x.Init(sourcePop,amount) || !BuildPlan(x,plan) || !plan.count) {
        CoreLocalizeKeyToGameString(amount<=0?"NO_ASSIM_NOW":"POP_NO_CONV_TARGET",output);
        return output;
    }
    char* text=nullptr;
    __try {
        unsigned used=0,cap=0;
        for(int i=0;i<plan.count;++i) {
            if(!plan.people[i]) continue;
            const String24* name=(String24*)((char*)plan.culture[i]+0x34);
            const char* value=name->cap<16?name->buf:name->data;
            char num[24],line[4096];
            _itoa_s(plan.people[i],num,sizeof(num),10);
            if(!value || !name->len || name->len>name->cap || name->len>=sizeof(line) || value[name->len] ||
               !CoreFormatLocalizationToBuffer("POP_ASSM","NUM",num,"TYPE",value,line,sizeof(line))) {
                Report("preview localization unavailable"); __leave;
            }
            unsigned len=(unsigned)strlen(line);
            if(used+len+2>cap) {
                cap=(used+len+2)*2;
                char* next=(char*)(text?HeapReAlloc(GetProcessHeap(),0,text,cap):HeapAlloc(GetProcessHeap(),0,cap));
                if(!next) {Report("preview allocation failed");__leave;}
                text=next;
            }
            if(used) text[used++]='\n';
            memcpy(text+used,line,len+1);used+=len;
        }
        if(used) ((void*(__thiscall*)(void*,const char*,unsigned))(g_base+0x9350))(output,text,used);
    } __finally {if(text) HeapFree(GetProcessHeap(),0,text);}
    return output;
}

using Money=unsigned __int64;
struct Bucket {char* head;char* tail;int count;unsigned char locked;};
struct Before {
    Bucket* b;
    Bucket old;
    bool Capture(Bucket* bucket) {
        b=bucket; old=*b;
        return old.count>=0 && old.count<1000000 &&
            (old.count ? old.head && old.tail && !*(char**)(old.tail+0x27C) : !old.head && !old.tail);
    }
    bool Unchanged() const {
        return b->head==old.head && b->tail==old.tail && b->count==old.count && b->locked==old.locked &&
            (!old.tail || !*(char**)(old.tail+0x27C));
    }
    bool Appended(char* node) const {
        return node && b->count==old.count+1 && b->locked==old.locked && b->tail==node &&
            b->head==(old.head?old.head:node) && (!old.tail || *(char**)(old.tail+0x27C)==node) &&
            *(char**)(node+0x278)==old.tail && !*(char**)(node+0x27C) &&
            !node[0x280] && !*(int*)(node+0x58);
    }
};
static void UnlinkEmpty(Bucket* bucket,char* node) {
    DWORD fn=g_base+0x0BE8D0;
    __asm {
        push esi
        mov esi,bucket
        push node
        call fn
        pop esi
    }
}
static bool UndoAppend(const Before& b,char* node) {
    if(!b.Appended(node)) return false;
    UnlinkEmpty(b.b,node);
    return b.old.locked ? node[0x280]!=0 : b.Unchanged();
}
static bool UndoCreated(const Before& initial,const Before& finalBucket,char* node) {
    // Identify the owning bucket before destroying the node. Never inspect a
    // potentially freed pointer a second time if post-removal verification fails.
    if(initial.Appended(node)) return UndoAppend(initial,node);
    return initial.b!=finalBucket.b && initial.Unchanged() && UndoAppend(finalBucket,node);
}
static char* ResolveType(Context& x) {
    return ((char*(__cdecl*)(void*,void*))(g_base+0x0B8C80))(x.type,x.province);
}
static char* CreateNative(Context& x) {
    return ((char*(__stdcall*)(void*,void*))(g_base+0x0B8D30))(x.province,x.type);
}
// A normal failure or an allocation exception can precede the factory return.
// Never guess ownership of an ambiguous node or swallow a fault during commit.
static char* Prepare(Context& x,void* culture,const Money stats[3]) {
    Before initial={},finalBucket={};
    char* node=nullptr;
    char* resolved=nullptr;
    try {
        resolved=ResolveType(x);
        if(!resolved) {Report("missing resolved type");return nullptr;}
        int idx=*(int*)(resolved+0x28);
        if(idx<0 || idx>=x.ntypes || x.types[idx]!=resolved ||
            !initial.Capture((Bucket*)(x.lists+16*idx)) ||
            !finalBucket.Capture((Bucket*)(x.lists+16*x.index))) {
            Report("invalid creation bucket");return nullptr;
        }
        if(resolved!=x.type && initial.old.locked) {
            Report("cannot relink a locked type bucket");return nullptr;
        }
        node=CreateNative(x);
        if(!node) {
            if(!initial.Unchanged() && (initial.old.locked || !UndoAppend(initial,initial.b->tail)))
                {Report("unexpected factory list state; no debit");return nullptr;}
            Report("native factory returned null");return nullptr;
        }
        if(!initial.Appended(node)) {Report("unexpected factory list state; no debit");return nullptr;}
        if(*(char**)(node+0x64)==x.province && *(char**)(node+0x68)==resolved) {
            if(resolved!=x.type) SetType(node,x.type);
            if((initial.b==finalBucket.b || initial.Unchanged()) && finalBucket.Appended(node) &&
               *(char**)(node+0x68)==x.type) {
                CopyAttributes(node,x.src);
                *(void**)(node+0x6C)=culture;*(void**)(node+0x70)=x.religion;
                for(int i=0;i<3;++i) *(Money*)(node+0x118+8*i)=stats[i];
                Refresh(node);
                if(RegisterBirth(node)) return node;
                Report("birth tracking unavailable");
            } else Report("cannot restore requested type");
        } else Report("factory identity mismatch");
    } catch(const std::bad_alloc&) {
        if(!initial.b || (!node && initial.Unchanged())) {
            Report("allocation failed before append");return nullptr;
        }
        if(!node) node=initial.b->tail;
        if(!node || (initial.old.locked && (!initial.Appended(node) ||
            *(char**)(node+0x64)!=x.province || *(char**)(node+0x68)!=resolved))) throw;
        if(!UndoCreated(initial,finalBucket,node)) throw;
        Report("allocation failed, empty append reverted");return nullptr;
    }
    if(!UndoCreated(initial,finalBucket,node))
        {Report("unexpected factory list state; no debit");return nullptr;}
    return nullptr;
}
struct Share {
    int people;
    Money cash,bank;
    void Subtract(const Share& part) { people-=part.people; cash-=part.cash; bank-=part.bank; }
};
static Share Fraction(const Share& all,int part) {
    return {part,Portion(all.cash,part,all.people),Portion(all.bank,part,all.people)};
}
static Share Credit(Context& x,void* culture,Share part,const Money stats[3]) {
    int maxType=*(int*)(x.type+0x30);
    int guard=0;
    for(char* q=*(char**)(x.lists+16*x.index);q;q=*(char**)(q+0x27C)) {
        if(++guard>1000000) {Report("invalid target chain");return {};}
        if(q==x.src || q[0x280] || *(char**)(q+0x68)!=x.type || *(void**)(q+0x6C)!=culture ||
           *(void**)(q+0x70)!=x.religion) continue;
        int n=*(int*)(q+0x58);
        if(n<=0 || n>=MAX_POP || (maxType!=-1 && n>=maxType)) continue;
        Money cash,bank,old[3];
        if(!ReadValues(q,&cash,&bank,old)) continue;
        Share amount=Fraction(part,part.people<MAX_POP-n?part.people:MAX_POP-n);
        if(cash>LLONG_MAX-amount.cash || bank>LLONG_MAX-amount.bank) continue;
        SetSize(q,n+amount.people);
        *(unsigned*)(q+0x168)+=amount.people;
        for(int i=0;i<3;++i) *(Money*)(q+0x118+8*i)=Mean(old[i],n,stats[i],amount.people);
        *(Money*)(q+0x180)=cash+amount.cash;*(Money*)(q+0x250)=bank+amount.bank;
        return amount;
    }
    return {};
}
static Share Deliver(Context& x,void* culture,Share quota,const Money stats[3]) {
    Share existing=Credit(x,culture,quota,stats);
    Share rest=quota; rest.Subtract(existing);
    if(!rest.people) return existing;
    char* node=Prepare(x,culture,stats);
    if(!node) return existing;
    SetSize(node,rest.people);*(unsigned*)(node+0x168)+=rest.people;
    *(Money*)(node+0x180)=rest.cash;*(Money*)(node+0x250)=rest.bank;
    return quota;
}
static void Execute(Context& x,const Plan& plan) {
    Money stats[3];
    Share source={x.size};
    if(!ReadValues(x.src,&source.cash,&source.bank,stats)) {Report("invalid source values");return;}
    const Share total=Fraction(source,x.moved);
    // Compute every quota from the original amount. Rounding goes to the
    // first nonempty destination even if its transfer subsequently fails.
    Share first=total;
    int start=0;
    while(start<plan.count && !plan.people[start]) ++start;
    if(start==plan.count) return;
    for(int i=start+1;i<plan.count;++i)
        if(plan.people[i]) first.Subtract(Fraction(total,plan.people[i]));
    for(int i=start;i<plan.count;++i) if(plan.people[i]) {
        Share quota=i==start?first:Fraction(total,plan.people[i]);
        source.Subtract(Deliver(x,plan.culture[i],quota,stats));
    }
    if(source.people==x.size) return;
    SetSize(x.src,source.people);
    *(unsigned*)(x.src+0x168)-=x.size-source.people;
    *(Money*)(x.src+0x180)=source.cash;*(Money*)(x.src+0x250)=source.bank;
}
static void __cdecl Transfer(void* sourcePtr) {
    char* src=(char*)sourcePtr;
    Context x; Plan plan;
    if(!src || !x.Init(src,*(int*)(src+0x19C))) return;
    if(!BuildPlan(x,plan)) {Report("unavailable culture snapshot");return;}
    if(plan.count) Execute(x,plan);
}

__declspec(naked) static void AssimHook() { __asm {
    pushfd
    pushad
    mov ebx,esp
    and esp,-16
    sub esp,512
    fxsave [esp]
    push edi
    call Transfer
    add esp,4
    fxrstor [esp]
    mov esp,ebx
    popad
    popfd
    jmp dword ptr [g_assimContinue]
} }
__declspec(naked) static void MonthlyCapHook() { __asm {
    push edx
    mov edx,[esi+0x58]
    add edx,[edi+0x58]
    cmp edx,2000000
    pop edx
    jg reject
    mov eax,[esi+0x6C]
    cmp eax,[edi+0x6C]
    jmp dword ptr [g_monthlyContinue]
reject: jmp dword ptr [g_monthlySkip]
} }
__declspec(naked) static void MonthlyReligionHook() { __asm {
    push ecx
    mov ecx,[esi+0x70]
    cmp ecx,[edi+0x70]
    pop ecx
    jne reject
    cmp eax,[ebp-0x28]
    jne reject
    jmp dword ptr [g_religionContinue]
reject: jmp dword ptr [g_religionSkip]
} }
__declspec(naked) static void Queue0() { __asm {
    push ecx
    mov ecx,[eax+0x58]
    add ecx,[ebx+0x58]
    cmp ecx,2000000
    pop ecx
    jg reject
    push 1
    push ebx
    mov edi,eax
    jmp dword ptr [g_qContinue]
reject: jmp dword ptr [g_qSkip]
} }
__declspec(naked) static void Queue1() { __asm {
    push ecx
    mov ecx,[eax+0x58]
    add ecx,[ebx+0x58]
    cmp ecx,2000000
    pop ecx
    jg reject
    push 1
    push ebx
    mov edi,eax
    jmp dword ptr [g_qContinue+4]
reject: jmp dword ptr [g_qSkip+4]
} }
__declspec(naked) static void Queue2() { __asm {
    push ecx
    mov ecx,[eax+0x58]
    add ecx,[ebx+0x58]
    cmp ecx,2000000
    jg reject_pop
    mov ecx,[eax+0x70]
    cmp ecx,[ebx+0x70]
    jne reject_pop
    pop ecx
    push 1
    push ebx
    mov edi,eax
    jmp dword ptr [g_qContinue+8]
reject_pop: pop ecx
    jmp dword ptr [g_qSkip+8]
} }
__declspec(naked) static void Queue3() { __asm {
    push ecx
    mov ecx,[eax+0x58]
    add ecx,[ebx+0x58]
    cmp ecx,2000000
    jg reject_pop
    mov ecx,[eax+0x70]
    cmp ecx,[ebx+0x70]
    jne reject_pop
    pop ecx
    push 1
    push ebx
    mov edi,eax
    jmp dword ptr [g_qContinue+12]
reject_pop: pop ecx
    jmp dword ptr [g_qSkip+12]
} }
struct Site {DWORD rva;unsigned len;const unsigned char* expected;void* hook;unsigned char opcode;unsigned char saved[16];};
static bool WriteCode(void* addr,const unsigned char* bytes,unsigned len) {
    DWORD old=0;if(!VirtualProtect(addr,len,PAGE_EXECUTE_READWRITE,&old))return false;
    memcpy(addr,bytes,len);FlushInstructionCache(GetCurrentProcess(),addr,len);DWORD ignored=0;VirtualProtect(addr,len,old,&ignored);return true;
}
} // namespace
int InstallNaturalAssimilationFix() {
    using namespace NaturalAssimilation;
    static const unsigned char monthly[]={0x8B,0x46,0x6C,0x3B,0x47,0x6C};
    static const unsigned char religion[]={0x3B,0x45,0xD8,0x0F,0x85,0x0A,0x01,0x00,0x00};
    static const unsigned char queue[]={0x6A,0x01,0x53,0x8B,0xF8};
    static const unsigned char assim[]={0x57,0xE8,0xC0,0x67,0x00,0x00};
    static const unsigned char update[]={0xE8,0x3E,0xEA,0x44,0x00};
    static const unsigned char batch[]={0xC7,0x45,0xFC,0xFF,0xFF,0xFF,0xFF};
    static const unsigned char create[]={0x55,0x8B,0xEC,0x83,0xE4,0xF8};
    static const unsigned char setsize[]={0x55,0x8B,0xEC,0x83,0xEC,0x08};
    static const unsigned char reset[]={0xC7,0x87,0x9C,0x01,0x00,0x00,0x00,0x00,0x00,0x00};
    static const unsigned char copySig[]={0x53,0x33,0xDB,0x89,0x5E,0x58};
    static const unsigned char stdSig[]={0x55,0x8B,0xEC,0x64,0xA1,0x00,0x00,0x00,0x00};
    static const unsigned char monthlySkipSig[]={0x39,0x5D,0xE4,0x0F,0x85,0xC4,0xFD,0xFF,0xFF};
    static const unsigned char monthlyNextSig[]={0x0F,0x85,0xD9,0x00,0x00,0x00};
    static const unsigned char q0Match[]={0x8B,0x50,0x70,0x3B,0x53,0x70,0x75,0xB7};
    static const unsigned char q1Match[]={0x8B,0x48,0x70,0x3B,0x4B,0x70,0x75,0xCA};
    static const unsigned char q2Match[]={0x8B,0x48,0x6C,0x3B,0x4B,0x6C,0x75,0xC3};
    static const unsigned char q3Match[]={0x8B,0x48,0x6C,0x8B,0x53,0x6C,0x8B,0x49,0x50,0x3B,0x4A,0x50,0x75,0xC3};
    static const unsigned char q0Skip[]={0x85,0xF6,0x0F,0x84,0xB5,0x01,0x00,0x00};
    static const unsigned char q1Skip[]={0x85,0xF6,0x74,0x5C};
    static const unsigned char q2Skip[]={0x85,0xF6,0x74,0x63};
    static const unsigned char q3Skip[]={0x85,0xF6,0x74,0x6D};
    static const unsigned char q0Next[]={0x89,0x44,0x24,0x18,0xE8,0xA3,0x9A,0x4A,0x00};
    static const unsigned char q1Next[]={0xE8,0x39,0x9A,0x4A,0x00};
    static const unsigned char q2Next[]={0xE8,0xD0,0x99,0x4A,0x00};
    static const unsigned char q3Next[]={0x89,0x44,0x24,0x18,0xE8,0x63,0x99,0x4A,0x00};
    const unsigned char tooltip[]={0x51,0x56,0xE8,0xF1,0x23,0x1A,0,0x6A,0xFF,0x53};
    const unsigned char amount[]={0x55,0x8B,0xEC,0x83,0xE4,0xF8,0x64,0xA1};
    const unsigned char scope[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68};
    const unsigned char assign[]={0x55,0x8B,0xEC,0x53,0x8B,0x5D,0x08};
    if(enabled && (memcmp((void*)(g_base+0x3BCBD8),tooltip,sizeof(tooltip)) ||
       memcmp((void*)(g_base+0x55AD40),amount,sizeof(amount)) ||
       memcmp((void*)(g_base+0x4A8800),scope,sizeof(scope)) ||
       memcmp((void*)(g_base+0x55EFD0),scope,sizeof(scope)) ||
       memcmp((void*)(g_base+0x9350),assign,sizeof(assign)))) {
        enabled=false; Log("MultipleAssimilation: preview signature mismatch, retaining single target");
    }
    const unsigned char resolve[]={0x55,0x8B,0xEC,0x57,0x8B,0x7D,0x08};
    const unsigned char unlink[]={0x55,0x8B,0xEC,0x8B,0x45,0x08,0x57,0x85,0xC0};
    const unsigned char refresh[]={0x55,0x8B,0xEC,0x83,0xEC,0x0C,0x8B,0x46,0x64};
    if(memcmp((void*)(g_base+0x0B8C80),resolve,sizeof(resolve)) ||
       memcmp((void*)(g_base+0x0BE8D0),unlink,sizeof(unlink)) ||
       (memcmp((void*)(g_base+0x557AF0),refresh,sizeof(refresh)) && !IsOwnedPopMembershipRefresh())) {
        Log("NaturalAssimilation: creation helpers mismatch");return 0;
    }

    static Site sites[]={
      {0x0B215B,sizeof(monthly),monthly,(void*)&MonthlyCapHook,0xE9,{}},
      {0x0B2240,sizeof(religion),religion,(void*)&MonthlyReligionHook,0xE9,{}},
      {0x0BA8BF,sizeof(queue),queue,(void*)&Queue0,0xE9,{}},
      {0x0BA92D,sizeof(queue),queue,(void*)&Queue1,0xE9,{}},
      {0x0BA996,sizeof(queue),queue,(void*)&Queue2,0xE9,{}},
      {0x0BA9FF,sizeof(queue),queue,(void*)&Queue3,0xE9,{}},
      {0x558C0A,sizeof(assim),assim,(void*)&AssimHook,0xE9,{}},
      {0x10945D,sizeof(update),update,(void*)&UpdateGate,0xE8,{}},
      {0x285E8B,sizeof(batch),batch,(void*)&BatchStartHook,0xE9,{}}
    };
    if(memcmp((void*)(g_base+0x0B8D30),create,sizeof(create)) || memcmp((void*)(g_base+0x555FD0),setsize,sizeof(setsize)) || memcmp((void*)(g_base+0x558D70),reset,sizeof(reset)) ||
       memcmp((void*)(g_base+0x555A00),copySig,sizeof(copySig)) || memcmp((void*)(g_base+0x555D90),stdSig,sizeof(stdSig)) ||
       memcmp((void*)(g_base+0x0B9250),stdSig,sizeof(stdSig)) || memcmp((void*)(g_base+0x55F3D0),stdSig,sizeof(stdSig)) ||
       memcmp((void*)(g_base+0x0B2353),monthlySkipSig,sizeof(monthlySkipSig)) || memcmp((void*)(g_base+0x0B2161),monthlyNextSig,sizeof(monthlyNextSig)) ||
       memcmp((void*)(g_base+0x0BA8B7),q0Match,sizeof(q0Match)) || memcmp((void*)(g_base+0x0BA925),q1Match,sizeof(q1Match)) ||
       memcmp((void*)(g_base+0x0BA98E),q2Match,sizeof(q2Match)) || memcmp((void*)(g_base+0x0BA9F1),q3Match,sizeof(q3Match)) ||
       memcmp((void*)(g_base+0x0BA876),q0Skip,sizeof(q0Skip)) || memcmp((void*)(g_base+0x0BA8F7),q1Skip,sizeof(q1Skip)) ||
       memcmp((void*)(g_base+0x0BA959),q2Skip,sizeof(q2Skip)) || memcmp((void*)(g_base+0x0BA9C2),q3Skip,sizeof(q3Skip)) ||
       memcmp((void*)(g_base+0x0BA8C4),q0Next,sizeof(q0Next)) || memcmp((void*)(g_base+0x0BA932),q1Next,sizeof(q1Next)) ||
       memcmp((void*)(g_base+0x0BA99B),q2Next,sizeof(q2Next)) || memcmp((void*)(g_base+0x0BAA04),q3Next,sizeof(q3Next))) {
        Log("NaturalAssimilation: helper/continuation signature mismatch; not installed");return 0;
    }
    for(unsigned i=0;i<sizeof(sites)/sizeof(sites[0]);++i) if(memcmp((void*)(g_base+sites[i].rva),sites[i].expected,sites[i].len)) {
        Log("NaturalAssimilation: site signature mismatch rva=%08X; not installed",sites[i].rva);return 0;
    }
    g_monthlySkip=(void*)(g_base+0x0B2353);g_monthlyContinue=(void*)(g_base+0x0B2161);
    g_religionSkip=(void*)(g_base+0x0B2353);g_religionContinue=(void*)(g_base+0x0B2249);
    const DWORD qs[]={0x0BA876,0x0BA8F7,0x0BA959,0x0BA9C2},qc[]={0x0BA8C4,0x0BA932,0x0BA99B,0x0BAA04};
    for(int i=0;i<4;++i){g_qSkip[i]=(void*)(g_base+qs[i]);g_qContinue[i]=(void*)(g_base+qc[i]);}
    g_assimContinue=(void*)(g_base+0x558D70);g_batchContinue=(void*)(g_base+0x285E92);
    unsigned installed=0;
    for(;installed<sizeof(sites)/sizeof(sites[0]);++installed) {
        Site& site=sites[installed];void* addr=(void*)(g_base+site.rva);memcpy(site.saved,addr,site.len);
        unsigned char patch[16];memset(patch,0x90,site.len);patch[0]=site.opcode;*(DWORD*)(patch+1)=(DWORD)site.hook-((DWORD)addr+5);
        if(!WriteCode(addr,patch,site.len))break;
    }
    if(installed!=sizeof(sites)/sizeof(sites[0])) {
        bool rollback=true;while(installed){--installed;Site& site=sites[installed];if(!WriteCode((void*)(g_base+site.rva),site.saved,site.len))rollback=false;}
        Log("NaturalAssimilation: installation failed; rollback=%d",rollback);return rollback?0:-1;
    }
    if(enabled) {
        unsigned char call[5]={0xE8};
        DWORD site=g_base+0x3BCBDA;
        *(DWORD*)(call+1)=(DWORD)&Preview-(site+5);
        if(!WriteCode((void*)site,call,5)) {
            enabled=false; Log("MultipleAssimilation: preview install failed, retaining single target");
        }
    }
    const char* policies[]={"exclusively_primary","only_primary","primary_priority","primary_accepted"};
    const char* modes[]={"vanilla","first","equal","proportional"};
    Log("NaturalAssimilation: installed with religion and 2m safeguards, distribution=%s policy=%s",
        enabled?modes[mode]:"vanilla",enabled?policies[policy]:"native");
    return 1;
}
