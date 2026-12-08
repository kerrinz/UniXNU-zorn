// SPDX-License-Identifier: MIT
// K80 application-service discovery candidate. Existing real Metal frontend,
// Rust bridge and Turnip do the work. No test/mailbox/tunnel/diagnostic path.
#import <Foundation/Foundation.h>
#include <IOKit/IOKitLib.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <initializer_list>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <os/log.h>
#include "NativeBridgeMetalFrontend.h"
#include "NativeTurnipPolicy.h"
extern "C" const char *nmb_last_error(void);
@interface _MTLDevice : NSObject
@end
@interface NativeAdrenoMetalDevice : _MTLDevice
- (id)initWithAcceleratorPort:(unsigned)port;
@end
namespace {
constexpr const char *serviceClass="ZornGen7AppIoService26";
static void logMetalProblem(const char *kind,const char *detail){
    const int saved=errno;
    static uint32_t gLogged=0;
    const char *proc=getprogname();
    os_log(OS_LOG_DEFAULT,"K80Metal %{public}s [%{public}s]: %{public}s",
        kind?kind:"?",proc?proc:"?",detail?detail:"");
    if(__atomic_fetch_add(&gLogged,1u,__ATOMIC_RELAXED)<64u){
        char line[384];
        const int n=snprintf(line,sizeof(line),"[pid=%d] [%s] %s: %s\n",
            (int)getpid(),proc?proc:"?",kind?kind:"?",detail?detail:"");
        if(n>0){
            const int fd=open("/private/var/tmp/k80-metal-problems.log",
                O_WRONLY|O_CREAT|O_APPEND,0666);
            if(fd>=0){
                const size_t len=size_t(n)<sizeof(line)?size_t(n):sizeof(line)-1;
                (void)write(fd,line,len);
                (void)close(fd);
            }
        }
    }
    errno=saved;
}
static void missingSelector(const char *cls,const char *sel){
    char buf[256];
    snprintf(buf,sizeof(buf),"%s.%s",cls?cls:"?",sel?sel:"?");
    logMetalProblem("missing",buf);
}
__attribute__((constructor)) static void k80ConfigureCoreAnimationPrefs(){
    setenv("CA_DISABLE_FRAMEBUFFER_COMPRESSION","1",1);
    setenv("CA_DISPLAY_EDR_HEADROOM","1",1);
    setenv("CA_FP16_MIN_HEADROOM","1e30",1);
    setenv("CA_ALLOW_EDR_MIRRORING","0",1);
    CFPreferencesSetAppValue(CFSTR("CAEnableDeepFramebuffer"),kCFBooleanFalse,kCFPreferencesCurrentApplication);
    CFPreferencesSetAppValue(CFSTR("CAEnableFramebufferCompression"),kCFBooleanFalse,kCFPreferencesCurrentApplication);
    CFPreferencesSetAppValue(CFSTR("CAEnableIOSurfaceCompression"),kCFBooleanFalse,kCFPreferencesCurrentApplication);
    CFPreferencesSetValue(CFSTR("CAEnableDeepFramebuffer"),kCFBooleanFalse,
        kCFPreferencesAnyApplication,kCFPreferencesCurrentUser,kCFPreferencesAnyHost);
    CFPreferencesSetValue(CFSTR("CAEnableFramebufferCompression"),kCFBooleanFalse,
        kCFPreferencesAnyApplication,kCFPreferencesCurrentUser,kCFPreferencesAnyHost);
    CFPreferencesSetValue(CFSTR("CAEnableIOSurfaceCompression"),kCFBooleanFalse,
        kCFPreferencesAnyApplication,kCFPreferencesCurrentUser,kCFPreferencesAnyHost);
    CFPreferencesSynchronize(kCFPreferencesAnyApplication,kCFPreferencesCurrentUser,kCFPreferencesAnyHost);
}
static void trace(unsigned stage,long value=0){
    const int saved=errno;const char *name=getprogname();
    if(name && !strcmp(name,"zorn-metal-probe193")){
        char line[80];const int n=snprintf(line,sizeof(line),"ZORN195PLUG s=%u v=%ld\n",stage,value);
        if(n>0 && size_t(n)<sizeof(line))(void)write(2,line,size_t(n));
    }
    errno=saved;
}

// The selected ash/libloading source uses these same flags and public entry.
// Keep the dependency loaded through the process lifetime, including a refused
// bridge open; no GPU calls or alternate library path are made here.
static void loaderError(unsigned stage,const char *error){
    const int saved=errno;const char *name=getprogname();
    if(name && !strcmp(name,"zorn-metal-probe193")){
        const char *message=error?error:"no dynamic-loader detail";
        const size_t n=strnlen(message,2048);char detail[225]{};
        if(n<=224)memcpy(detail,message,n);
        else {memcpy(detail,message,64);memcpy(detail+64,message+n-160,160);}
        for(size_t i=0;detail[i];++i)if((unsigned char)detail[i]<32 || (unsigned char)detail[i]>126)detail[i]='?';
        char line[288];const int count=snprintf(line,sizeof(line),"ZORN198DL s=%u n=%zu cap=%u cut=%u %s\n",stage,n,n==2048?1u:0u,n>224?1u:0u,detail);
        if(count>0 && size_t(count)<sizeof(line))(void)write(2,line,size_t(count));
    }
    errno=saved;
}
static bool loadDriver(const char *path,void *&retained){
    retained=dlopen(path,RTLD_LAZY|RTLD_LOCAL);
    if(!retained){loaderError(16,dlerror());return false;}
    (void)dlerror();
    void *entry=dlsym(retained,"vkGetInstanceProcAddr");const char *error=dlerror();
    if(!entry || error){loaderError(17,error);return false;}
    trace(18);return true;
}

static bool adjacent(const char *name,char *path,size_t capacity){
    Dl_info info{};
    if(!dladdr(reinterpret_cast<const void *>(&adjacent),&info) || !info.dli_fname)return false;
    const size_t length=strlen(info.dli_fname);if(length>=capacity)return false;
    memcpy(path,info.dli_fname,length+1);char *slash=strrchr(path,'/');if(!slash)return false;
    const size_t room=capacity-size_t(slash+1-path);const int n=snprintf(slash+1,room,"%s",name);
    return n>=0 && size_t(n)<room;
}
static bool listed(){
    const char *process=getprogname();
    if(!process || !*process){trace(13);return false;}
    if(!strcmp(process,"backboardd") || !strcmp(process,"SBRendererService") ||
       !strcmp(process,"com.apple.WebKit.GPU") || !strcmp(process,"PosterBoard") ||
       !strcmp(process,"SpringBoard") || strstr(process,"Poster") ||
       strstr(process,"Wallpaper"))return true;
    char path[1024];if(!adjacent("../NativeAdrenoMetal.clients",path,sizeof(path))){trace(10);return false;}
    FILE *file=fopen(path,"r");if(!file){trace(11,errno);return false;}
    char data[1024]{};const size_t bytes=fread(data,1,sizeof(data)-1,file);
    const bool complete=!ferror(file) && feof(file);fclose(file);if(!complete){trace(12);return false;}
    data[bytes]=0;char *save=nullptr;
    for(char *word=strtok_r(data," ,\t\r\n",&save);word;word=strtok_r(nullptr," ,\t\r\n",&save))
        if(!strcmp(word,process))return true;
    trace(14);return false;
}
static bool cacheDirectory(char (&path)[1024]){
    // Select a writable shader cache directory when permitted by the process sandbox.
    // Callers with strict sandboxes fall back to empty path (in-memory cache via
    // METAL2VULKAN_SHADER_CACHE_OPTIONAL=1).
    auto tryMakeWritable=[&](const char *candidate)->bool{
        if(mkdir(candidate,0700) && errno!=EEXIST)return false;
        struct stat st{};
        return !stat(candidate,&st) && S_ISDIR(st.st_mode) && !access(candidate,W_OK);
    };
    char base[900]{};
    const size_t cacheCount=confstr(_CS_DARWIN_USER_CACHE_DIR,base,sizeof(base));
    if(cacheCount && cacheCount<=sizeof(base) && base[0]){
        const size_t length=strlen(base);
        const char *sep=base[length-1]=='/'?"":"/";
        char metalDir[1024]{};
        const int mn=snprintf(metalDir,sizeof(metalDir),"%s%scom.apple.metal",base,sep);
        if(mn>0 && size_t(mn)<sizeof(metalDir)){
            (void)mkdir(metalDir,0700);
            const int n=snprintf(path,sizeof(path),"%s/m2v",metalDir);
            if(n>0 && size_t(n)<sizeof(path) && tryMakeWritable(path))return true;
        }
        const int n=snprintf(path,sizeof(path),"%s%sm2v",base,sep);
        if(n>0 && size_t(n)<sizeof(path) && tryMakeWritable(path))return true;
    }
    bzero(base,sizeof(base));
    const size_t tempCount=confstr(_CS_DARWIN_USER_TEMP_DIR,base,sizeof(base));
    if(tempCount && tempCount<=sizeof(base) && base[0]){
        const size_t length=strlen(base);
        const int n=snprintf(path,sizeof(path),"%s%sm2v",base,base[length-1]=='/'?"":"/");
        if(n>0 && size_t(n)<sizeof(path) && tryMakeWritable(path))return true;
    }
    path[0]='\0';
    return false;
}
}
@implementation NativeAdrenoMetalDevice
- (id)initWithAcceleratorPort:(unsigned)port {
    trace(1,long(port));
    self=[super init];if(!self || !port || !listed()){trace(2);return nil;}
    // The actual discovery port is independently checked and held while
    // obtaining its real epoch-scoped registry ID. No supplied/fake handle.
    if(IOObjectRetain(port)!=KERN_SUCCESS){trace(3);return nil;}
    uint64_t registry=0;const bool valid=IOObjectConformsTo(port,serviceClass) &&
        IORegistryEntryGetRegistryEntryID(port,&registry)==KERN_SUCCESS && registry;
    IOObjectRelease(port);if(!valid){trace(4);return nil;}
    static bool tried=false;static uint64_t openedRegistry=0;static id device=nil;static void *driverLibrary=nullptr;
    @synchronized([NativeAdrenoMetalDevice class]) {
        if(tried){trace(5);return registry==openedRegistry?device:nil;}
        char driver[1024]{},cache[1024]{};
        if(!adjacent("libvulkan_freedreno.dylib",driver,sizeof(driver)) || access(driver,R_OK)){trace(6,errno);return nil;}
        (void)cacheDirectory(cache);
        char identifier[32]{};const int count=snprintf(identifier,sizeof(identifier),"0x%llx",(unsigned long long)registry);
        if(count<0 || size_t(count)>=sizeof(identifier)){trace(7);return nil;}
        tried=true;openedRegistry=registry;
        // Per-process actual service+ID selection. Normal XNU MACF/filter and
        // app authority still govern IOServiceOpen and every method. A refused
        // selector is never tunnelled or transported via a mailbox fallback.
        if(setenv("TU_DARWIN_SERVICE",serviceClass,1) || setenv("TU_DARWIN_OPEN_TYPE","0x4147",1) ||
           setenv("TU_DARWIN_REGISTRY_ID",identifier,1)){trace(8,errno);return nil;}
        setenv("CA_DISABLE_FRAMEBUFFER_COMPRESSION","1",1);
        setenv("CA_DISPLAY_EDR_HEADROOM","1",1);
        setenv("CA_FP16_MIN_HEADROOM","1e30",1);
        setenv("CA_ALLOW_EDR_MIRRORING","0",1);
        CFPreferencesSetAppValue(CFSTR("CAEnableDeepFramebuffer"),kCFBooleanFalse,kCFPreferencesCurrentApplication);
        CFPreferencesSetAppValue(CFSTR("CAEnableFramebufferCompression"),kCFBooleanFalse,kCFPreferencesCurrentApplication);
        CFPreferencesSetAppValue(CFSTR("CAEnableIOSurfaceCompression"),kCFBooleanFalse,kCFPreferencesCurrentApplication);
        // Enable upstream M5.0 performance and M6.2-M6.4 wired-memory reclaim defaults
        // (respect explicit caller overrides via overwrite=0).
        setenv("METAL2VULKAN_SHADER_CACHE_OPTIONAL","1",0);
        setenv("METAL2VULKAN_PASS_FUSION","1",0);
        setenv("METAL2VULKAN_FB_INPASS","1",0);
        setenv("METAL2VULKAN_INLINE_ENCODE","1",0);
        setenv("METAL2VULKAN_COMPILE_ON_ASKING_THREAD","1",0);
        setenv("METAL2VULKAN_LAZY_STAGING","1",0);
        setenv("METAL2VULKAN_TRIM_RESERVES","1",0);
        setenv("METAL2VULKAN_RESERVE_IDLE_MS","3000",0);
        setenv("METAL2VULKAN_RESERVE_LOW_WATER_MB","4",0);
        const char *prog=getprogname();
        const bool isBackboard=prog && !strcmp(prog,"backboardd");
        setenv("TU_DARWIN_BO_CACHE_IDLE_TRIM","1",0);
        setenv("TU_DARWIN_BO_CACHE_MAX_BO_MB",isBackboard?"16":"8",0);
        setenv("TU_DARWIN_BO_CACHE_MAX_MB",isBackboard?"64":"16",0);
        // Match upstream AdrenoMetal GMEM autotune + A7xx concurrent binning + quiet logging.
        // Do NOT force TU_DEBUG=sysmem,nocb; GMEM memory-side swap patches are present in Turnip.
        setenv("NATIVE_METAL_NO_LOG","1",0);
        setenv("tu_allow_concurrent_binning","true",0);
        setenv("tu_enable_fast_border_color_for_undefined_formats","true",0);
        setenv("TU_EXPLICIT_LINEAR_EXACT_HEIGHT_RT","1",0);
        if(!loadDriver(driver,driverLibrary))return nil;
        trace(9);
        native_bridge_metal_problem_hook=[](const char *problem){
            logMetalProblem("problem",problem);
            char fmts[256]{};
            if(native_bridge_metal_formats(fmts,sizeof(fmts)) && fmts[0]){
                logMetalProblem("formats",fmts);
            }
        };
        @try {
            device=native_bridge_metal_open(driver,cache,registry,missingSelector);
        } @catch (NSException *) {
            device=nil;
        }
        trace(15,device?1:0);
        if(!device){
            const char *why=nmb_last_error();
            logMetalProblem("open-failed",why&&*why?why:"unknown");
            fprintf(stderr,"K80Metal: device refused: %s\n",why&&*why?why:"unknown");fflush(stderr);
        }else{
            if(prog && !strcmp(prog,"com.apple.WebKit.GPU")){
                logMetalProblem("opened",cache[0]?cache:"nocache");
            }
            char first[200]{};
            if(native_bridge_metal_first_problem(first,sizeof(first)) && first[0]){
                logMetalProblem("first-problem",first);
            }
        }
        return device;
    }
}
@end
