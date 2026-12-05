/* Kaeya stable bootstrap runtime. API passes tagged values by pointer for C ABI portability. */
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <inttypes.h>
#include <time.h>
#include <stddef.h>
#if defined(_WIN32)
#include <windows.h>
// MSVC-ABI COFF objects retain the required import library for QPC timing.
// MinGW links kernel32 through its normal runtime libraries instead.
#if defined(_MSC_VER)
#pragma comment(lib, "kernel32.lib")
#endif
#endif

typedef struct {uint64_t tag;uint64_t bits;} KaVal;
enum { KA_NULL=0,KA_INT=1,KA_FLOAT=2,KA_BOOL=3,KA_STR=4,KA_PTR=5 };
typedef struct KyaManaged {struct KyaManaged* next;size_t bytes;char* data;bool marked;} KyaManaged;
typedef struct {const void* address;int kind;} KyaRoot;
// Each thread has an independent root stack and vacuum heap. Managed values
// must not be transferred across threads without a future transfer barrier.
#if defined(_MSC_VER)
#define KYA_TLS __declspec(thread)
#else
#define KYA_TLS _Thread_local
#endif
static KYA_TLS KyaManaged* managed_strings=NULL;
static KYA_TLS KyaRoot* roots=NULL;
static KYA_TLS size_t roots_len=0,roots_cap=0;
static KYA_TLS uint64_t managed_count=0,managed_bytes=0;
static KYA_TLS uint64_t guard_hit_count=0,guard_miss_count=0;
void kya_guard_hit(void){++guard_hit_count;}
void kya_guard_miss(void){++guard_miss_count;}
int64_t kya_guard_hits(void){return (int64_t)guard_hit_count;}
int64_t kya_guard_misses(void){return (int64_t)guard_miss_count;}
static void ka_error(const char* text){fprintf(stderr,"Kaeya runtime error: %s\n",text);exit(70);}
static double decode_float(KaVal v){double d;memcpy(&d,&v.bits,sizeof(d));return d;}
static uint64_t encode_float(double d){uint64_t u;memcpy(&u,&d,sizeof(u));return u;}
static KaVal number_i(int64_t i){KaVal v={KA_INT,(uint64_t)i};return v;}
static KaVal number_f(double x){KaVal v={KA_FLOAT,encode_float(x)};return v;}
static KaVal number_b(bool x){KaVal v={KA_BOOL,(uint64_t)x};return v;}
static bool isnum(KaVal v){return v.tag==KA_INT||v.tag==KA_FLOAT||v.tag==KA_BOOL;}
static double asnum(KaVal v){if(v.tag==KA_FLOAT)return decode_float(v);if(v.tag==KA_INT)return (double)(int64_t)v.bits;if(v.tag==KA_BOOL)return v.bits!=0;ka_error("expected numeric value");return 0;}

int64_t kya_as_int(const KaVal* v) {
    if(v->tag==KA_INT)return (int64_t)v->bits;
    if(v->tag==KA_BOOL)return !!v->bits;
    if(v->tag==KA_FLOAT)return (int64_t)decode_float(*v);
    ka_error("cannot convert value to int");return 0;
}
double kya_as_float(const KaVal* v){return asnum(*v);}
bool kya_as_bool(const KaVal* v){
    if(v->tag==KA_NULL)return false;
    if(v->tag==KA_PTR)return v->bits!=0;
    if(v->tag==KA_STR)return v->bits&&((const char*)(uintptr_t)v->bits)[0]!='\0';
    if(isnum(*v))return asnum(*v)!=0;
    return false;
}
void* kya_as_ptr(const KaVal* v){
    if(v->tag==KA_PTR)return (void*)(uintptr_t)v->bits;
    ka_error("cannot convert value to ptr");return NULL;
}
void* kya_alloc(uint64_t size){
    if(size==0)size=1;
    if(size>SIZE_MAX)ka_error("allocation exceeds address space");
    void* p=malloc((size_t)size);
    if(!p)ka_error("out of memory");
    return p;
}
void kya_free(void* p){free(p);}

// Chunked bump arenas: constant-time hot-path allocation, whole-arena reset,
// stable pointers until reset/drop, and alignment to max_align_t.
typedef struct KyaChunk {struct KyaChunk* next;size_t capacity,used;unsigned char data[];} KyaChunk;
typedef struct KyaArena {uint64_t magic;size_t initial,used;KyaChunk* chunks;} KyaArena;
#define KYA_ARENA_MAGIC UINT64_C(0x4b4145594141524e)
static KyaArena* checked_arena(void* a){
    if(!a||((KyaArena*)a)->magic!=KYA_ARENA_MAGIC)ka_error("invalid arena handle");
    return (KyaArena*)a;
}
void* kya_arena_new(uint64_t reserve){
    if(reserve>SIZE_MAX)ka_error("arena capacity overflow");
    KyaArena* a=(KyaArena*)calloc(1,sizeof(KyaArena));
    if(!a)ka_error("arena handle allocation failed");
    a->magic=KYA_ARENA_MAGIC;
    a->initial=reserve?(size_t)reserve:4096;
    return a;
}
void* kya_arena_alloc(void* handle,uint64_t requested){
    KyaArena* a=checked_arena(handle);
    if(requested>SIZE_MAX)ka_error("arena allocation exceeds address space");
    size_t bytes=(size_t)(requested?requested:1);
    const size_t align=_Alignof(max_align_t);
    if(bytes>SIZE_MAX-align)ka_error("arena size overflow");
    KyaChunk* c=a->chunks;
    size_t at=0;
    if(c){
        uintptr_t start=(uintptr_t)c->data+c->used;
        at=c->used+(size_t)((align-(start%align))%align);
    }
    if(!c||at>c->capacity||bytes>c->capacity-at){
        size_t need=bytes+align;
        size_t capacity=a->initial;
        if(c&&c->capacity<=SIZE_MAX/2&&capacity<c->capacity*2)capacity=c->capacity*2;
        if(capacity<need)capacity=need;
        if(capacity>SIZE_MAX-sizeof(KyaChunk))ka_error("arena chunk size overflow");
        c=(KyaChunk*)malloc(sizeof(KyaChunk)+capacity);
        if(!c)ka_error("arena chunk allocation failed");
        *c=(KyaChunk){a->chunks,capacity,0};a->chunks=c;
        uintptr_t base=(uintptr_t)c->data;
        at=(size_t)((align-(base%align))%align);
    }
    if(a->used>SIZE_MAX-bytes)ka_error("arena accounting overflow");
    a->used+=bytes;c->used=at+bytes;
    return c->data+at;
}
void kya_arena_reset(void* handle){
    KyaArena* a=checked_arena(handle);KyaChunk* c=a->chunks;
    while(c){KyaChunk* n=c->next;free(c);c=n;}
    a->chunks=NULL;a->used=0;
}
void kya_arena_drop(void* handle){
    KyaArena* a=checked_arena(handle);kya_arena_reset(handle);
    a->magic=0;free(a);
}
int64_t kya_arena_used(void* handle){
    size_t n=checked_arena(handle)->used;
    if(n>INT64_MAX)ka_error("arena usage exceeds signed 64-bit");
    return (int64_t)n;
}
int64_t kya_gc_objects(void){return (int64_t)managed_count;}
int64_t kya_gc_bytes(void){return (int64_t)managed_bytes;}
uint64_t kya_root_scope(void){return (uint64_t)roots_len;}
void kya_root_register(const void* address,int kind){
    if(roots_len==roots_cap){
        size_t newcap=roots_cap?roots_cap*2:32;
        if(newcap<roots_cap)ka_error("root table capacity overflow");
        void* grown=realloc(roots,newcap*sizeof(KyaRoot));
        if(!grown)ka_error("root registry allocation failed");
        roots=(KyaRoot*)grown;roots_cap=newcap;
    }
    roots[roots_len++]=(KyaRoot){address,kind};
}
void kya_root_end(uint64_t scope){
    if(scope>roots_len)ka_error("invalid GC scope");
    roots_len=(size_t)scope;
}
int64_t kya_vacuum(void){
    for(KyaManaged* p=managed_strings;p;p=p->next)p->marked=false;
    for(size_t i=0;i<roots_len;++i){
        const KyaRoot r=roots[i];
        const char* observed=NULL;
        if(r.kind==1){const KaVal* v=(const KaVal*)r.address;
            if(v->tag==KA_STR)observed=(const char*)(uintptr_t)v->bits;
        }else if(r.kind==2){observed=*(char* const*)r.address;}
        if(!observed)continue;
        for(KyaManaged* p=managed_strings;p;p=p->next)if(p->data==observed)p->marked=true;
    }
    int64_t reclaimed=0;
    KyaManaged** current=&managed_strings;
    while(*current){
        KyaManaged* p=*current;
        if(p->marked){current=&p->next;continue;}
        *current=p->next;
        if(p->bytes<=INT64_MAX-(uint64_t)reclaimed)reclaimed+=(int64_t)p->bytes;
        managed_count--;managed_bytes-=p->bytes;
        free(p->data);free(p);
    }
    return reclaimed;
}
const char* kya_as_str(const KaVal* v){
    if(v->tag==KA_STR)return (const char*)(uintptr_t)v->bits;
    ka_error("cannot convert value to str");return NULL;
}
void kya_print(const KaVal* v,bool newline){
    switch(v->tag){
        case KA_NULL:fputs("null",stdout);break;
        case KA_INT:printf("%" PRId64,(int64_t)v->bits);break;
        case KA_FLOAT:printf("%.15g",decode_float(*v));break;
        case KA_BOOL:fputs(v->bits?"true":"false",stdout);break;
        case KA_STR:fputs((const char*)(uintptr_t)v->bits? (const char*)(uintptr_t)v->bits:"(null)",stdout);break;
        case KA_PTR:printf("0x%" PRIxPTR,(uintptr_t)v->bits);break;
        default:fputs("<invalid>",stdout);
    }
    if(newline)putchar('\n');
}
int64_t kya_powi(int64_t x,int64_t exponent){
    if(exponent<0)ka_error("negative integer exponent (cast to float for reciprocal)");
    uint64_t r=1,b=(uint64_t)x,e=(uint64_t)exponent;
    while(e){if(e&1)r*=b;b*=b;e>>=1;}
    return (int64_t)r; /* unchecked two's-complement integer arithmetic */
}
static bool equal(KaVal a,KaVal b){
    if(isnum(a)&&isnum(b))return asnum(a)==asnum(b);
    if(a.tag!=b.tag)return false;
    if(a.tag==KA_STR)return strcmp((const char*)(uintptr_t)a.bits,(const char*)(uintptr_t)b.bits)==0;
    return a.bits==b.bits;
}
void kya_binary(int op,const KaVal* lhs,const KaVal* rhs,KaVal* out){
    const KaVal a=*lhs,b=*rhs;
    if(op==8||op==9){*out=number_b(op==8?equal(a,b):!equal(a,b));return;}
    if(a.tag==KA_STR&&b.tag==KA_STR){
        const char* x=(const char*)(uintptr_t)a.bits,*y=(const char*)(uintptr_t)b.bits;
        if(op==10||op==11||op==12||op==13){int c=strcmp(x,y);*out=number_b(op==10?c<0:op==11?c<=0:op==12?c>0:c>=0);return;}
        if(op==1){size_t n=strlen(x),m=strlen(y);if(n>SIZE_MAX-m-1)ka_error("string too long");
            char* s=malloc(n+m+1);if(!s)ka_error("out of memory");memcpy(s,x,n);memcpy(s+n,y,m+1);
            KyaManaged* record=(KyaManaged*)malloc(sizeof(KyaManaged));
            if(!record){free(s);ka_error("GC record allocation failed");}
            if(managed_count==INT64_MAX||managed_bytes>INT64_MAX-(n+m+1)){
                free(s);free(record);ka_error("managed heap accounting overflow");
            }
            *record=(KyaManaged){managed_strings,n+m+1,s,false};managed_strings=record;
            ++managed_count;managed_bytes+=n+m+1;
            *out=(KaVal){KA_STR,(uint64_t)(uintptr_t)s};return;}
    }
    if(!isnum(a)||!isnum(b))ka_error("operator requires compatible numeric or string arguments");
    double x=asnum(a),y=asnum(b);
    if(op>=10&&op<=13){*out=number_b(op==10?x<y:op==11?x<=y:op==12?x>y:x>=y);return;}
    if(op==4){*out=number_f(x/y);return;}
    if(a.tag==KA_INT&&b.tag==KA_INT){
        uint64_t i=a.bits,j=b.bits;
        switch(op){
            case 1:*out=number_i((int64_t)(i+j));return;
            case 2:*out=number_i((int64_t)(i-j));return;
            case 3:*out=number_i((int64_t)(i*j));return;
            case 5:if(j==0)ka_error("integer division by zero");*out=number_i((int64_t)i/(int64_t)j);return;
            case 6:if(j==0)ka_error("modulo by zero");*out=number_i((int64_t)i%(int64_t)j);return;
            case 7:*out=number_i(kya_powi((int64_t)i,(int64_t)j));return;
        }
    }
    switch(op){
        case 1:*out=number_f(x+y);return;
        case 2:*out=number_f(x-y);return;
        case 3:*out=number_f(x*y);return;
        case 5:*out=number_f(trunc(x/y));return;
        case 6:*out=number_f(fmod(x,y));return;
        case 7:*out=number_f(pow(x,y));return;
    }
    ka_error("unknown dynamic operator");
}
int64_t kya_clock_ns(void){
#if defined(_WIN32)
    LARGE_INTEGER freq,now;
    QueryPerformanceFrequency(&freq);QueryPerformanceCounter(&now);
    return (int64_t)((double)now.QuadPart*1000000000.0/(double)freq.QuadPart);
#else
    struct timespec ts;
    #if defined(CLOCK_MONOTONIC)
    if(clock_gettime(CLOCK_MONOTONIC,&ts)!=0)ka_error("clock_gettime failed");
    #else
    if(timespec_get(&ts,TIME_UTC)==0)ka_error("timespec_get failed");
    #endif
    return (int64_t)ts.tv_sec*INT64_C(1000000000)+ts.tv_nsec;
#endif
}
